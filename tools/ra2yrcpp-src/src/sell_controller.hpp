#pragma once

// Included after nxlog, nx_live_building and nx_request_sell in nexgen.cpp.
#include "sell_prediction.hpp"
#include "spawned_salvo.hpp"
#include <AircraftClass.h>
#include <SpawnManagerClass.h>
#include <RocketLocomotionClass.h>
#include <BulletClass.h>
#include <WarheadTypeClass.h>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace nxsellctl {

struct Config {
    bool nuclear = false, emergency = false;
    std::set<std::string> buildings;
};
struct Tracked {
    BuildingClass* building = nullptr;
    HouseClass* owner = nullptr;
    DWORD id = 0;
    int seen = -1, lastRequest = -10000, lastKept = -10000;
    bool requested = false;
    uint64_t attackers = 0;
    nxsell::History history;
};
struct Target {
    BuildingClass* building = nullptr;
    Tracked* tracked = nullptr;
    nxsell::Input prediction;
    uint64_t signature = 1469598103934665603ULL;
    double scheduledRate = 0;
    int longestROF = 0, incoming = 0;
    bool unknown = false;
};

static Config config;
static std::map<DWORD, Tracked> tracked;
static int lastFrame = -1, configFrame = -10000;
static FILETIME configStamp{};
static bool haveConfigStamp = false;
static std::set<std::pair<uintptr_t, unsigned>> fallbackLogged;

inline int frame() { return static_cast<int>(Unsorted::CurrentFrame); }
inline std::string upper(const char* value) {
    std::string result;
    if (value) for (; *value; ++value) result.push_back(char(std::toupper(static_cast<unsigned char>(*value))));
    return result;
}
inline bool setting(const char* key) {
    char value[32]{};
    GetPrivateProfileStringA("SellMechanism", key, "no", value, sizeof(value), ".\\NexGen.ini");
    std::string normalized = upper(value);
    normalized = normalized.substr(0, normalized.find(';'));
    const auto first = normalized.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return false;
    normalized = normalized.substr(first, normalized.find_last_not_of(" \t\r\n") - first + 1);
    return normalized == "YES" || normalized == "TRUE" || normalized == "ON" || normalized == "1";
}
inline void readConfig() {
    const int now = frame();
    if (now >= configFrame && now - configFrame < 60) return;
    configFrame = now;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExA(".\\NexGen.ini", GetFileExInfoStandard, &attr)) {
        config = Config{}; haveConfigStamp = false; return;
    }
    if (haveConfigStamp && CompareFileTime(&attr.ftLastWriteTime, &configStamp) == 0) return;
    configStamp = attr.ftLastWriteTime; haveConfigStamp = true;
    Config next;
    next.nuclear = setting("SellSovietPowerAfterNuclear");
    next.emergency = setting("EmergencySell");
    char list[8192]{};
    GetPrivateProfileStringA("SellMechanism", "EmergencySellBuildings", "", list, sizeof(list), ".\\NexGen.ini");
    std::string token;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(list); ; ++p) {
        if (*p == ',' || *p == ';' || *p == 0 || std::isspace(*p)) {
            if (!token.empty()) { next.buildings.insert(token); token.clear(); }
            if (*p == ';' || !*p) break;
        } else token.push_back(char(std::toupper(*p)));
    }
    config = next;
    nxlog("NSELL config nuclear=%d emergency=%d types=%u", config.nuclear, config.emergency,
          static_cast<unsigned>(config.buildings.size()));
}

