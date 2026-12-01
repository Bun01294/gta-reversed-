#include "StdInc.h"

#include "ProjectileInfo.h"

#include "Entity/Object/Projectile.h"
#include "Radar.h"
#include "World.h"
#include "Pools/Pools.h"
#include "Collision/Box.h"
#include "Explosion.h"
#include "AESoundManager.h"
void CProjectileInfo::InjectHooks() {
    RH_ScopedClass(CProjectileInfo);
    RH_ScopedCategoryGlobal();

    // Install("CProjectileInfo", "", , &CProjectileInfo::);
    RH_ScopedInstall(Initialise, 0x737B40, { .Reversed = false });
    RH_ScopedInstall(Shutdown, 0x737BC0, { .Reversed = false });
    RH_ScopedInstall(GetProjectileInfo, 0x737BF0, { .Reversed = false });
    RH_ScopedInstall(RemoveNotAdd, 0x737C00, { .Reversed = false });
    RH_ScopedInstall(AddProjectile, 0x737C80, { .Reversed = false });
    RH_ScopedInstall(RemoveDetonatorProjectiles, 0x738860, { .Reversed = false });
    RH_ScopedInstall(RemoveProjectile, 0x7388F0, { .Reversed = false });
    RH_ScopedInstall(Update, 0x738B20, { .Reversed = false });
    RH_ScopedInstall(IsProjectileInRange, 0x739860);
    RH_ScopedInstall(RemoveAllProjectiles, 0x7399B0, { .Reversed = false });
    RH_ScopedInstall(RemoveIfThisIsAProjectile, 0x739A40, { .Reversed = false });
    RH_ScopedInstall(RemoveFXSystem, 0x737B80, { .Reversed = false });
}

// 0x737B40
void CProjectileInfo::Initialise() {
    plugin::Call<0x737B40>();
}

// 0x737BC0
void CProjectileInfo::Shutdown() {
    plugin::Call<0x737BC0>();
}

// 0x737BF0
CProjectileInfo* CProjectileInfo::GetProjectileInfo(int32 infoId) {
    return plugin::CallAndReturn<CProjectileInfo*, 0x737BF0, int32>(infoId);
}

// 0x737C00
void CProjectileInfo::RemoveNotAdd(CEntity* creator, eWeaponType weaponType, CVector pos) {
    plugin::Call<0x737C00, CEntity*, eWeaponType, CVector>(creator, weaponType, pos);
}

// 0x737C80
bool CProjectileInfo::AddProjectile(CEntity* creator, eWeaponType projectileType, CVector origin, float force, const CVector* dir, CEntity* target) {
    return plugin::CallAndReturn<bool, 0x737C80>(creator, projectileType, origin, force, dir, target);
}

// 0x738860
void CProjectileInfo::RemoveDetonatorProjectiles() {
    plugin::Call<0x738860>();
}

// 0x7388F0
void CProjectileInfo::RemoveProjectile(CProjectileInfo* info, CProjectile* object) {
    plugin::Call<0x7388F0, CProjectileInfo*, CProjectile*>(info, object);
}

