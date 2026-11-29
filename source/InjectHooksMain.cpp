#include "StdInc.h"

#include <extensions/CommandLine.h>

#include "Population.h"
#include "Wanted.h"

void InjectHooksMain() {
    const auto now = std::chrono::high_resolution_clock::now();

    // 1. Population: 1-hour dead bodies (including dead cops) within 800m + vanilla distance / 30s slot cooldown
    {
        RH_ScopedClass(CPopulation);
        RH_ScopedCategoryGlobal();
        RH_ScopedInstall(ManagePed, 0x611FC0);
        RH_ScopedInstall(Update, 0x616650);
    }

    // 2. Wanted: Doubled cop cars + 30s/vanilla-distance cop slot cooldown + 10 heli cap + anti-tank rockets + fire fix
    {
        RH_ScopedClass(CWanted);
        RH_ScopedCategoryGlobal();
        RH_ScopedInstall(UpdateWantedLevel, 0x561C90);
        RH_ScopedInstall(NumOfHelisRequired, 0x561FA0);
        RH_ScopedInstall(ComputePursuitCopToDisplace, 0x562B00);
        RH_ScopedInstall(Update, 0x562C90);
    }

    // 3. Prevent CAEVehicleAudioEntity::AddAudioEvent(AE_BONNET_FLUBBER_FLUBBER, CPhysical*) at 0x4F7580
    //    from ever starting the buggy looping flying-hood whoosh sound in the first place!
    //    (0x4F7580 is __thiscall taking 2 stack arguments -> `ret 8` = C2 08 00)
    {
        DWORD oldProtect{};
        auto* fn = reinterpret_cast<uint8*>(0x4F7580);
        if (VirtualProtect(fn, 3, PAGE_EXECUTE_READWRITE, &oldProtect)) {
            fn[0] = 0xC2; // ret 8
            fn[1] = 0x08;
            fn[2] = 0x00;
            VirtualProtect(fn, 3, oldProtect, &oldProtect);
        }
    }

    NOTSA_LOG_INFO("InjectedHooksMain(): Finished in {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - now).count());

    CommandLine::PostHooksInjected();
}