inline bool ai(HouseClass* h) {
    return h && h->Type && !h->IsHumanPlayer && !h->IsInPlayerControl
        && !h->Defeated && !h->IsGameOver && !h->Type->MultiplayPassive
        && h != HouseClass::CurrentPlayer && h != HouseClass::Observer;
}
inline bool placed(BuildingClass* b) {
    return b && b->Type && ai(b->Owner) && b->IsAlive && b->Health > 0
        && !b->InLimbo && b->IsOnMap && b->ActuallyPlacedOnMap;
}
inline bool completed(BuildingClass* b) {
    return placed(b) && b->CurrentMission != Mission::Construction
        && b->QueuedMission != Mission::Construction && b->BState != static_cast<int>(BStateType::Construction)
        && b->CurrentMission != Mission::Selling && b->QueuedMission != Mission::Selling;
}
inline bool candidate(BuildingClass* b) {
    return completed(b) && !b->Type->Unsellable && !b->BeingWarpedOut
        && !b->WarpingOut && !b->TemporalTargetingMe && !b->IsImmobilized;
}
inline bool barracks(BuildingClass* b) {
    return b->Type->GDIBarracks || b->Type->NODBarracks || b->Type->YuriBarracks
        || b->Type->Factory == AbstractType::InfantryType;
}
template<class Function> inline Function vt(TechnoClass* object, unsigned byteOffset) {
    return reinterpret_cast<Function>((*reinterpret_cast<void***>(object))[byteOffset / sizeof(void*)]);
}
inline void hash(uint64_t& signature, uint64_t value) {
    signature ^= value; signature *= 1099511628211ULL;
}
inline bool ordinary(WarheadTypeClass* wh) {
    return wh && !wh->MindControl && !wh->Temporal && !wh->IsLocomotor
        && !wh->IvanBomb && !wh->Parasite && !wh->Airstrike && !wh->NukeMaker
        && !wh->Radiation && !wh->CausesDelayKill && !wh->Culling;
}
inline bool straight(BulletTypeClass* p) {
    // Includes the ordinary parabolic Cannon used by Rhino and Grizzly tanks.
    return p && !p->Dropping && !p->Vertical && !p->Floater
        && !p->Airburst && !p->Inaccurate && !p->FlakScatter && !p->Bouncy
        // Acceleration defaults to 3 even for Cannon, but the non-homing,
        // non-vertical path never uses it (Bullet Update at 0x4666E0).
        && !p->Proximity && !p->Degenerates && p->ROT <= 0
        && !p->ShrapnelWeapon && p->Cluster <= 1;
}
inline void fallback(TechnoTypeClass* type, WeaponTypeClass* weapon, unsigned reasons, FireError error) {
    if (!fallbackLogged.insert({reinterpret_cast<uintptr_t>(weapon), reasons}).second) return;
    BulletTypeClass* p = weapon ? weapon->Projectile : nullptr;
    // Reasons: 1 missing type; 2 damage/burst/ROF; 4 special warhead;
    // 8 trajectory; 16 special weapon; 32 transported; 64 finite ammunition;
    // 128 aiming; 256 aircraft; 512 boosted building; 1024 zero damage;
    // 2048 unsupported flight estimate.
    nxlog("NSELL model-fallback type=%s weapon=%s reason=0x%X ammo=%d burst=%d rof=%d fire-error=%d projectile=%s arc=%d rot=%d acceleration=%d cluster=%d dropping=%d vertical=%d inaccurate=%d",
          type ? type->ID : "?", weapon ? weapon->ID : "?", reasons, type ? type->Ammo : 0,
          weapon ? weapon->Burst : 0, weapon ? weapon->ROF : 0, static_cast<int>(error),
          p ? p->ID : "?", p ? p->Arcing : 0, p ? p->ROT : 0, p ? p->Acceleration : 0,
          p ? p->Cluster : 0, p ? p->Dropping : 0, p ? p->Vertical : 0, p ? p->Inaccurate : 0);
}
inline bool hasAbility(TechnoClass* u, TechnoTypeClass* type, bool AbilitiesStruct::*ability) {
    return (u->Veterancy.IsVeteran() && type->VeteranAbilities.*ability)
        || (u->Veterancy.IsElite() && (type->VeteranAbilities.*ability || type->EliteAbilities.*ability));
}
inline double targetDamage(double damage, WarheadTypeClass* wh, BuildingClass* target, int impactDistance=0) {
    if (damage <= 0 || !ordinary(wh) || target->IronCurtainTimer.GetTimeLeft() > 0) return 0;
    // House::ArmorMultiplier incorporates the country's global ArmorMult.
    // Its building/defense category multiplier remains separate.
    double armor = target->ArmorMultiplier * target->Owner->ArmorMultiplier;
    armor *= target->Type->IsBaseDefense ? target->Owner->Type->ArmorDefensesMult
                                       : target->Owner->Type->ArmorBuildingsMult;
    if (hasAbility(target, target->Type, &AbilitiesStruct::STRONGER)) armor *= RulesClass::Instance->VeteranArmor;
    if (!std::isfinite(armor) || armor <= 0 || !std::isfinite(damage)) return 0;
    int raw = std::max(1, int(std::min(100000000.0, std::floor(damage / armor + 0.5))));
    // The game's damage/verses routine is read-only and also observes any
    // compatible extension hook. Distance zero is an aimed direct hit estimate.
    using TotalDamage = int (__fastcall*)(int, const WarheadTypeClass*, Armor, int);
    return std::max(0, reinterpret_cast<TotalDamage>(0x489180)(raw, wh, target->Type->Armor, impactDistance));
}
inline double distance(const CoordStruct& a, const CoordStruct& b) {
    double x = double(a.X) - b.X, y = double(a.Y) - b.Y, z = double(a.Z) - b.Z;
    return std::sqrt(x*x + y*y + z*z);
}