// 0x738B20
void CProjectileInfo::Update() {
    struct RocketSnapshot {
        bool        wasRocket  = false;
        eWeaponType weaponType = WEAPON_UNIDENTIFIED;
        CEntity*    projPtr    = nullptr;
        CVector     prevPos{};
    };
    std::array<RocketSnapshot, MAX_PROJECTILE_INFOS> rockets{};
    bool anyRocketActive = false;

    for (size_t i = 0; i < MAX_PROJECTILE_INFOS; ++i) {
        const auto& info = gaProjectileInfo[i];
        if (info.m_bActive && (info.m_nWeaponType == WEAPON_ROCKET || info.m_nWeaponType == WEAPON_ROCKET_HS)) {
            rockets[i].wasRocket  = true;
            rockets[i].weaponType = static_cast<eWeaponType>(info.m_nWeaponType);
            rockets[i].projPtr    = ms_apProjectile[i];
            rockets[i].prevPos    = ms_apProjectile[i] ? ms_apProjectile[i]->GetPosition() : info.m_vecLastPosn;
            anyRocketActive       = true;
        }
    }

    std::array<uint8, 16> prevExpActive{};
    if (anyRocketActive) {
        for (size_t e = 0; e < CExplosion::aExplosions.size(); ++e) {
            prevExpActive[e] = CExplosion::aExplosions[e].m_nActiveCounter;
        }
    }

    // Call gta_sa.exe's 100% native CProjectileInfo::Update (0x738B20 is NOT overwritten)
    plugin::Call<0x738B20>();

    if (!anyRocketActive) {
        return;
    }

    // Clean up any sound still holding a dead rocket's CProjectile* pointer (prevents leaked rocket whoosh & exit crash)
    for (size_t i = 0; i < MAX_PROJECTILE_INFOS; ++i) {
        if (rockets[i].wasRocket && !gaProjectileInfo[i].m_bActive && rockets[i].projPtr) {
            for (CAESound& s : AESoundManager.m_VirtuallyPlayingSoundList) {
                if (!s.IsActive()) {
                    continue;
                }
                CEntity* sPhys = *reinterpret_cast<CEntity* const*>(&s.m_PhysicalEntity);
                if (sPhys == rockets[i].projPtr) {
                    const bool stillInPool = GetObjectPool() && GetObjectPool()->IsObjectValid(static_cast<CObject*>(sPhys));
                    NOTSA_LOG_INFO("[RocketAudioFix] Stopping leaked dead-rocket sound: bankSlot={}, soundID={}, event={}, physEnt=0x{:08X}, stillInPool={}",
                        (int)s.m_BankSlot, (int)s.m_SoundID, s.m_Event, reinterpret_cast<uintptr_t>(sPhys), stillInPool);
                    if (!stillInPool) {
                        *reinterpret_cast<CEntity**>(&s.m_PhysicalEntity) = nullptr;
                    }
                    ((void(__thiscall*)(CAESound*))0x4EF850)(&s); // native StopSoundAndForget
                }
            }
        }
    }

    // Only react to fresh EXPLOSION_ROCKET blasts created by a WEAPON_ROCKET / WEAPON_ROCKET_HS that just detonated
    for (size_t e = 0; e < CExplosion::aExplosions.size(); ++e) {
        const auto& exp = CExplosion::aExplosions[e];
        if (prevExpActive[e] != 0 || exp.m_nActiveCounter != 1 || exp.m_nType != eExplosionType::EXPLOSION_ROCKET) {
            continue;
        }

        eWeaponType matchedWeapon = WEAPON_UNIDENTIFIED;
        float bestDistSq = FLT_MAX;
        for (size_t i = 0; i < MAX_PROJECTILE_INFOS; ++i) {
            if (rockets[i].wasRocket && !gaProjectileInfo[i].m_bActive) {
                const float distSq = DistanceBetweenPointsSquared(rockets[i].prevPos, exp.m_vecPosition);
                if (distSq < bestDistSq) {
                    bestDistSq    = distSq;
                    matchedWeapon = rockets[i].weaponType;
                }
            }
        }

        if (matchedWeapon == WEAPON_UNIDENTIFIED) {
            continue;
        }

        constexpr float RHINO_ROCKET_DAMAGE = 2100.0f; // 1-shot kill on MODEL_RHINO (even on 100% completion saves)
        constexpr float RHINO_BLAST_RADIUS  = 3.5f;

        bool hitRhino = false;
        if (auto* vehPool = GetVehiclePool()) {
            const int32 poolSize = vehPool->GetSize();
            for (int32 v = 0; v < poolSize; ++v) {
                CVehicle* veh = vehPool->GetAt(v);
                if (!veh || veh->m_nModelIndex != MODEL_RHINO || veh->GetStatus() == STATUS_WRECKED || veh->m_fHealth <= 0.0f) {
                    continue;
                }

                if (veh == exp.m_pVictim
                    || plugin::CallMethodAndReturn<bool, 0x6D84D0, CVehicle*, CVector, float>(veh, exp.m_vecPosition, RHINO_BLAST_RADIUS)
                ) {
                    const bool prevExplosionProof = veh->physicalFlags.bExplosionProof;
                    veh->physicalFlags.bExplosionProof = false;
                    plugin::CallMethod<0x6D7C90, CVehicle*, CEntity*, eWeaponType, float, CVector>(
                        veh,
                        exp.m_pCreator,
                        matchedWeapon,
                        RHINO_ROCKET_DAMAGE,
                        exp.m_vecPosition
                    );
                    veh->physicalFlags.bExplosionProof = prevExplosionProof;
                    hitRhino = true;
                }
            }
        }

        if (hitRhino) {
            for (size_t idx = 0; idx < std::size(AESoundManager.m_VirtuallyPlayingSoundList); ++idx) {
                const CAESound& s = AESoundManager.m_VirtuallyPlayingSoundList[idx];
                if (s.IsActive() && s.m_BankSlot == SND_BANK_SLOT_VEHICLE_GEN) {
                    CEntity* sPhys = *reinterpret_cast<CEntity* const*>(&s.m_PhysicalEntity);
                    NOTSA_LOG_INFO("[RhinoAudioDiag] slot={} soundID={} event={} vol={:.1f} flags=0x{:X} physEnt=0x{:08X} audioEnt=0x{:08X}",
                        idx, (int)s.m_SoundID, s.m_Event, s.m_Volume, (uint32)s.m_Flags,
                        reinterpret_cast<uintptr_t>(sPhys), reinterpret_cast<uintptr_t>(s.m_AudioEntity));
                }
            }
        }
    }
}

// 0x739860
bool CProjectileInfo::IsProjectileInRange(float x1, float x2, float y1, float y2, float z1, float z2, bool bDestroy) {
    const CBox bb{
        CVector{ x1, y1, z1 },
        CVector{ x2, y2, z2 }
    };
    bool found = false;
    for (auto&& [info, proj] : rngv::zip(gaProjectileInfo, ms_apProjectile)) {
        if (!info.m_bActive) {
            continue;
        }

        if (!IsWeaponTypeProjectile(static_cast<eWeaponType>(info.m_nWeaponType))) {
            continue;
        }

        if (!bb.IsPointInside(proj->GetPosition())) {
            continue;
        }

        found = true;
        if (bDestroy) {
            info.m_bActive = false;
            info.RemoveFXSystem(false);
            CRadar::ClearBlipForEntity(BLIP_OBJECT, GetObjectPool()->GetRef(proj));
            CWorld::Remove(proj);
            delete proj;
        }
    }
    return found;
}

// 0x7399B0
void CProjectileInfo::RemoveAllProjectiles() {
    plugin::Call<0x7399B0>();
}

// 0x739A40
bool CProjectileInfo::RemoveIfThisIsAProjectile(CObject* object) {
    return plugin::CallAndReturn<bool, 0x739A40, CObject*>(object);
}

// 0x737B80
void CProjectileInfo::RemoveFXSystem(bool bInstantly) {
    plugin::CallMethod<0x737B80, CProjectileInfo*, bool>(this, bInstantly);
}
