#pragma once
#include "cheat_damage_policy.hpp"

namespace nxcheat {
static bool initialized = false, enabled = false;
inline void initialize() {
    if (initialized) return;
    initialized = true;
    const auto value = nxini::lower(nxini::read("Settings", "CheatMode", "false", ".\\spawn.ini"));
    enabled = value == "true" || value == "yes" || value == "1";
    nxlog("NCHEAT enabled=%d (human->AI x10, AI->human zero)", int(enabled));
}
inline Side side(HouseClass* house) {
    if (!house || !house->Type || house->Type->MultiplayPassive || house == HouseClass::Observer)
        return Side::Other;
    return house->IsHumanPlayer ? Side::Human : Side::AI;
}
// Some hostile effects take ownership of the target without applying HP
// damage. Check the actual weapon slot so modded weapons and elite variants
// receive the same protection. Keep cells, ordinary fire and PvP untouched.
inline bool blocks(TechnoClass* source, AbstractClass* target, int slot) {
    if (!enabled || !target || slot < 0 || slot >= TechnoTypeClass::MaxWeapons ||
        side(source->Owner) != Side::AI) return false;
    using Kind = AbstractType (__thiscall*)(AbstractClass*);
    auto kind = reinterpret_cast<Kind>((*reinterpret_cast<void***>(target))[0x2C/4])(target);
    if (kind != AbstractType::Unit && kind != AbstractType::Infantry &&
        kind != AbstractType::Aircraft && kind != AbstractType::Building) return false;
    if (side(static_cast<TechnoClass*>(target)->Owner) != Side::Human) return false;
    using Get = WeaponStruct* (__thiscall*)(TechnoClass*,int);
    const auto* ws = nxsellctl::vt<Get>(source,0x3F8)(source,slot);
    auto* wh = ws && ws->WeaponType ? ws->WeaponType->Warhead : nullptr;
    if (!wh || !(wh->MindControl || wh->IsLocomotor || wh->Temporal || wh->Parasite)) return false;
    static unsigned reported = 0;
    unsigned bit = wh->MindControl ? 1u : wh->IsLocomotor ? 2u : wh->Temporal ? 4u : 8u;
    if (!(reported & bit)) {
        reported |= bit;
        nxlog("NCHEAT blocked f=%d warhead=%s source=%u victim=%u",int(Unsorted::CurrentFrame),
              wh->ID,source->UniqueID,target->UniqueID);
    }
    return true;
}
inline HouseClass* owner(ObjectClass* object) {
    if (!object) return nullptr;
    const auto kind = nxprimary::kind(object);
    if (kind != AbstractType::Infantry && kind != AbstractType::Unit &&
        kind != AbstractType::Aircraft && kind != AbstractType::Building) return nullptr;
    return static_cast<TechnoClass*>(object)->Owner;
}
}