inline void attacker(Target& target, TechnoClass* u) {
    BuildingClass* b = target.building;
    if (!u || !u->Owner || u->Owner == b->Owner || !u->IsAlive || u->Health <= 0
        || u->InLimbo || !u->IsOnMap || u->Deactivated || u->TemporalTargetingMe
        || u->BeingWarpedOut || u->WarpingOut || u->EMPLockRemaining || u->Ammo == 0) return;
    using Select = int (__thiscall*)(TechnoClass*, AbstractClass*);
    using GetWeapon = WeaponStruct* (__thiscall*)(TechnoClass*, int);
    using Close = bool (__thiscall*)(TechnoClass*, AbstractClass*, int);
    using Error = FireError (__thiscall*)(TechnoClass*, AbstractClass*, int, bool);
    using Type = TechnoTypeClass* (__thiscall*)(TechnoClass*);
    const int index = vt<Select>(u, 0x2E4)(u, b);
    if (index < 0 || index >= TechnoTypeClass::MaxWeapons) return;
    WeaponStruct* entry = vt<GetWeapon>(u, 0x3F8)(u, index);
    WeaponTypeClass* weapon = entry ? entry->WeaponType : nullptr;
    if (!weapon || !vt<Close>(u, 0x3A8)(u, b, index)) return;
    FireError error = vt<Error>(u, 0x3C0)(u, b, index, false);
    if (error != FireError::OK && error != FireError::REARM
        && error != FireError::FACING && error != FireError::ROTATING) return;
    ++target.prediction.attackers;
    hash(target.signature, u->UniqueID); hash(target.signature, reinterpret_cast<uintptr_t>(weapon));
    TechnoTypeClass* type = vt<Type>(u, 0x84)(u);
    double nominalROF = weapon->ROF * u->Owner->ROFMultiplier;
    if (type && hasAbility(u, type, &AbilitiesStruct::ROF)) nominalROF *= RulesClass::Instance->VeteranROF;
    const int nominalPeriod = nominalROF > 0 && std::isfinite(nominalROF)
        ? std::max(1, int(std::ceil(std::min(3600.0, nominalROF)))) : nxsell::UnknownCycleFrames;
    const int observedPeriod = u->ROF > 0 && u->DiskLaserTimer.HasStarted()
        ? std::min(3600, u->ROF) : 0;
    // Collect a full-reload reference even when aiming, a special projectile,
    // Burst, or finite ammunition forces this attacker to use observed loss.
    // A burst's live timer can be only 3..5 frames, so retain the full ROF too.
    target.longestROF = std::max(target.longestROF, std::max(nominalPeriod, observedPeriod));
    unsigned reasons = 0;
    if (!type) reasons |= 1;
    if (weapon->Damage <= 0 || weapon->Burst != 1 || weapon->ROF <= 0) reasons |= 2;
    if (!ordinary(weapon->Warhead)) reasons |= 4;
    if (!straight(weapon->Projectile)) reasons |= 8;
    if (weapon->Spawner || weapon->LimboLaunch || weapon->Suicide || weapon->IsRailgun
        || weapon->IsSonic || weapon->UseFireParticles || weapon->UseSparkParticles
        || weapon->IsMagBeam || weapon->IsRadBeam || weapon->DiskLaser || weapon->DrainWeapon
        || weapon->Charges) reasons |= 16;
    if (u->Transporter || u->BunkerLinkedItem) reasons |= 32;
    if (type && type->Ammo >= 0) reasons |= 64;
    if (error != FireError::OK && error != FireError::REARM) reasons |= 128;
    using What = AbstractType (__thiscall*)(TechnoClass*);
    AbstractType kind = vt<What>(u, 0x2C)(u);
    if (kind == AbstractType::Aircraft) reasons |= 256;
    if (kind == AbstractType::Building) {
        auto* firingBuilding = static_cast<BuildingClass*>(u);
        if (firingBuilding->IsOverpowered || firingBuilding->SupportingPrisms
            || firingBuilding->PrismStage != PrismChargeState::Idle) reasons |= 512;
    }
    if (reasons) { fallback(type, weapon, reasons, error); target.unknown = true; return; }
    double raw = weapon->Damage * u->Owner->FirepowerMultiplier * u->FirepowerMultiplier;
    if (hasAbility(u, type, &AbilitiesStruct::FIREPOWER)) raw *= RulesClass::Instance->VeteranCombat;
    double damage = targetDamage(raw, weapon->Warhead, b);
    if (damage <= 0) { fallback(type, weapon, 1024, error); target.unknown = true; return; }
    // GetROF/0x6FCFA0 consumes Scenario RNG! Never call it for prediction.
    // DiskLaserTimer is the shared rearm timer (0x6FDD50 also sets it for guns).
    int period = observedPeriod > 0 ? observedPeriod : nominalPeriod;
    period = std::max(1, std::min(3600, period));
    double flight = 0;
    if (!weapon->Projectile->Inviso && !weapon->IsLaser && !weapon->IsElectricBolt) {
        const double horizontal = std::hypot(double(u->Location.X) - b->Location.X,
                                             double(u->Location.Y) - b->Location.Y);
        // WeaponType::GetSpeed/0x773070 chooses actual initial speed from
        // projectile physics and distance; its result can differ from Speed=.
        using Speed = int (__thiscall*)(WeaponTypeClass*, int);
        int speed = reinterpret_cast<Speed>(0x773070)(weapon, int(horizontal));
        if (speed <= 0) { fallback(type, weapon, 2048, error); target.unknown = true; return; }
        if (weapon->Projectile->Arcing) {
            flight = nxsell::ballisticFlight(horizontal, double(b->Location.Z) - u->Location.Z,
                                            speed, RulesClass::Instance->Gravity);
        } else flight = distance(u->Location, b->Location) / speed;
        if (!std::isfinite(flight) || flight > 3600) { fallback(type, weapon, 2048, error); target.unknown = true; return; }
    }
    target.prediction.shots.push_back({std::max(1, u->DiskLaserTimer.GetTimeLeft()) + flight, damage, period});
    target.scheduledRate += damage / period;
    target.longestROF = std::max(target.longestROF, period);
}

