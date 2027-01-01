#pragma once

// Included after the primary/sale controllers. All engine calls use verified
// native vtable slots, not YRpp's MSVC-only JMP_THIS thunks.
#include <deque>

static bool nx_toy_hook_ready();

namespace nxtoy {
struct HouseTier { HouseClass* house; int tier; };
struct Copy {
    BuildingClass* building;
    HouseClass* house;
    TechnoTypeClass* type;
    DWORD buildingID, houseID, orderID;
    VeterancyStruct veterancy;
    int group, retry = 0;
    bool waiting = false;
};
static std::map<DWORD, HouseTier> tiers;
static std::deque<Copy> pending;
static std::set<DWORD> deliveredOrders;
static bool enabled[3]{};
static FILETIME stamp{};
static bool haveStamp = false;
static int configFrame = -10000, lastFrame = -1;
static TechnoClass* observedProduct = nullptr;
static BuildingClass* observedSource = nullptr;
static DWORD observedSourceID = 0;
static int observedExitCount = 0, observedExitMission = -99;
static FactoryClass* observedBuildingFactory = nullptr;

inline void readConfig(int now) {
    if (now >= configFrame && now - configFrame < 60) return;
    configFrame = now;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    const bool exists = GetFileAttributesExA(".\\NexGen.ini", GetFileExInfoStandard, &attr);
    if (exists) {
        if (haveStamp && CompareFileTime(&attr.ftLastWriteTime, &stamp) == 0) return;
        stamp = attr.ftLastWriteTime; haveStamp = true;
    } else haveStamp = false;
    const char* keys[]{"Hard_GodsToy", "Normal_GodsToy", "Easy_GodsToy"};
    for (int i = 0; i < 3; ++i) {
        char value[64] = "no";
        if (exists) snprintf(value, sizeof(value), "%s", nxini::read("Difficulty", keys[i], "no").c_str());
        std::string text = nxsellctl::upper(value);
        text.resize(text.find(';') == std::string::npos ? text.size() : text.find(';'));
        const auto first = text.find_first_not_of(" \t\r\n");
        if (first != std::string::npos) text = text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
        if (text != "YES" && text != "NO") {
            nxlog("NTOY invalid %s='%s'; keeping %s", keys[i], value, enabled[i] ? "yes" : "no");
            continue;
        }
        enabled[i] = text == "YES";
        nxlog("NTOY config %s=%s", keys[i], enabled[i] ? "yes" : "no");
    }
}
inline void registerHouse(HouseClass* h, int tier) {
    tiers[h->UniqueID] = {h, tier}; // capture BEFORE the engine difficulty is normalized
    nxlog("NTOY house=%d lobby-tier=%d", h->ArrayIndex, tier);
}
// Selection is per owner and independent of the production-copy switch.
inline const char* maneuverFile(HouseClass* h) {
    static const char* paths[] = {
        ".\\Client\\RA2AI\\Maneuver_Hard.native",
        ".\\Client\\RA2AI\\Maneuver_Normal.native",
        ".\\Client\\RA2AI\\Maneuver_Easy.native"
    };
    if (h) {
        const auto pos = tiers.find(h->UniqueID);
        if (pos != tiers.end() && pos->second.house == h &&
            unsigned(pos->second.tier) < 3) return paths[pos->second.tier];
    }
    return ".\\Client\\RA2AI\\Maneuver.native";
}
inline bool active(HouseClass* h) {
    if (!g_ai_disabled || !nxsellctl::ai(h)) return false;
    const auto found = tiers.find(h->UniqueID);
    return found != tiers.end() && found->second.house == h && enabled[found->second.tier];
}
inline TechnoClass* liveProduct(TechnoClass* p, DWORD id) {
    auto* arr = TechnoClass::Array.get();
    if (arr) for (int i = 0; i < arr->Count; ++i)
        if (arr->Items[i] == p) return p->UniqueID == id && p->IsAlive && p->Health > 0 ? p : nullptr;
    return nullptr;
}
inline void observeExit(BuildingClass* b, TechnoClass* product) {
    // Recursive native redirection to an idle factory updates the actual source.
    // Ares cloning-vat products have different pointers and cannot overwrite it.
    if (observedProduct && product == observedProduct) {
        observedSource = b;
        observedSourceID = b->UniqueID;
        observedExitMission = int(b->CurrentMission);
        observedBuildingFactory = b->Factory;
        ++observedExitCount;
    }
}
inline bool eligible(BuildingClass* b, HouseClass* h, int group) {
    return b && b->Type && b->Owner == h && !b->Type->Cloning && nxprimary::category(b) == group;
}

// Membership and identity must be checked before reading an object after
// House::Place: a failed native exit can remove the completed product.
inline TechnoClass* presentProduct(TechnoClass* p, DWORD id) {
    auto* arr = TechnoClass::Array.get();
    if (p && arr) for (int i = 0; i < arr->Count; ++i)
        if (arr->Items[i] == p) return p->UniqueID == id ? p : nullptr;
    return nullptr;
}
inline FactoryClass* presentFactory(FactoryClass* f, DWORD id) {
    auto* arr = FactoryClass::Array.get();
    if (f && arr) for (int i = 0; i < arr->Count; ++i)
        if (arr->Items[i] == f) return f->UniqueID == id ? f : nullptr;
    return nullptr;
}

inline BuildingClass* occupiedPaidExit(HouseClass* h, TechnoClass* product) {
    if (!g_ai_disabled || !product ||
        (!nxsellctl::ai(h) && !nx_player_tactical_active(h))) return nullptr;
    // Use the same native source lookup as House::Place (4FB0E0). Its
    // allowOccupied=false test does not exclude an unloading war factory
    // whose Building::Factory pointer is null after the preceding delivery.
    using FindFn = BuildingClass* (__thiscall*)(TechnoClass*, bool, bool);
    auto* source = nxsellctl::vt<FindFn>(product, 0x190)(product, false, true);
    if (!source || source->Owner != h || !source->Type || source->Type->Naval ||
        !source->Type->WeaponsFactory || source->Factory) return nullptr;
    using MissionFn = Mission (__thiscall*)(BuildingClass*);
    const auto mission = [](BuildingClass* b) {
        return nxsellctl::vt<MissionFn>(b, 0x184)(b);
    };
    if (mission(source) != Mission::Unload) return nullptr;
    // Reproduce only the native busy-exit fallback at 443C60: another
    // building of exactly this type, in Guard, with no attached factory.
    // If one exists, let the normal call redirect the paid product there.
    for (int i = 0; i < h->Buildings.Count; ++i) {
        auto* other = h->Buildings.Items[i];
        if (other && other != source && other->Type == source->Type &&
            mission(other) == Mission::Guard && !other->Factory) return nullptr;
    }
    // With no alternate exit, KickOutUnit returns Pending (1). House::Place
    // accepts Pending only when source->Factory is non-null; otherwise it
    // calls CancelProduction and deletes the completed paid object. Leave
    // the original queue intact so the existing executor can retry.
    return source;
}

inline bool deliver(HouseClass* h, int rtti, int heap, bool naval, CellStruct* cell) {
    const int now = static_cast<int>(Unsorted::CurrentFrame);
    readConfig(now);
    const int group = rtti == int(AbstractType::InfantryType) ? 0 :
                      rtti == int(AbstractType::UnitType) ? (naval ? 2 : 1) : -1;
    // Aircraft have their own primary production queue. Observe the paid
    // aircraft before HousePlace clears the factory. Keep aircraft outside
    // the infantry, land and naval clone groups.
    const bool aircraft = rtti == int(AbstractType::AircraftType);
    FactoryClass* f = aircraft ? h->Primary_ForAircraft :
                      group == 0 ? h->Primary_ForInfantry :
                      group == 1 ? h->Primary_ForVehicles : group == 2 ? h->Primary_ForShips : nullptr;
    TechnoClass* product = f && f->Owner == h && f->Object && f->Production.Value == 54 ? f->Object : nullptr;
    TechnoTypeClass* type = nullptr;
    const DWORD order = product ? product->UniqueID : 0;
    const DWORD factoryID = f ? f->UniqueID : 0;
    const int beforeHealth = product ? product->Health : -1;
    const int beforeAlive = product ? int(product->IsAlive) : -1;
    const int beforeMap = product ? int(product->IsOnMap) : -1;
    const int beforeLimbo = product ? int(product->InLimbo) : -1;
    bool matches = false;
    if (product) {
        using TypeFn = TechnoTypeClass* (__thiscall*)(TechnoClass*);
        type = nxsellctl::vt<TypeFn>(product, 0x84)(product);
        const auto kind = nxprimary::kind(product);
        matches = type && (aircraft ? kind == AbstractType::Aircraft &&
            static_cast<AircraftTypeClass*>(type)->ArrayIndex == heap : group == 0 ? kind == AbstractType::Infantry &&
            static_cast<InfantryTypeClass*>(type)->ArrayIndex == heap : kind == AbstractType::Unit &&
            static_cast<UnitTypeClass*>(type)->ArrayIndex == heap && type->Naval == naval);
    }
    if (group == 1 && matches) {
        if (auto* occupied = occupiedPaidExit(h, product)) {
            nxlog("NDELIVERWAIT f=%d house=%d product=%p uid=%lu type=%s source=%p source_uid=%lu reason=occupied-war-factory",
                  now, h->ArrayIndex, product, order, type->ID, occupied, occupied->UniqueID);
            return false;
        }
    }
    // Diagnostic observation applies to every paid product. Clone entitlement
    // retains exactly its prior difficulty, type, hook and deduplication gates.
    const bool cloneEligible = group >= 0 && product && matches && active(h) && nx_toy_hook_ready() && !deliveredOrders.count(order);
    observedProduct = product; observedSource = nullptr; observedSourceID = 0;
    observedExitCount = 0; observedExitMission = -99; observedBuildingFactory = nullptr;
    // Audited 4FB0E0 returns AL and uses RET 10h. Observe its actual result;
    // neither queue consumption nor placement follows merely from dispatch.
    using PlaceFn = bool (__thiscall*)(HouseClass*, int, int, int, CellStruct*);
    const bool delivered = reinterpret_cast<PlaceFn>(0x4FB0E0)(h, rtti, heap, naval, cell);
    BuildingClass* source = observedSource;
    const DWORD sourceID = observedSourceID;
    observedProduct = nullptr; observedSource = nullptr;
    auto* after = presentProduct(product, order);
    auto* afterFactory = presentFactory(f, factoryID);
    auto* afterSource = nx_live_building(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(source)));
    if (afterSource && afterSource->UniqueID != sourceID) afterSource = nullptr;
    nxlog("NDELIVER f=%d house=%d rtti=%d heap=%d naval=%d engine=%d product=%p uid=%lu type=%s matches=%d "
          "before_hp=%d before_alive=%d before_map=%d before_limbo=%d present=%d after_hp=%d after_alive=%d after_map=%d after_limbo=%d "
          "factory=%p factory_uid=%lu factory_present=%d queue_product=%p source=%p source_uid=%lu source_present=%d source_hp=%d "
          "exit_calls=%d exit_mission=%d exit_factory=%p",
          now,h->ArrayIndex,rtti,heap,int(naval),int(delivered),product,order,type ? type->ID : "-",int(matches),
          beforeHealth,beforeAlive,beforeMap,beforeLimbo,int(after!=nullptr),after ? after->Health : -1,
          after ? int(after->IsAlive) : -1,after ? int(after->IsOnMap) : -1,after ? int(after->InLimbo) : -1,
          f,factoryID,int(afterFactory!=nullptr),afterFactory ? afterFactory->Object : nullptr,
          source,sourceID,int(afterSource!=nullptr),afterSource ? afterSource->Health : -1,
          observedExitCount,observedExitMission,observedBuildingFactory);
    if (!cloneEligible || !delivered || !source || !after || !after->IsAlive || after->Health <= 0 || after->Owner != h) return delivered;
    if (!deliveredOrders.insert(order).second) return delivered;
    int count = 0;
    for (int i = 0; i < h->Buildings.Count; ++i) {
        auto* b = h->Buildings.Items[i];
        if (b == source || !eligible(b, h, group)) continue;
        pending.push_back({b, h, type, b->UniqueID, h->UniqueID, order, after->Veterancy, group});
        ++count;
    }
    nxlog("NTOY order=%lu house=%d type=%s source=%p copies=%d", order, h->ArrayIndex, type->ID, source, count);
    return delivered;
}

