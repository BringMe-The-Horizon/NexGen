#pragma once
#include "surrender_policy.hpp"
#include <WeaponTypeClass.h>
#include <WarheadTypeClass.h>
#include <cerrno>
#include <climits>

namespace nxsurrender {
static bool enabled = true;
static int threshold = 2000;
static int configFrame = -10000, lastFrame = -10000;
static FILETIME stamp{};
static bool haveStamp = false;
constexpr int QuietFrames = 90;
struct Observation { unsigned id; HouseClass* owner; int health; };
static std::map<TechnoClass*, Observation> observed;
static std::map<HouseClass*, int> lastCombat;
static MapClass* observedMap = nullptr;

inline bool managed(HouseClass* house) {
    return g_ai_disabled && nxsellctl::ai(house);
}
inline void readConfig() {
    const int now = int(Unsorted::CurrentFrame);
    if (now >= configFrame && now - configFrame < 60) return;
    configFrame = now;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    const bool exists = GetFileAttributesExA(".\\NexGen.ini", GetFileExInfoStandard, &attr);
    if (exists && haveStamp && CompareFileTime(&attr.ftLastWriteTime, &stamp) == 0) return;
    haveStamp = exists;
    if (exists) stamp = attr.ftLastWriteTime;
    const auto toggle = nxini::lower(nxini::read("FinishingTouches", "EnableNewSurrender", "yes"));
    if (toggle == "yes" || toggle == "no") enabled = toggle == "yes";
    else nxlog("NSURRENDER invalid EnableNewSurrender='%s'; keeping previous value", toggle.c_str());
    const auto value = nxini::read("FinishingTouches", "SurrenderValueThreshold", "2000");
    char* end = nullptr;
    errno = 0;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (!value.empty() && end != value.c_str() && *end == 0 && errno == 0 && parsed >= 0 && parsed <= INT_MAX)
        threshold = int(parsed);
    else nxlog("NSURRENDER invalid SurrenderValueThreshold='%s'; keeping previous value", value.c_str());
    nxlog("NSURRENDER config enabled=%d threshold=%d", int(enabled), threshold);
}
inline bool factory(const BuildingTypeClass* type) {
    if (!type) return false;
    return type->Factory == AbstractType::BuildingType || type->Factory == AbstractType::UnitType ||
           type->Factory == AbstractType::InfantryType || type->Factory == AbstractType::AircraftType ||
           type->Cloning;
}
inline bool baseUnit(TechnoTypeClass* type) {
    if (factory(type->DeploysInto)) return true;
    for (int i = 0; i < RulesClass::Instance->BaseUnit.Count; ++i)
        if (RulesClass::Instance->BaseUnit.Items[i] == type) return true;
    return false;
}
inline bool combat(TechnoTypeClass* type, AbstractType kind) {
    if (type->Spawned || type->Insignificant) return false;
    if (kind == AbstractType::Unit && static_cast<UnitTypeClass*>(type)->Harvester) return false;
    if (type->Enslaves) return false; // armed slave miners are economic assets too
    for (int slot = 0; slot < TechnoTypeClass::MaxWeapons; ++slot) {
        for (auto* weapon : {type->Weapon[slot].WeaponType, type->EliteWeapon[slot].WeaponType}) {
            if (!weapon || weapon->NeverUse || !weapon->Warhead ||
                weapon->Warhead->BombDisarm || weapon->Warhead->MakesDisguise) continue;
            const auto* wh = weapon->Warhead;
            if (weapon->Damage > 0 || weapon->Spawner || weapon->Suicide || weapon->IsMagBeam ||
                wh->MindControl || wh->Temporal || wh->Parasite || wh->IvanBomb || wh->Airstrike || wh->IsLocomotor)
                return true;
        }
    }
    return false;
}
inline bool present(TechnoClass* unit, AbstractType kind) {
    if (!unit || !unit->IsAlive || unit->Health <= 0) return false;
    if (!unit->InLimbo && unit->IsOnMap) return true;
    if (kind == AbstractType::Building) return false; // queued buildings are not producers
    // Passengers and attached parasites still belong to the army. Unfinished
    // products in a factory's limbo are not deployed units.
    if (unit->Transporter && unit->Transporter->IsAlive && unit->Transporter->Health > 0) return true;
    return static_cast<FootClass*>(unit)->ParasiteImUsing != nullptr;
}
inline void defeat(HouseClass* house) {
    using Fn = void (__thiscall*)(HouseClass*);
    reinterpret_cast<Fn>(0x4FC6D0)(house); // same DestroyAll -> AcceptDefeat order as Ares
    reinterpret_cast<Fn>(0x4FC0B0)(house);
}
inline void tick() {
    readConfig();
    const int now = int(Unsorted::CurrentFrame);
    if (observedMap != MapClass::Instance || now < lastFrame) {
        observed.clear(); lastCombat.clear(); lastFrame = -10000;
        observedMap = MapClass::Instance;
    }
    if (now < 30 || (now >= lastFrame && now - lastFrame < 15)) return;
    lastFrame = now;
    if (!g_ai_disabled) return;
    std::map<HouseClass*, Assets> assets;
    for (int i = 0; i < HouseClass::Array->Count; ++i) {
        auto* house = HouseClass::Array->Items[i];
        if (managed(house)) assets[house] = {};
    }
    std::map<TechnoClass*, Observation> current;
    // Observe both sides: a one-sided attack must keep its victim in combat
    // even before the projectile arrives. Missions / old targets alone do not.
    std::map<AbstractClass*, TechnoClass*> live;
    for (int i = 0; i < TechnoClass::Array->Count; ++i) {
        auto* unit = TechnoClass::Array->Items[i];
        if (unit) live[unit] = unit;
    }
    for (int i = 0; i < TechnoClass::Array->Count; ++i) {
        auto* unit = TechnoClass::Array->Items[i];
        if (!unit) continue;
        const auto old = observed.find(unit);
        if (old != observed.end() && old->second.id == unit->UniqueID &&
            old->second.owner == unit->Owner && unit->Health < old->second.health)
            lastCombat[unit->Owner] = now;
        current[unit] = {unit->UniqueID, unit->Owner, unit->Health};
        // YR's field at 0x120 is LastFireBulletFrame (old YRpp name).
        const int fired = unit->unknown_int_120;
        if (unit->Owner && fired > 0 && fired <= now && now - fired < QuietFrames) {
            // The target can die / disappear on the firing frame. Ground fire
            // (e.g. radiation) also has no live Techno target.
            lastCombat[unit->Owner] = std::max(lastCombat[unit->Owner], fired);
            const auto target = live.find(unit->Target);
            if (target != live.end() && nxprimary::enemy(target->second, unit->Owner)) {
                auto* victim = target->second->Owner;
                lastCombat[victim] = std::max(lastCombat[victim], fired);
            }
        }
        const auto owner = assets.find(unit->Owner);
        if (owner == assets.end()) continue;
        const auto kind = nxprimary::kind(unit);
        if (kind != AbstractType::Building && kind != AbstractType::Unit &&
            kind != AbstractType::Infantry && kind != AbstractType::Aircraft) continue;
        if (!present(unit, kind)) continue;
        using TypeFn = TechnoTypeClass* (__thiscall*)(TechnoClass*);
        auto* type = nxsellctl::vt<TypeFn>(unit, 0x84)(unit);
        if (!type) continue;
        if (kind == AbstractType::Building) {
            // Count construction / sale / packing animations until the actual
            // object disappears, so the CY-to-MCV transition never opens a gap.
            if (factory(static_cast<BuildingTypeClass*>(type))) ++owner->second.producers;
        } else if (baseUnit(type)) {
            ++owner->second.producers;
        } else if (combat(type, kind)) {
            owner->second.combatValue += std::max(0, type->Cost);
        }
    }
    // Destruction can remove the last wounded object between two snapshots.
    // A short quiet period also covers that gap, without holding a stale target.
    for (const auto& item : observed) {
        const auto next = current.find(item.first);
        if (item.second.health > 0 && (next == current.end() || next->second.id != item.second.id))
            lastCombat[item.second.owner] = now;
    }
    observed = std::move(current);
    for (auto& entry : assets) {
        const auto recent = lastCombat.find(entry.first);
        entry.second.inCombat = recent != lastCombat.end() && now - recent->second < QuietFrames;
    }
    for (const auto& entry : assets) {
        if (!shouldSurrender(entry.second, threshold, enabled) || !managed(entry.first)) continue;
        nxlog("NSURRENDER defeat f=%d house=%d producers=%d combat-value=%lld threshold=%d enabled=%d quiet=%d",
              now, entry.first->ArrayIndex, entry.second.producers,
              static_cast<long long>(entry.second.combatValue), threshold, int(enabled), QuietFrames);
        nxdialogue::noteSurrender(entry.first->ArrayIndex,now);
        defeat(entry.first);
    }
}
}

// Voluntary surrender must not veto normal elimination. Ares has already
// checked native defeat eligibility (including ShortGame and mobile bases).
// Keep the building-count guard for its earlier no-producer surrender branch;
// the configurable controller handles that branch separately for managed bots.
static void __cdecl nx_ares_defeat(HouseClass* house) {
    g_ares_bc = house->OwnedBuildings;
    ++g_ares_hit;
    if (house->OwnedBuildings == 0) nxsurrender::defeat(house);
}