inline void projectile(Target& target, BulletClass* bullet) {
    if (!bullet || !bullet->Type || bullet->InLimbo || !bullet->IsAlive || bullet->Health <= 0) return;
    ++target.incoming;
    if (!ordinary(bullet->WH) || !straight(bullet->Type)) { target.unknown = true; return; }
    const bool arc = bullet->Type->Arcing;
    double speed = std::sqrt(bullet->Velocity.X * bullet->Velocity.X
        + bullet->Velocity.Y * bullet->Velocity.Y + (arc ? 0 : bullet->Velocity.Z * bullet->Velocity.Z));
    if (speed <= 0.1 || !std::isfinite(speed)) { target.unknown = true; return; }
    double damage = targetDamage(double(bullet->Health) * bullet->DamageMultiplier / 256.0,
                                 bullet->WH, target.building);
    if (damage <= 0) return;
    double remaining = arc
        ? std::hypot(double(bullet->Location.X) - bullet->TargetCoords.X,
                     double(bullet->Location.Y) - bullet->TargetCoords.Y)
        : distance(bullet->Location, bullet->TargetCoords);
    double eta = remaining / speed;
    eta = std::max(eta, double(bullet->Data.ArmTimer.GetTimeLeft()));
    if (!std::isfinite(eta) || eta > 3600) { target.unknown = true; return; }
    target.prediction.shots.push_back({std::max(1.0, eta), damage, 0});
}

#include "sell_spawned.hpp"

