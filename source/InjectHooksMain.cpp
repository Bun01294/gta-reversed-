#include "StdInc.h"

#include <extensions/CommandLine.h>

#include "Population.h"
#include "Wanted.h"
#include "AEVehicleAudioEntity.h"
#include "AEFireAudioEntity.h"
#include "ProjectileInfo.h"
#include "References.h"
#include "PedPlacement.h"

static void PatchCallSites(uintptr_t startAddr, uintptr_t endAddr, uintptr_t targetFunc, uintptr_t replacementFunc) {
    for (uintptr_t addr = startAddr; addr + 5 <= endAddr; ++addr) {
        if (*reinterpret_cast<const uint8*>(addr) == 0xE8) {
            const int32 rel = *reinterpret_cast<const int32*>(addr + 1);
            if (addr + 5 + static_cast<uintptr_t>(rel) == targetFunc) {
                DWORD oldProtect = 0;
                if (VirtualProtect(reinterpret_cast<void*>(addr + 1), 4, PAGE_EXECUTE_READWRITE, &oldProtect)) {
                    *reinterpret_cast<int32*>(addr + 1) = static_cast<int32>(replacementFunc - (addr + 5));
                    VirtualProtect(reinterpret_cast<void*>(addr + 1), 4, oldProtect, &oldProtect);
                    NOTSA_LOG_INFO("Patched CALL 0x{:08X} at 0x{:08X}", targetFunc, addr);
                }
            }
        }
    }
}

static void PatchVmtSlot(uintptr_t vmtAddr, uintptr_t expectedOrig, uintptr_t replacementFunc) {
    auto* slot = reinterpret_cast<uintptr_t*>(vmtAddr);
    if (*slot != expectedOrig) {
        NOTSA_LOG_WARN("Skipped VMT 0x{:08X}: expected 0x{:08X}, found 0x{:08X}", vmtAddr, expectedOrig, *slot);
        return;
    }
    DWORD oldProtect = 0;
    if (VirtualProtect(slot, sizeof(uintptr_t), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        *slot = replacementFunc;
        VirtualProtect(slot, sizeof(uintptr_t), oldProtect, &oldProtect);
        NOTSA_LOG_INFO("Patched VMT 0x{:08X} (0x{:08X} -> 0x{:08X})", vmtAddr, expectedOrig, replacementFunc);
    }
}

static CEntity* s_MadeInvisibleEntities[4096]{};

static size_t PatchImmediatePtrInCodeRange(uintptr_t startAddr, uintptr_t endAddr, uint32 oldPtr, uint32 newPtr) {
    size_t patched = 0;
    uintptr_t page = startAddr & ~uintptr_t(0xFFF);
    while (page < endAddr) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(page), &mbi, sizeof(mbi))) {
            page += 0x1000;
            continue;
        }
        const uintptr_t regionEnd = std::min<uintptr_t>(endAddr, reinterpret_cast<uintptr_t>(mbi.BaseAddress) + static_cast<uintptr_t>(mbi.RegionSize));
        const bool isExec = (mbi.State == MEM_COMMIT)
            && (mbi.Protect == PAGE_EXECUTE || mbi.Protect == PAGE_EXECUTE_READ || mbi.Protect == PAGE_EXECUTE_READWRITE || mbi.Protect == PAGE_EXECUTE_WRITECOPY);

        if (isExec) {
            const uintptr_t scanStart = std::max(startAddr, reinterpret_cast<uintptr_t>(mbi.BaseAddress));
            for (uintptr_t addr = scanStart; addr + 4 <= regionEnd; ++addr) {
                if (*reinterpret_cast<const uint32*>(addr) == oldPtr) {
                    DWORD oldProtect = 0;
                    if (VirtualProtect(reinterpret_cast<void*>(addr), 4, PAGE_EXECUTE_READWRITE, &oldProtect)) {
                        *reinterpret_cast<uint32*>(addr) = newPtr;
                        VirtualProtect(reinterpret_cast<void*>(addr), 4, oldProtect, &oldProtect);
                        NOTSA_LOG_INFO("[CameraOverflowFix] Patched 0x{:08X} -> 0x{:08X} at 0x{:08X}", oldPtr, newPtr, addr);
                        ++patched;
                        addr += 3;
                    }
                }
            }
        }
        page = regionEnd;
    }
    return patched;
}

static void __fastcall VehicleAudio_UpdateParameters_Thunk(CAEVehicleAudioEntity* self, void*, CAESound* sound, int16 curPlayPos) {
    self->CAEVehicleAudioEntity::UpdateParameters(sound, curPlayPos);
}

