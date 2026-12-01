#include "StdInc.h"

#include "References.h"

void CReferences::InjectHooks() {
    RH_ScopedClass(CReferences);
    RH_ScopedCategoryGlobal();

    RH_ScopedInstall(Init, 0x5719B0);
    RH_ScopedInstall(ListSize, 0x5719E0);
    RH_ScopedInstall(RemoveReferencesToPlayer, 0x571AD0);
    RH_ScopedInstall(PruneAllReferencesInWorld, 0x571CC0);
}

static constexpr size_t EXTRA_NUM_REFERENCES = 32'768;
static CReference       s_ExtraRefs[EXTRA_NUM_REFERENCES];

// 0x5719B0
void CReferences::Init() {
    ZoneScoped;

    pEmptyList = aRefs;

    for (int32 i = 0; i < MAX_NUM_REFERENCES - 1; ++i) {
        (&aRefs[i])->m_pNext    = &aRefs[i + 1];
        (&aRefs[i])->m_ppEntity = nullptr;
    }

    // Chain 32,768 extra nodes onto the vanilla 3,000-slot free list (35,768 total)
    (&aRefs[MAX_NUM_REFERENCES - 1])->m_pNext    = &s_ExtraRefs[0];
    (&aRefs[MAX_NUM_REFERENCES - 1])->m_ppEntity = nullptr;

    for (size_t i = 0; i < EXTRA_NUM_REFERENCES - 1; ++i) {
        s_ExtraRefs[i].m_pNext    = &s_ExtraRefs[i + 1];
        s_ExtraRefs[i].m_ppEntity = nullptr;
    }
    s_ExtraRefs[EXTRA_NUM_REFERENCES - 1].m_pNext    = nullptr;
    s_ExtraRefs[EXTRA_NUM_REFERENCES - 1].m_ppEntity = nullptr;

    NOTSA_LOG_INFO("[References] Initialised {} total CReference slots ({} vanilla + {} extra)",
        MAX_NUM_REFERENCES + EXTRA_NUM_REFERENCES, MAX_NUM_REFERENCES, EXTRA_NUM_REFERENCES);
}

uint32 CReferences::ListSize(CReference* ref) {
    uint32 count = 0;
    while (ref) {
        ref = ref->m_pNext;
        ++count;
    }

    return count;
}

void CReferences::RemoveReferencesToPlayer() {
    auto vehicle = FindPlayerVehicle();
    if (vehicle)
        vehicle->ResolveReferences();

    auto player = FindPlayerPed();
    if (player) {
        player->ResolveReferences();
        auto& group = CPedGroups::GetGroup(player->GetPlayerData()->m_nPlayerGroup);
        group.GetMembership().SetLeader(player);
        group.Process();
    }
}

void CReferences::PruneAllReferencesInWorld() {
    rng::for_each(GetPedPool()->GetAllValid(), &CEntity::PruneReferences);
    rng::for_each(GetVehiclePool()->GetAllValid(), &CEntity::PruneReferences);
    rng::for_each(GetObjectPool()->GetAllValid(), &CEntity::PruneReferences);
}