inline int sellFrames(BuildingClass* b) {
    const auto& animation = b->Type->BuildingAnimFrame[static_cast<int>(BStateType::Construction)];
    return nxsell::animationFrames(animation.FrameCount, animation.FrameDuration,
                                  RulesClass::Instance->BuildupTime);
}
inline Tracked& track(BuildingClass* b) {
    Tracked& state = tracked[b->UniqueID];
    if (state.building != b || state.owner != b->Owner) {
        state = Tracked{}; state.building = b; state.owner = b->Owner; state.id = b->UniqueID;
        state.history.reset(frame(), b->Health);
    }
    state.seen = frame();
    state.history.observe(frame(), b->Health);
    return state;
}
inline bool request(BuildingClass* b, Tracked& state, const char* reason, const nxsell::Decision* decision,
                    int attackers = 0, int incoming = 0, const nxsell::Input* prediction = nullptr) {
    const int now = frame();
    if (now - state.lastRequest < 15) return false;
    // No cached pointer crosses a mutation without a fresh registry/generation check.
    BuildingClass* live = nx_live_building(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(b)));
    if (live != b || !live || live->UniqueID != state.id || live->Owner != state.owner || !candidate(live)) return false;
    state.lastRequest = now;
    const int hp = b->Health, hi = b->Owner->ArrayIndex, needed = sellFrames(b);
    const std::string name = b->Type->ID;
    bool accepted = nx_request_sell(b);
    state.requested = accepted;
    nxlog("NSELL f=%d h=%d id=%lu type=%s reason=%s hp=%d attackers=%d incoming=%d ttk=%.1f no-repair-ttk=%.1f sell=%d late=%d model=%s accepted=%d rate=%.3f obs-span=%d cycle=%d ready=%d hits=%d",
          now, hi, static_cast<unsigned long>(state.id), name.c_str(), reason, hp, attackers, incoming,
          decision ? decision->deathFrames : -1.0, decision ? decision->sellingDeathFrames : -1.0,
          needed, decision ? decision->late : 0,
          decision ? decision->model : "nuclear-completed", accepted,
          prediction ? prediction->netDamagePerFrame : 0.0, prediction ? prediction->observationSpan : 0,
          prediction ? prediction->referenceCycle : 0, prediction ? prediction->observedRateReady : 0,
          prediction ? prediction->damageSamples : 0);
    // A rejected engine request does not justify issuing another mutation this
    // frame: its internal extension hooks may still have changed the registry.
    return true;
}