static void __fastcall FireAudio_UpdateParameters_Thunk(CAEFireAudioEntity* self, void*, CAESound* sound, int16 curPlayPos) {
    self->CAEFireAudioEntity::UpdateParameters(sound, curPlayPos);
}

void InjectHooksMain() {
    const auto now = std::chrono::high_resolution_clock::now();

    // 1. Population: 1-hour dead bodies (including dead cops) within 800m + vanilla distance / 30s slot cooldown
    {
        RH_ScopedClass(CPopulation);
        RH_ScopedCategoryGlobal();
        RH_ScopedInstall(ManagePed, 0x611FC0);
        RH_ScopedInstall(Update, 0x616650);
    }

    // 2. Wanted: Doubled cop cars + cop pursuit cleanup + 10 heli cap + NPC fire reaction
    {
        RH_ScopedClass(CWanted);
        RH_ScopedCategoryGlobal();
        RH_ScopedInstall(UpdateWantedLevel, 0x561C90);
        RH_ScopedInstall(NumOfHelisRequired, 0x561FA0);
        RH_ScopedInstall(ComputePursuitCopToDisplace, 0x562B00);
        RH_ScopedInstall(Update, 0x562C90);
    }

    // 3. Audio: Fix lingering flying-part whoosh (AE_BONNET_FLUBBER_FLUBBER) & UB on vehicle despawn (100% native forwarding)
    {
        RH_ScopedVirtualClass(CAEVehicleAudioEntity, 0x862CEC, 1);
        RH_ScopedCategory("Audio/Entities");
        RH_ScopedInstall(Destructor, 0x6D0A10);
    }
    PatchVmtSlot(0x862CEC, 0x4FB6C0, reinterpret_cast<uintptr_t>(&VehicleAudio_UpdateParameters_Thunk));

    // 4. Audio: Fix virtualized fire-ignition whoosh (bankSlot=19, soundID=26, event=1/2) getting stuck (100% native forwarding)
    PatchVmtSlot(0x85AA94, 0x4DCF60, reinterpret_cast<uintptr_t>(&FireAudio_UpdateParameters_Thunk));

    // 5. Projectiles: Wrap CProjectileInfo::Update (0x738B20) at its call site so 0x738B20 stays 100% native (PtrList-safe!)
    const auto projUpdateAddr = reinterpret_cast<uintptr_t>(&CProjectileInfo::Update);
    PatchCallSites(0x53B000, 0x53D000, 0x738B20, projUpdateAddr);
    PatchCallSites(0x735000, 0x745000, 0x738B20, projUpdateAddr);

    // 6. References: Expand global CReferences free list from 3,000 -> 35,768 slots
    {
        RH_ScopedClass(CReferences);
        RH_ScopedCategoryGlobal();
        RH_ScopedInstall(Init, 0x5719B0);
    }
    // 7. PedPlacement: Ignore dead bodies when checking sidewalk spawn clearance (native 0x568B80, PtrList-safe)
    {
        RH_ScopedClass(CPedPlacement);
        RH_ScopedCategoryGlobal();
        RH_ScopedOverloadedInstall(IsPositionClearForPed, "OG", 0x616860, bool(*)(const CVector&, float, int32, CEntity**, bool, bool, bool));
    }

    // 8. Camera/Collision: Expand gpMadeInvisibleEntities (0x9655A0) from 10 -> 4096 slots (fixes 0x00571A10 crash, PtrList-safe)
    {
        const uint32 newArrAddr = static_cast<uint32>(reinterpret_cast<uintptr_t>(s_MadeInvisibleEntities));
        size_t totalPatched = 0;
        totalPatched += PatchImmediatePtrInCodeRange(0x415320, 0x415590, 0x009655A0u, newArrAddr);
        totalPatched += PatchImmediatePtrInCodeRange(0x50A000, 0x52D000, 0x009655A0u, newArrAddr);
        totalPatched += PatchImmediatePtrInCodeRange(0x01560000, 0x0157F000, 0x009655A0u, newArrAddr);
        NOTSA_LOG_INFO("[CameraOverflowFix] Redirected {} references to 4096-slot gpMadeInvisibleEntities at 0x{:08X}", totalPatched, newArrAddr);
    }

    NOTSA_LOG_INFO("InjectedHooksMain(): Finished in {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - now).count());

    CommandLine::PostHooksInjected();
}