inline void tick() {
    const int now = static_cast<int>(Unsorted::CurrentFrame);
    if (now < lastFrame) {
        pending.clear(); deliveredOrders.clear(); tiers.clear();
        configFrame = -10000; haveStamp = false;
    }
    lastFrame = now;
    readConfig(now);
    // One creation attempt per frame, with independent retry times. A blocked
    // exit neither loses its copy nor blocks the paid queue/another factory.
    for (size_t left = pending.size(); left; --left) {
        Copy copy = pending.front(); pending.pop_front();
        auto* b = nx_live_building(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(copy.building)));
        if (!b || b->UniqueID != copy.buildingID || b->Owner != copy.house ||
            b->Owner->UniqueID != copy.houseID || !active(b->Owner) ||
            !nxsellctl::completed(b) || b->Type->Cloning ||
            b->Type->Factory != (copy.group == 0 ? AbstractType::InfantryType : AbstractType::UnitType) ||
            (copy.group != 0 && b->Type->Naval != (copy.group == 2))) continue;
        if (now < copy.retry) { pending.push_back(copy); continue; }
        // Do not let the native busy-war-factory fallback redirect this copy
        // to another exit; this entitlement belongs to exactly this building.
        if (!eligible(b, b->Owner, copy.group) || b->CurrentMission == Mission::Unload ||
            b->QueuedMission == Mission::Unload) {
            copy.retry = now + 15; pending.push_back(copy); continue;
        }
        using CreateFn = ObjectClass* (__thiscall*)(TechnoTypeClass*, HouseClass*);
        auto create = reinterpret_cast<CreateFn>((*reinterpret_cast<void***>(copy.type))[0x8C / 4]);
        auto* unit = static_cast<TechnoClass*>(create(copy.type, b->Owner));
        if (!unit) { copy.retry = now + 30; pending.push_back(copy); return; }
        unit->Veterancy = copy.veterancy;
        const DWORD id = unit->UniqueID;
        using ExitFn = KickOutResult (__thiscall*)(BuildingClass*, TechnoClass*, CellStruct);
        CellStruct exit; exit.X = exit.Y = -1;
        const auto result = nxsellctl::vt<ExitFn>(b, 0x100)(b, unit, exit);
        if (result == KickOutResult::Succeeded) {
            nxlog("NTOY copy order=%lu house=%d building=%p type=%s unit=%lu cell=(%d,%d)",
                  copy.orderID, b->Owner->ArrayIndex, b, copy.type->ID, id, unit->Location.X/256, unit->Location.Y/256);
        } else {
            // Same disposal path as Ares' native cloning on a failed exit.
            if (liveProduct(unit, id)) {
                using DeleteFn = void (__thiscall*)(TechnoClass*);
                nxsellctl::vt<DeleteFn>(unit, 0xF8)(unit);
            }
            if (!copy.waiting) nxlog("NTOY waiting order=%lu building=%p type=%s result=%d", copy.orderID, b, copy.type->ID, int(result));
            copy.waiting = true; copy.retry = now + 30; pending.push_back(copy);
        }
        return;
    }
}
} // namespace nxtoy