inline void tick() {
    const int now = frame();
    if (now == lastFrame) return; // the surrounding hook may visit every house
    if (now < lastFrame) { tracked.clear(); fallbackLogged.clear(); configFrame = -10000; haveConfigStamp = false; }
    lastFrame = now;
    readConfig();
    if (!config.nuclear && !config.emergency) { tracked.clear(); return; }
    auto* buildings = BuildingClass::Array.get();
    if (!buildings || !buildings->Items) return;
    std::vector<BuildingClass*> smallPower;
    std::set<HouseClass*> nuclearOwners;
    std::vector<Target> targets;
    std::map<AbstractClass*, std::size_t> targetByPointer;
    for (int i = 0; i < buildings->Count; ++i) {
        BuildingClass* b = buildings->Items[i];
        if (!placed(b)) continue;
        Tracked& state = track(b);
        if (state.requested) {
            if (b->CurrentMission == Mission::Selling || b->QueuedMission == Mission::Selling) continue;
            if (now - state.lastRequest < 30) continue;
            state.requested = false;
            nxlog("NSELL f=%d id=%lu sell-mission-not-active retry-enabled", now, static_cast<unsigned long>(state.id));
        }
        if (!completed(b)) continue;
        const std::string id = upper(b->Type->ID);
        if (config.nuclear && b->Owner->Type->SideIndex == 1) {
            if (id == "NANRCT") nuclearOwners.insert(b->Owner);
            else if (id == "NAPOWR" && candidate(b)) smallPower.push_back(b);
        }
        if (!config.emergency || !candidate(b) || barracks(b) || !config.buildings.count(id)) continue;
        // Iron Curtain / Force Shield suspends ordinary damage. A pre-shield
        // damage slope must never cause a sale while the building is protected.
        if (b->IronCurtainTimer.GetTimeLeft() > 0) { state.history.reset(now, b->Health); continue; }
        Target target; target.building = b; target.tracked = &state;
        target.prediction.hp = b->Health; target.prediction.maxHP = b->Type->Strength;
        target.prediction.sellFrames = sellFrames(b);
        targetByPointer[b] = targets.size(); targets.push_back(target);
    }
    // Drop dead/transferred generations before calling any operation which may
    // create/destroy native objects. This also bounds history memory.
    for (auto it = tracked.begin(); it != tracked.end();) {
        if (it->second.seen != now) {
            if (it->second.requested) nxlog("NSELL f=%d id=%lu removed-after-request (completion-or-destruction)",
                                          now, static_cast<unsigned long>(it->first));
            it = tracked.erase(it);
        } else ++it;
    }
    if (!targets.empty()) {
        auto* units = TechnoClass::Array.get();
        if (units && units->Items) for (int i = 0; i < units->Count; ++i) {
            TechnoClass* u = units->Items[i];
            if (!u || !u->Target) continue;
            auto found = targetByPointer.find(u->Target);
            if (found != targetByPointer.end()) attacker(targets[found->second], u);
        }
        auto* bullets = BulletClass::Array.get();
        if (bullets && bullets->Items) for (int i = 0; i < bullets->Count; ++i) {
            BulletClass* bullet = bullets->Items[i];
            if (!bullet || !bullet->Target) continue;
            auto found = targetByPointer.find(bullet->Target);
            if (found != targetByPointer.end()) projectile(targets[found->second], bullet);
        }
        spawnedSalvos(targets, targetByPointer);
    }
    Target* urgent = nullptr;
    Target* sale = nullptr;
    nxsell::Decision urgentDecision, saleDecision;
    for (Target& target : targets) {
        Tracked& state = *target.tracked;
        nxsell::Input& in = target.prediction;
        // A change of shooters invalidates the old net-rate regression. Known
        // guns still have their current weapon/rearm/projectile schedule.
        if (state.attackers != target.signature) {
            int lastHit = state.history.lastHit;
            state.history.reset(now, in.hp);
            state.history.lastHit = lastHit;
            state.attackers = target.signature;
        }
        const int referenceCycle = target.longestROF > 0 ? target.longestROF : nxsell::UnknownCycleFrames;
        state.history.retainedFrames = std::max(450, referenceCycle * 3 + 30);
        in.allShotsKnown = !target.unknown;
        nxsell::applyObservedHistory(in, state.history, now, referenceCycle, target.scheduledRate,
            target.building->IsBeingRepaired || target.building->Type->SelfHealing);
        const int recent = std::max(90, std::min(450, target.longestROF * 2 + 15));
        in.hasRecentDamage = state.history.lastHit >= 0 && now - state.history.lastHit <= recent;
        if (!in.attackers && !target.incoming) { state.history.reset(now, in.hp); continue; }
        const nxsell::Decision decision = nxsell::predict(in);
        if (!decision.sell || now - state.lastRequest < 15) continue;
        if (!urgent || decision.sellingDeathFrames < urgentDecision.sellingDeathFrames) {
            urgent = &target; urgentDecision = decision;
        }
        // Preserve the shield opportunity for the most urgent building.
        // A protected factory must not suppress another eligible sale.
        if (nx_last_vehicle_factory(target.building)) {
            if (now - state.lastKept >= 90) {
                state.lastKept = now;
                nxlog("NSELL keep f=%d h=%d id=%lu type=%s reason=last-land-factory hp=%d attackers=%d",
                      now, state.owner->ArrayIndex, static_cast<unsigned long>(state.id),
                      target.building->Type->ID, target.building->Health, in.attackers);
            }
            continue;
        }
        if (!sale || decision.sellingDeathFrames < saleDecision.sellingDeathFrames) {
            sale = &target; saleDecision = decision;
        }
    }
    if (urgent && nx_super_emergency(urgent->building)) {
        urgent->tracked->history.reset(now, urgent->building->Health);
        return;
    }
    if (sale && sale != urgent && nx_super_emergency(sale->building)) {
        sale->tracked->history.reset(now, sale->building->Health);
        return;
    }
    if (sale && request(sale->building, *sale->tracked, "emergency", &saleDecision,
                        sale->prediction.attackers, sale->incoming, &sale->prediction)) return;
    for (BuildingClass* b : smallPower) {
        if (nuclearOwners.count(b->Owner) && request(b, tracked[b->UniqueID], "nuclear-replaces-small-power", nullptr)) return;
    }
}

} // namespace nxsellctl
