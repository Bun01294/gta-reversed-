#include "StdInc.h"

#include <extensions/CommandLine.h>

#include "Population.h"
#include "Wanted.h"
#include "AEVehicleAudioEntity.h"
#include "AEFireAudioEntity.h"
#include "Explosion.h"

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

    // 3. Audio: Fix lingering flying-part whoosh (AE_BONNET_FLUBBER_FLUBBER) & UB on vehicle despawn
    {
        RH_ScopedVirtualClass(CAEVehicleAudioEntity, 0x862CEC, 1);
        RH_ScopedCategory("Audio/Entities");
        RH_ScopedInstall(Destructor, 0x6D0A10);
        RH_ScopedVMTInstall(UpdateParameters, 0x4FB6C0);
        RH_ScopedOverloadedInstall(AddAudioEvent, "1", 0x4F7580, void(CAEVehicleAudioEntity::*)(eAudioEvents, CPhysical*));
    }

    // 4. Audio: Fix virtualized fire-ignition whoosh (bankSlot=19, soundID=26, event=1/2) getting stuck
    {
        RH_ScopedVirtualClass(CAEFireAudioEntity, 0x85AA94, 1);
        RH_ScopedCategory("Audio/Entities");
        RH_ScopedVMTInstall(UpdateParameters, 0x4DCF60);
    }

    // 5. Explosion: Anti-tank RPG / Homing Launcher vulnerability for MODEL_RHINO
    {
        RH_ScopedClass(CExplosion);
        RH_ScopedCategoryGlobal();
        RH_ScopedInstall(AddExplosion, 0x736A50);
    }

    NOTSA_LOG_INFO("InjectedHooksMain(): Finished in {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now() - now).count());

    CommandLine::PostHooksInjected();
}
