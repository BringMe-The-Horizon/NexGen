#pragma once

// Included by nexgen.cpp after the event/log helpers. This is the sole owner
// of native miner assignments; Python discovers ownership through IPC bit 0.
#include "miner_core.hpp"
#include "miner_hooks.hpp"
#include "miner_path.hpp"
#include <map>
#include <set>
#include <memory>
#include <WarheadTypeClass.h>
#include <WeaponTypeClass.h>
#include <RulesClass.h>
#include <UnitTypeClass.h>
#include <cmath>

namespace nxsellctl { inline bool ai(HouseClass*); }
namespace nxminerctl {

constexpr int Width = 512;
constexpr int Cells = Width * Width;
enum class Phase { New, Mining, Returning, Unloaded, Waiting, Manual, Evading };
#include "miner_policy.hpp"

struct Miner {
    UnitClass* unit = nullptr;
    DWORD id = 0;
    HouseClass* owner = nullptr;
    Phase phase = Phase::New;
    std::vector<int> bound;
    int target = -1;
    bool hadCargo = false;
    bool sawUnload = false;
    bool tacticalPaused = false;
    bool dockSent = false;
    bool dockGranted = false;
    bool escapingDock = false;
    bool returnPrepared = false;
    int approachCell = -1;
    int approachFrame = -1;
    int stageRetryFrame = -1;
    int dockRoad = nxminer::Unreachable;
    int dockRoadSource = -1;
    uint64_t dockRoadTopology = 0;
    int dockAttempts = 0;
    int dockFrame = -1;
    DWORD doorOccupant = 0, doorBuilding = 0;
    int doorCheck = -1, doorSince = -1, doorRetry = -1;
    int nextDockAttempt = -1;
    bool waitingStopped = false;
    bool waitingCell = false;
    bool cellWaitStopped = false;
    int cellWaitRevision = -1;
    int assignmentFrame = -1;
    int miningIdleSince = -1;
    int gateSample = -1, gateSince = -1, gateX = 0, gateY = 0;
    DWORD gateFactory = 0;
    int idleX = 0, idleY = 0, idleGoal = -1;
    float idleCargo = 0;
    int orphanStart = -1, orphanFrame = -1, orphanCell = -1, orphanGoal = -1;
    float orphanLoad = 0;
    int blockedSince = -1, blockedSample = -1, blockedFrom = -1, blockedGoal = -1;
    float blockedCargo = 0;
    DWORD blockedVehicle = 0;
    int occupiedTripCell = -1;
    int bayFrom = -1, baySample = -1, baySince = -1;
    DWORD occupiedTripCar = 0;
    DWORD waitClaim = 0;
    bool justDropped = false;
    int lastSeen = -1;
    int waitRevision = -1;
    int lastMission = -1;
    DWORD refinery = 0;
    int hp = -1, nextEscapeMove = 0, escapeCell = -1, safeAfter = 0;
    std::vector<DWORD> attackers;
    int shortcutRoad = 0, transitFrame = -1, transitDoor = -1;
    int clearDoor = -1;
    float transitCargo = 0;
    const char* reason = "spawn";
};

static std::map<DWORD, Miner> miners;
static bool active = false;
static bool aiEnabled = true, playerEnabled = false, tracePaths = true, traceDock = false;
static int cellsPerMiner = 4, minimumCells = 3;
static int slaveGemExtra = 15000, slaveRedeploy = 3000;
static int gemExtraDistance = nxminer::GemExtraDistance;
static int configFrame = -1000, checkFrame = -1000, resourceRevision = 0;
static FILETIME configStamp{};
static uint64_t resourceHash = 0;
static uint64_t availabilityHash = 0, buildingHash = 0;
static unsigned long assignments = 0, deposits = 0;

inline int frame() { return static_cast<int>(Unsorted::CurrentFrame); }
inline bool live(UnitClass* u) {
    return u && u->Type && u->Owner && u->Type->Harvester && u->Type->Storage > 0
        && u->IsAlive && u->Health > 0;
}
inline bool knownLive(const Miner& m) {
    // A death can occur between GameLoopBegin and a later ore-scan callback.
    // Validate registry membership and generation before dereferencing a cache.
    return m.unit && nxminerhooks::StillExists(m.unit, m.id) && live(m.unit);
}
inline int cellIndex(int x, int y) {
    return (x >= 0 && x < Width && y >= 0 && y < Width) ? y * Width + x : -1;
}
inline int position(UnitClass* u) {
    return cellIndex(u->Location.X / 256, u->Location.Y / 256);
}
inline CellClass* cell(int index) {
    auto* map = MapClass::Instance.get();
    return map && map->Cells.Items && index >= 0 && index < map->Cells.Capacity
         ? map->Cells.Items[index] : nullptr;
}
// A remote human is still a human on every peer, independent of local vision.
inline bool humanMinerOwner(HouseClass* owner) {
    return nxnet::multiplayer ? owner && owner->IsHumanPlayer : owner==HouseClass::CurrentPlayer;
}
inline bool enabled(UnitClass* u) {
    return active && g_ai_disabled && live(u)
        && (humanMinerOwner(u->Owner) ? playerEnabled : aiEnabled)
        && (standardTypes.has(u->Type->ID) || chronoTypes.has(u->Type->ID));
}
// During pickup, flight and falling the magnetic locomotor owns the
// destination. Keep the assignment and any transit until control returns.
inline bool magneticTrip(UnitClass* u) {
    return nx_magnetic_motion(u) && !humanMinerOwner(u->Owner) && nx_tactical_managed(u->Owner);
}
inline bool onMap(UnitClass* u) { return !u->InLimbo && u->IsOnMap; }
inline bool dockingMission(int mission) { return mission == 7 || mission == 12 || mission == 16; }
inline bool linked(UnitClass* u) {
    for (int i = 0; u->RadioLinks.Items && i < u->RadioLinks.Capacity; ++i)
        if (u->RadioLinks.Items[i]) return true;
    return false;
}
inline bool departReady(UnitClass* u) {
    return onMap(u) && !u->Unloading && !linked(u)
        && !u->unknown_bool_418 && !u->unknown_bool_419 && u->TubeIndex < 0
        && !dockingMission(static_cast<int>(u->CurrentMission));
}
inline BuildingClass* containingFactory(UnitClass* u) {
    CellClass* here = cell(position(u));
    for (ObjectClass* object = here ? (u->OnBridge ? here->AltObject : here->FirstObject) : nullptr;
         object; object = object->NextObject) {
        if (object->InLimbo || !object->IsAlive) continue;
        using TypeFn = AbstractType (__thiscall*)(ObjectClass const*);
        const auto vtable = *reinterpret_cast<void***>(object);
        if (reinterpret_cast<TypeFn>(vtable[0x2C / sizeof(void*)])(object) != AbstractType::Building)
            continue;
        auto* building = static_cast<BuildingClass*>(object);
        if (building->Type && building->Type->WeaponsFactory) return building;
    }
    return nullptr;
}
inline bool insideFactory(UnitClass* u) {
    return containingFactory(u) != nullptr;
}
inline uint8_t resource(int index) {
    CellClass* c = cell(index);
    // ReduceTiberium(0x480A80) returns zero for OverlayData==0 even though
    // GetTiberiumValue reports a positive display value for that empty shell.
    if (!c || c->OverlayTypeIndex < 0 || c->OverlayData == 0) return 0;
    auto* overlays = OverlayTypeClass::Array.get();
    if (!overlays || c->OverlayTypeIndex >= overlays->Count) return 0;
    OverlayTypeClass* overlay = overlays->Items[c->OverlayTypeIndex];
    if (!overlay || !overlay->Tiberium) return 0;
    using FindType = int (__thiscall *)(CellClass*);
    const int type = reinterpret_cast<FindType>(0x485010)(c);
    auto* types = TiberiumClass::Array.get();
    if (!types || type < 0 || type >= types->Count || !types->Items[type]) return 0;
    // The mineral TYPE, not current money/OverlayData, identifies gems. The
    // vanilla [Cruentus] type is gems even when its last bucket remains.
    return _stricmp(types->Items[type]->ID, "Cruentus") == 0 ? 2 : 1;
}
// A displaced harvester can leave an empty ore cell marked for a vehicle.
// Do not modify engine occupation, terrain, the resource map or field size.
// Only a stalled owner that has actually tried the cell can rule it out.
struct HeldOre { HouseClass* owner; int index, observed; };
static std::vector<HeldOre> heldOre;
inline bool emptyVehicleReservation(int index) {
    auto* c = cell(index);
    return c && c->OccupationFlags == 0x20u && !c->FirstObject && !c->AltObject &&
        !c->Jumpjet && !c->ContainsBridge() && c->TubeIndex < 0 && resource(index);
}
inline bool avoidsHeldOre(HouseClass* h, const HeldOre& r) {
    return h && r.owner == h && !humanMinerOwner(h) && !h->IsHumanPlayer &&
        !h->IsInPlayerControl && nx_tactical_managed(h);
}
inline bool heldFor(HouseClass* h, int index) {
    for (const auto& r : heldOre) if (r.index == index && avoidsHeldOre(h,r)) return true;
    return false;
}
inline void refreshHeldOre() {
    if (heldOre.empty()) return;
    auto cut = std::remove_if(heldOre.begin(), heldOre.end(), [](const HeldOre& r) {
        return frame() < r.observed || !emptyVehicleReservation(r.index);
    });
    if (cut != heldOre.end()) {
        heldOre.erase(cut,heldOre.end());
        ++resourceRevision;
    }
}
inline DWORD dockOccupant(int,UnitClass*);
inline void clearOccupiedTrip(Miner& m) {
    m.occupiedTripCell = -1; m.occupiedTripCar = 0;
}
inline bool occupiedThisTrip(Miner& m) {
    if (m.occupiedTripCell < 0) return false;
    if (m.phase == Phase::Mining && m.occupiedTripCar && knownLive(m) &&
        !humanMinerOwner(m.owner) && !m.owner->IsHumanPlayer && !m.owner->IsInPlayerControl &&
        dockOccupant(m.occupiedTripCell,m.unit) == m.occupiedTripCar) return true;
    clearOccupiedTrip(m);
    return false;
}
inline bool hasResource(Miner& m) {
    for (int index : m.bound) if (resource(index) && !heldFor(m.owner,index)
        && (index != m.occupiedTripCell || !occupiedThisTrip(m))) return true;
    return false;
}
inline Miner& track(UnitClass* u) {
    Miner& m = miners[u->UniqueID];
    if (m.unit != u || m.owner != u->Owner) {
        m = Miner{};
        m.unit = u; m.id = u->UniqueID; m.owner = u->Owner;
        m.hp = u->Health;
    }
    m.lastSeen = frame();
    return m;
}

inline bool iniBool(const char* key, bool fallback) {
    char value[32]{};
    GetPrivateProfileStringA("HarvesterMicro", key, fallback ? "yes" : "no",
                            value, sizeof(value), ".\\NexGen.ini");
    return value[0] == 'y' || value[0] == 'Y' || value[0] == '1'
        || value[0] == 't' || value[0] == 'T';
}
inline void readConfig() {
    if (frame() >= configFrame && frame() - configFrame < 60) return;
    configFrame = frame();
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExA(".\\NexGen.ini", GetFileExInfoStandard, &attr)) return;
    if (CompareFileTime(&attr.ftLastWriteTime, &configStamp) == 0) return;
    configStamp = attr.ftLastWriteTime;
    aiEnabled = iniBool("AiMinerOptimize", true);
    playerEnabled = iniBool("PlayerMinerOptimize", false);
    standardTypes.read("StandardMinerTypes","HARV");
    chronoTypes.read("ChronoMinerTypes","CMIN");
    slaveTypes.read("SlaveMinerTypes","SMIN");
    standardEscape=iniBool("StandardMinerEscape",true);
    chronoEscape=iniBool("ChronoMinerEscape",true);
    chronoShortcut=iniBool("ChronoMinerShortcut",true);
    standardThreat=nxini::read("HarvesterMicro","StandardMinerThreatUnit","HTNK");
    chronoThreat=nxini::read("HarvesterMicro","ChronoMinerThreatUnit","MTNK");
    nxlog("NMIN escape standard=%d/%s chrono=%d/%s shortcut=%d",
          standardEscape,standardThreat.c_str(),chronoEscape,chronoThreat.c_str(),chronoShortcut);
    tracePaths = iniBool("MinerDecisionLog", true);
    traceDock = iniBool("DockTrace", false);
    cellsPerMiner = std::max(1, std::min(64, static_cast<int>(GetPrivateProfileIntA(
        "HarvesterMicro", "OreCellsPerMiner", 4, ".\\NexGen.ini"))));
    minimumCells = std::max(1, std::min(64, static_cast<int>(GetPrivateProfileIntA(
        "HarvesterMicro", "MinimumOreFieldCells", 3, ".\\NexGen.ini"))));
    gemExtraDistance = 1000 * std::max(0, std::min(64, static_cast<int>(GetPrivateProfileIntA(
        "HarvesterMicro", "GemExtraDistanceCells", nxminer::GemExtraDistance / 1000, ".\\NexGen.ini"))));
    slaveGemExtra = 1000 * std::clamp(int(GetPrivateProfileIntA(
        "HarvesterMicro", "SlaveMinerGemExtraDistanceCells", 15, ".\\NexGen.ini")), 0, 512);
    slaveRedeploy = 1000 * std::clamp(int(GetPrivateProfileIntA(
        "HarvesterMicro", "SlaveMinerRedeployDistanceCells", 3, ".\\NexGen.ini")), 1, 512);
    nxlog("NSLAVE config gem-extra=%d redeploy=%d",slaveGemExtra/1000,slaveRedeploy/1000);
    nxlog("NMIN config ai=%d player=%d cells-per-miner=%d minimum=%d gem-extra=%d log=%d",
          aiEnabled, playerEnabled, cellsPerMiner, minimumCells, gemExtraDistance / 1000, tracePaths);
    ++resourceRevision;
}

struct Snapshot {
    nxminer::EnginePaths paths;
    std::vector<uint8_t> kind;
    nxminer::Fields fields;
    explicit Snapshot(UnitClass* unit) : paths(unit), kind(Cells, 0) {
        nxprofile::MinerScope profile(2,frame());
        if (!paths.valid()) return;
        for (int i = 0; i < Cells; ++i) kind[i] = resource(i);
        fields = nxminer::cluster(Width, Width, kind,
            [&](int a, int b, int direction) { return paths.canStep(a, b, direction); });
    }
};

inline void event(UnitClass* u, int mission, int targetCell = -1,
                  BuildingClass* refinery = nullptr) {
    NxEventClass e{};
    e.Type = 4;
    e.HouseIndex = static_cast<int8_t>(u->Owner->ArrayIndex);
    game_TargetCtor(&e.Data.Mega.Whom, u);
    e.Data.Mega.Mission = static_cast<uint8_t>(mission);
    if (refinery && (humanMinerOwner(u->Owner) || canTeleport(u))) {
        game_TargetCtor(&e.Data.Mega.Destination, refinery);
    } else {
        if (refinery) game_TargetCtor(&e.Data.Mega.Target, refinery);
        if (targetCell >= 0) {
            e.Data.Mega.Destination.m_ID = targetCell % Width + 1000 * (targetCell / Width);
            e.Data.Mega.Destination.m_RTTI = 11;
        }
    }
    e.Data.Mega.Follow.m_ID = e.Data.Mega.Whom.m_ID;
    game_EventExecute(&e);
}

inline void logPath(const Miner& m, const nxminer::Routes& routes, int target) {
    if (!tracePaths || target < 0 || target >= static_cast<int>(routes.previous.size())) return;
    std::vector<int> reverse;
    for (int node = target; node >= 0 && reverse.size() < 4096; node = routes.previous[node])
        reverse.push_back(node);
    std::string path;
    char part[48];
    for (auto it = reverse.rbegin(); it != reverse.rend(); ++it) {
        const int node = *it, index = node % Cells;
        snprintf(part, sizeof(part), "%s%d,%d%s", path.empty() ? "" : ";",
                 index % Width, index / Width, node >= Cells ? "b" : "");
        path += part;
    }
    nxlog("NMIN path f=%d u=%lu cells=%zu route=%s", frame(), m.id,
          reverse.size(), path.c_str());
}

// Resolve an old reservation through a split using surviving member cells.
// A live target wins. Otherwise choose the nearest surviving component by
// actual route. This maintains an existing trip, not a new capacity decision.
inline int reconcile(Miner& m, const nxminer::Fields& fields) {
    if (!knownLive(m) || m.bound.empty() || fields.at.empty()) return -1;
    int result = -1;
    if (m.target >= 0 && resource(m.target)) result = fields.at[m.target];
    if (result < 0) {
        std::set<int> pieces;
        for (int old : m.bound) if (fields.at[old] >= 0) pieces.insert(fields.at[old]);
        if (pieces.empty()) { m.bound.clear(); m.target = -1; return -1; }
        result = *pieces.begin();
        if (pieces.size() > 1 && live(m.unit) && onMap(m.unit)) {
            nxminer::EnginePaths paths(m.unit);
            const auto routes = paths.distancesFromUnit();
            int best = nxminer::Unreachable;
            for (int old : m.bound) {
                const int distance = paths.distanceToCell(routes, old);
                if (fields.at[old] >= 0 && distance < best) {
                    best = distance; result = fields.at[old];
                }
            }
        }
    }
    if (result >= 0) m.bound = fields.list[result].cells;
    return result;
}

inline void startReturning(Miner& m, const char* reason) {
    if (m.phase == Phase::Returning) return;
    clearOccupiedTrip(m);
    m.phase = Phase::Returning; m.reason = reason; m.dockSent = false;
    m.waitingCell = false; m.cellWaitStopped = false;
    m.dockGranted = false; m.returnPrepared = false; m.approachCell = -1;
    m.dockRoadSource = -1; m.dockAttempts = 0; m.stageRetryFrame = frame();
    m.dockFrame = frame(); m.nextDockAttempt = frame(); m.refinery = 0;
    nxlog("NMIN return f=%d u=%lu reason=%s cargo=%.2f cap=%d", frame(), m.id,
          reason, nxminerhooks::Cargo(m.unit), m.unit->Type->Storage);
}

inline BuildingClass* returnRefinery(const Miner&);
inline int refineryDoor(BuildingClass*);

// A released miner sometimes loses its automatic harvest mission one
// cell before leaving the factory. Never interrupt the actual rollout.
// Only consecutive eligible samples of the same owner, unit, position
// and factory may reopen the normal ore search.
inline bool factorySearchDue(Miner& m, BuildingClass* factory, int previous) {
    auto* u = m.unit;
    if (!factory || !factory->UniqueID || factory->Owner != m.owner ||
        !factory->IsOnMap || factory->Health <= 0 || m.owner != u->Owner ||
        m.assignmentFrame >= 0 || m.hadCargo || !m.bound.empty() ||
        humanMinerOwner(m.owner) || m.owner->IsHumanPlayer || m.owner->IsInPlayerControl ||
        u->OnBridge || u->Transporter || u->Team || u->Target || u->Destination ||
        int(u->CurrentMission) != 5 || int(u->QueuedMission) >= 0 ||
        u->IsHarvesting || u->MindControlledBy || u->Berzerk || u->BerzerkDurationLeft ||
        m.transitFrame >= 0 || m.escapingDock || m.tacticalPaused ||
        !nx_can_restart_ore(u) || nxminerhooks::Cargo(u) > 0.001f) return false;
    auto* loco = static_cast<FootClass*>(u)->Locomotor.operator->();
    if (!loco || loco->Is_Moving() || loco->Is_Moving_Now()) return false;
    const int now = frame();
    if (previous < 0 || previous > now || m.gateFactory != factory->UniqueID ||
        m.gateX != u->Location.X || m.gateY != u->Location.Y) {
        m.gateSince = now;
        m.gateFactory = factory->UniqueID;
        m.gateX = u->Location.X;
        m.gateY = u->Location.Y;
    }
    m.gateSample = now;
    if (now - m.gateSince < 120) return false;
    m.gateSince = now;
    return true;
}

inline bool assign(Miner& m, bool sendOrder, int previousGate = -1) {
    if (!knownLive(m)) return false;
    UnitClass* u = m.unit;
    if (!departReady(u) || u->ParasiteEatingMe) return false;
    // Let the real factory finish pushing its newborn out. A temporary lack
    // of a path from inside the footprint must not issue Guard and stop it.
    auto* gate = m.phase == Phase::New ? containingFactory(u) : nullptr;
    if (gate && (!sendOrder || !factorySearchDue(m, gate, previousGate))) return false;
    nxprofile::MinerScope profile(0,frame());
    Snapshot snapshot(u);
    if (!snapshot.paths.valid()) return false;
    clearOccupiedTrip(m);
    m.bound.clear(); m.target = -1; m.dockSent = false;
    m.waitingCell = false; m.cellWaitStopped = false;
    m.dockGranted = false; m.returnPrepared = false; m.approachCell = -1;
    std::vector<int> reserved(snapshot.fields.list.size(), 0), claimed(Cells, 0);
    for (const auto& r : heldOre) if (avoidsHeldOre(m.owner,r)) claimed[r.index] = 1;
    for (auto& entry : miners) {
        Miner& other = entry.second;
        if (&other == &m || other.owner != m.owner || !knownLive(other) || other.phase == Phase::Manual)
            continue;
        const int field = reconcile(other, snapshot.fields);
        if (field >= 0) ++reserved[field];
        if (other.phase == Phase::Mining && other.target >= 0) ++claimed[other.target];
    }
    nxminer::Routes routes;
    auto choice=snapshot.paths.chooseFieldFromUnit(snapshot.fields,snapshot.kind,
        reserved,claimed,cellsPerMiner,minimumCells,gemExtraDistance,tracePaths?&routes:nullptr);
    // A dock can be completely surrounded by its own foundation and
    // the adjacent building. Keep the normal search unchanged. Only if it
    // found no field, retry the full decision from the serviced dock.
    if(choice.field<0 && !humanMinerOwner(m.owner) && !m.owner->IsHumanPlayer &&
       m.refinery && !u->OnBridge && nxminerhooks::Cargo(u)<=0.001f &&
       (m.phase==Phase::Unloaded || (m.phase==Phase::Waiting && !std::strcmp(m.reason,"unloaded")))){
        auto* b=returnRefinery(m);
        if(b && b->IsOnMap && refineryDoor(b)==position(u) &&
           snapshot.paths.departing(b,game_GetFoundation(b->Type,false))){
            choice=snapshot.paths.chooseFieldFromUnit(snapshot.fields,snapshot.kind,
                reserved,claimed,cellsPerMiner,minimumCells,gemExtraDistance,tracePaths?&routes:nullptr);
            if(tracePaths)nxlog("NMIN departure f=%d u=%lu ref=%u field=%d cell=%d",frame(),m.id,
                                 unsigned(b->UniqueID),choice.field,choice.cell);
        }
    }
    // A failed search inside the footprint must not arm the waiting
    // phase or issue Guard. Retry only after another stationary window.
    if (gate) {
        if (tracePaths) nxlog("NMIN factory-release f=%d u=%lu factory=%lu from=(%d,%d) cell=%d",
            frame(), m.id, DWORD(gate->UniqueID), position(u)%Width, position(u)/Width, choice.cell);
        if (choice.field < 0 || choice.cell < 0) return false;
    }
    static bool dumpedRoutes = false;
    const char* verify=std::getenv("RA2AI_VERIFY_RESOURCE_ROUTES");
    const bool verifyChoice=verify && verify[0]=='1';
    // Keep the existing diagnostic full-map dump once, and compare the exact
    // old decision when explicitly requested. Normal path logs only need the
    // selected target's already-final predecessor chain.
    nxminer::Routes fullRoutes;
    std::vector<int> ground;
    if(verifyChoice || (tracePaths && !dumpedRoutes)) {
        fullRoutes=snapshot.paths.distancesFromUnit();
        ground=snapshot.paths.groundDistances(fullRoutes);
    }
    if(verifyChoice) {
        const auto expected=nxminer::choose(snapshot.fields,snapshot.kind,ground,
            reserved,claimed,cellsPerMiner,minimumCells,gemExtraDistance);
        const bool same=choice.field==expected.field && choice.cell==expected.cell
                     && choice.distance==expected.distance;
        nxlog("NASSIGN parity f=%d u=%lu same=%d field=%d/%d cell=%d/%d road=%d/%d",
              frame(),m.id,same,choice.field,expected.field,choice.cell,expected.cell,
              choice.distance,expected.distance);
        if(!same) {choice=expected;routes=std::move(fullRoutes);}
    }
    if (tracePaths && !dumpedRoutes) {
        if (FILE* file = std::fopen("NexGen_miner_routes.bin", "wb")) {
            const int32_t header[4] = {frame(), snapshot.paths.sourceNode(), Width, Cells};
            std::fwrite("NXMR0001", 1, 8, file);
            std::fwrite(header, sizeof(int32_t), 4, file);
            std::fwrite(ground.data(), sizeof(int32_t), ground.size(), file);
            std::vector<int8_t> levels(Cells, -128);
            for (int i = 0; i < Cells; ++i) if (CellClass* c = cell(i)) levels[i] = c->Level;
            std::fwrite(levels.data(), 1, levels.size(), file);
            std::vector<uint8_t> edges(Cells, 0);
            for (int i = 0; i < Cells; ++i) {
                if (ground[i] == nxminer::Unreachable) continue;
                for (int direction = 0; direction < 8; ++direction) {
                    const int next = cellIndex(i % Width + nxminer::StepX[direction],
                                               i / Width + nxminer::StepY[direction]);
                    if (next >= 0 && snapshot.paths.canStep(i, next, direction))
                        edges[i] |= static_cast<uint8_t>(1U << direction);
                }
            }
            std::fwrite(edges.data(), 1, edges.size(), file);
            std::fclose(file);
            dumpedRoutes = true;
        }
    }
    m.assignmentFrame = frame();
    if (choice.field < 0) {
        m.phase = Phase::Waiting; m.waitRevision = resourceRevision;
        m.waitingStopped = false;
        nxminerhooks::ClearRememberedOre(u);
        nxlog("NMIN wait f=%d u=%lu reason=%s fields=%zu", frame(), m.id,
              m.reason, snapshot.fields.list.size());
        return false;
    }
    const auto& field = snapshot.fields.list[choice.field];
    m.bound = field.cells; m.target = choice.cell; m.phase = Phase::Mining;
    m.shortcutRoad=choice.distance;
    m.waitingStopped = false; m.hadCargo = nxminerhooks::Cargo(u) > 0.001f;
    ++assignments;
    nxlog("NMIN assign f=%d u=%lu h=%d reason=%s from=(%d,%d) target=(%d,%d)"
          " road=%.3f ordinary=%d gems=%d reserved=%d capacity=%d anchor=%d kind=%d",
          frame(), m.id, u->Owner->ArrayIndex, m.reason, position(u) % Width,
          position(u) / Width, choice.cell % Width, choice.cell / Width,
          choice.distance / 1000.0, field.ordinary, field.gems, reserved[field.id],
          field.gems ? -1 : nxminer::capacity(field.ordinary, cellsPerMiner, minimumCells),
          field.cells.front(), static_cast<int>(snapshot.kind[choice.cell]));
    logPath(m, routes, choice.cell);
    nxminerhooks::ClearRememberedOre(u);
    if (sendOrder) event(u, 10, m.target);
    return true;
}

inline int nextCell(Miner& m, int avoid = -1) {
    if (!knownLive(m) || m.bound.empty()) return -1;
    std::set<int> claimed;
    if (avoid >= 0) claimed.insert(avoid);
    if (occupiedThisTrip(m)) claimed.insert(m.occupiedTripCell);
    for (const auto& r : heldOre) if (avoidsHeldOre(m.owner,r)) claimed.insert(r.index);
    for (const auto& entry : miners) {
        const Miner& other = entry.second;
        if (other.id != m.id && other.owner == m.owner && other.phase == Phase::Mining
            && knownLive(other) && other.target >= 0) claimed.insert(other.target);
    }
    // A valid trip target is already chosen. Native repeated scans must not
    // rebuild the whole ore map and path graph while the miner approaches it.
    if (m.target >= 0 && resource(m.target) && !claimed.count(m.target)
        && std::binary_search(m.bound.begin(), m.bound.end(), m.target)) return m.target;
    nxprofile::MinerScope profile(1,frame());
    Snapshot snapshot(m.unit);
    if (!snapshot.paths.valid() || reconcile(m, snapshot.fields) < 0) return -1;
    std::vector<int> claimedCells(Cells, 0);
    for (int index : claimed) if (index < Cells) claimedCells[index] = 1;
    auto choice = snapshot.paths.chooseInFieldFromUnit(m.bound,snapshot.kind,
                                                       claimedCells,gemExtraDistance);
    const char* verify=std::getenv("RA2AI_VERIFY_RESOURCE_ROUTES");
    if(verify && verify[0]=='1') {
        const auto routes=snapshot.paths.distancesFromUnit();
        const auto ground=snapshot.paths.groundDistances(routes);
        const auto reference=nxminer::choose_in_field(m.bound,snapshot.kind,ground,
                                                     claimedCells,gemExtraDistance);
        const bool same=choice.field==reference.field && choice.cell==reference.cell &&
                        choice.distance==reference.distance;
        nxlog("NMIN parity f=%d u=%lu new=%d/%d old=%d/%d same=%d",
              frame(),m.id,choice.cell,choice.distance,reference.cell,reference.distance,same);
        if(!same)choice=reference;
    }
    const int bestCell = choice.cell;
    if (bestCell >= 0 && bestCell != m.target) {
        m.shortcutRoad=choice.distance;
        nxlog("NMIN within f=%d u=%lu target=(%d,%d) road=%.3f kind=%d", frame(), m.id,
              bestCell % Width, bestCell / Width, choice.distance / 1000.0,
              static_cast<int>(snapshot.kind[bestCell]));
    }
    m.target = bestCell;
    return bestCell;
}

inline bool respectManualOrder(Miner& m) {
    if (!knownLive(m) || !humanMinerOwner(m.owner)) return false;
    const int mission = static_cast<int>(m.unit->CurrentMission);
    if (m.phase == Phase::New || mission == 10 || dockingMission(mission)) return false;
    if (m.phase == Phase::Evading && ((mission == 2 && m.escapeCell>=0 &&
        m.unit->Destination == cell(m.escapeCell)) || mission == 5)) return false;
    if (m.phase == Phase::Returning && m.returnPrepared) {
        if (m.dockGranted && linked(m.unit)) return false;
        if (mission == 5 && m.approachCell < 0 && !m.unit->Destination
            && static_cast<int>(m.unit->QueuedMission) < 0) return false;
        if (mission == 2 && ((m.dockGranted && linked(m.unit))
            || (m.approachCell >= 0 && m.unit->Destination == cell(m.approachCell)))) return false;
        if (mission == 5 && m.approachCell >= 0) {
            const int here = position(m.unit);
            if (std::abs(here % Width - m.approachCell % Width) <= 1
                && std::abs(here / Width - m.approachCell / Width) <= 1) return false;
        }
    }
    // Waiting emits Guard itself. Do not mistake that exact idle state for a
    // new player order; Move/Stop/Attack still take the unit out of this state.
    if (mission == 5 && ((m.phase == Phase::Waiting && m.waitingStopped)
        || (m.phase == Phase::Mining && m.waitingCell && m.cellWaitStopped))) return false;
    if (m.phase != Phase::Manual) {
        clearOccupiedTrip(m);
        m.phase = Phase::Manual; m.bound.clear(); m.target = -1;
        nxlog("NMIN manual f=%d u=%lu mission=%d", frame(), m.id, mission);
    }
    return true;
}

inline bool scan(UnitClass* u, CellStruct* out, int, DWORD) {
    if (!enabled(u)) return false;
    Miner& m = track(u);
    if(magneticTrip(u) || m.transitFrame>=0 || m.phase==Phase::Evading || m.escapingDock) { *out=nxminerhooks::NoOreCell();return true; }
    // The engine can request a new ore cell between controller ticks.
    // A parasitized AI miner belongs to the repair order throughout this
    // interval. Do not change its phase, field assignment or radio partner.
    if (u->ParasiteEatingMe && nxsellctl::ai(u->Owner)) {
        *out = nxminerhooks::NoOreCell();
        if (tracePaths)
            nxlog("NMIN repair-scan-blocked f=%d u=%lu h=%d mission=%d phase=%d",
                  frame(), m.id, u->Owner->ArrayIndex, static_cast<int>(u->CurrentMission),
                  static_cast<int>(m.phase));
        return true;
    }
    if (nx_deso_miner_order(u)) { m.tacticalPaused = true; return false; }
    *out = nxminerhooks::NoOreCell();
    const float cargo = nxminerhooks::Cargo(u);
    if (cargo > 0.001f) m.hadCargo = true;
    if (respectManualOrder(m)) return false;
    if (m.phase == Phase::Manual) {
        // Explicitly returning to auto-harvest is a user action, not periodic
        // correction of a move/stop/repair order.
        if (static_cast<int>(u->CurrentMission) != 10) return false;
        m.phase = Phase::New; m.reason = "resume-auto";
    }
    if (m.phase == Phase::New || m.phase == Phase::Unloaded) assign(m, false);
    if (m.phase == Phase::Waiting || m.phase == Phase::Unloaded || m.phase == Phase::New)
        return true;
    if (cargo >= u->Type->Storage - 0.01f) startReturning(m, "full");
    // Return movement belongs to the refinery queue. Do not let native Guard
    // restore an old ore destination while a loaded miner waits outside.
    if (m.phase == Phase::Returning) {
        return true;
    }
    if (m.waitingCell) return true;
    if (!hasResource(m)) {
        if (cargo > 0.001f) startReturning(m, "field-empty");
        else {
            m.phase = Phase::New; m.reason = "empty-target";
            assign(m, false);
        }
        if (m.phase != Phase::Mining) return true;
    }
    const int target = nextCell(m);
    if (target >= 0) *out = CellStruct{static_cast<short>(target % Width), static_cast<short>(target / Width)};
    else if (hasResource(m)) {
        // No free cell in this trip's field. The native NoOre branch returns
        // before its next refinery-handshake state; tick pauses it there.
        // Do not steal another miner's cell or allocate a different field.
        m.waitingCell = true; m.cellWaitStopped = false;
        m.cellWaitRevision = resourceRevision;
    } else if (cargo > 0.001f) startReturning(m, "field-empty");
    return true;
}

inline void unloaded(UnitClass* u) {
    if (!enabled(u)) return;
    Miner& m = track(u);
    m.phase = Phase::Unloaded; m.reason = "unloaded";
    m.hadCargo = false; m.sawUnload = false; m.dockSent = false;
    m.waitingCell = false; m.cellWaitStopped = false;
    m.dockGranted = false; m.returnPrepared = false; m.approachCell = -1;
    nxminerhooks::ClearRememberedOre(u);
    ++deposits;
    nxlog("NMIN unloaded f=%d u=%lu mission=%d linked=%d", frame(), m.id,
          static_cast<int>(u->CurrentMission), linked(u));
}

inline void checkResources() {
    if (frame() >= checkFrame && frame() - checkFrame < 30) return;
    checkFrame = frame();
    auto* view = g_shm ? reinterpret_cast<NxOreTable*>(
        reinterpret_cast<uint8_t*>(g_shm)+NX_MAPPED_BYTES-sizeof(NxOreTable)) : nullptr;
    uint32_t count=0;
    if(view)InterlockedIncrement(&view->sequence);
    nxprofile::MinerScope profile(5,frame());
    uint64_t hash = 1469598103934665603ULL;
    for (int i = 0; i < Cells; ++i) {
        const uint8_t kind = resource(i);
        if (kind) {
            if(view)view->cells[count++]=uint32_t(i) | (kind==2 ? (1u<<18) : 0u);
            hash ^= static_cast<uint64_t>(i) * 3 + kind; hash *= 1099511628211ULL;
        }
    }
    if(view) {
        view->frame=checkFrame;view->count=count;view->minimum=minimumCells;
        InterlockedIncrement(&view->sequence);
        g_shm->capabilities|=1u<<10;
    }
    if (hash != resourceHash) { resourceHash = hash; ++resourceRevision; }
}

inline void hashPart(uint64_t& hash, uint64_t value) {
    hash ^= value;
    hash *= 1099511628211ULL;
}

inline void checkAvailability() {
    uint64_t reservations = 1469598103934665603ULL;
    for (const auto& entry : miners) {
        const Miner& m = entry.second;
        if (m.phase == Phase::Manual || m.bound.empty() || !knownLive(m)) continue;
        hashPart(reservations, m.id);
        hashPart(reservations, reinterpret_cast<std::uintptr_t>(m.owner));
        hashPart(reservations, m.bound.size());
        hashPart(reservations, m.bound.front());
        hashPart(reservations, m.bound.back());
        // A returning/unloaded miner retains its field reservation, but has
        // released its individual mining cell for other trips in the field.
        hashPart(reservations, m.phase == Phase::Mining && m.target >= 0
                              && resource(m.target) ? m.target + 1 : 0);
    }
    if (reservations != availabilityHash) {
        availabilityHash = reservations;
        ++resourceRevision;
    }
    // Buildings are static route obstacles. Their arrival/removal/ownership or
    // footprint changes can unblock a pending route without changing any ore.
    // Ignore health amounts and moving units so ordinary motion never retries.
    uint64_t topology = 1469598103934665603ULL;
    auto* buildings = BuildingClass::Array.get();
    for (int i = 0; buildings && i < buildings->Count; ++i) {
        const BuildingClass* b = buildings->Items[i];
        if (!b || !b->Type || !b->IsAlive || b->Health <= 0 || b->InLimbo) continue;
        hashPart(topology, b->UniqueID);
        hashPart(topology, reinterpret_cast<std::uintptr_t>(b->Type));
        hashPart(topology, reinterpret_cast<std::uintptr_t>(b->Owner));
        hashPart(topology, b->Location.X);
        hashPart(topology, b->Location.Y);
        hashPart(topology, b->OnBridge);
    }
    if (topology != buildingHash) { buildingHash = topology; ++resourceRevision; }
}

#include "miner_docking.hpp"
#include "miner_micro.hpp"

// Called only for an accepted, protected movement. Capture the actual radio
// pair BEFORE MegaMission breaks the link and replaces Mission_Unload.
inline bool beginDockEscape(UnitClass* u) {
    if (!enabled(u) || humanMinerOwner(u->Owner) || !nx_tactical_managed(u->Owner)) return false;
    const auto it = miners.find(u->UniqueID);
    if (it == miners.end()) return false;
    auto& m = it->second;
    if (m.unit != u || m.owner != u->Owner || m.id != u->UniqueID) return false;
    if (m.escapingDock) return true; // the planner may extend the escape
    if (m.phase != Phase::Returning || !m.dockGranted || !m.hadCargo || m.transitFrame >= 0
        || !u->Unloading || static_cast<int>(u->CurrentMission) != 16 || !onMap(u)
        || u->ParasiteEatingMe || magneticTrip(u) || nx_gas_owned(u)) return false;
    auto* b = returnRefinery(m);
    if (!b || !linkedTo(u,b) || !refineryLinkedTo(b,u)) return false;
    return m.escapingDock = true;
}

// Defined alongside the protected move state. A subsequent attack or hold
// must never be cleared in order to send a miner back to work.
inline bool finishDockMove(UnitClass*);

inline bool escapingDock(Miner& m, float cargo) {
    auto* u = m.unit;
    if (humanMinerOwner(u->Owner) || !nx_tactical_managed(u->Owner)) {
        m.escapingDock = false;
        return false;
    }
    if (u->ParasiteEatingMe || u->TubeIndex >= 0 || u->unknown_bool_418 || u->unknown_bool_419
        || linked(u) || dockingMission(int(u->CurrentMission)) || dockingMission(int(u->QueuedMission))) return true;
    if (m.dockGranted) {
        auto* b = returnRefinery(m);
        if (b && refineryLinkedTo(b,u)) return true;
        // Only the abandoned animation remains. Neither participant owns the
        // other, and the original, granted Unload has been replaced. Release
        // the queue immediately without interrupting the escape or touching
        // storage, money or the native deposit counter.
        nxlog("NDOCK detach f=%d u=%lu ref=%lu cargo=%.2f flag=%d mission=%d",
              frame(), m.id, m.refinery, cargo, int(u->Unloading), int(u->CurrentMission));
        u->Unloading = false;
        m.phase = Phase::New;
        m.dockGranted = false; m.dockSent = false; m.returnPrepared = false;
        m.approachCell = -1; m.sawUnload = false; m.refinery = 0;
    }
    if (!departReady(u) || !finishDockMove(u)) return true;
    m.escapingDock = false;
    m.hadCargo = cargo > 0.001f;
    nxlog("NDOCK resume f=%d u=%lu cargo=%.2f mission=%d",frame(),m.id,cargo,int(u->CurrentMission));
    if (m.hadCargo) startReturning(m,"interrupted-unload");
    else { m.phase = Phase::Unloaded; m.reason = "dock-escape"; }
    return false;
}

inline bool initialize() {
    const auto result = nxminerhooks::Install(scan, unloaded, findDock);
    active = result.ok;
    nxlog("NMIN hooks enabled=%d detail=%s error=%lu", active, result.detail, result.win32Error);
    if (active) readConfig();
    return active;
}

// A stopped locomotor can leave a stale ore destination on a live Harvest
// mission. A queued route (even with zero speed), a free harvesting tile
// without a destination, and the normal unloading loop are different states.
inline void restartOrphanedHarvest(Miner& m, float cargo, int previousOrphan,
                                  std::vector<Miner*>& crossed) {
    UnitClass* u = m.unit;
    const bool empty = !u->IsHarvesting && !u->Destination && u->MissionStatus == 0 && cargo == 0;
    // Stop can retain the managed destination both on the ore and
    // partway through a trip. Do not interrupt a live path or collection.
    const bool stopped = int(u->CurrentMission) == 13;
    if (stopped && (u->IsHarvesting || !u->Destination || u->MissionStatus != 0 ||
                    int(u->PathDirections[0]) != -1 || cargo != 0 ||
                    !chronoTypes.has(u->Type->ID))) return;
    if (!stopped && !empty && (!u->IsHarvesting || !u->Destination || u->MissionStatus != 1 ||
                   cargo <= 0.001f)) return;
    if (m.target < 0 || m.tacticalPaused || m.waitingCell ||
        u->Target || static_cast<int>(u->QueuedMission) >= 0 ||
        u->Location.X % 256 != 128 || u->Location.Y % 256 != 128 ||
        (!empty && u->Destination != cell(m.target))) return;
    const int pos = position(u);
    if (stopped && !std::binary_search(m.bound.begin(), m.bound.end(), m.target)) return;
    if (empty && (pos == m.target || !chronoTypes.has(u->Type->ID))) return;
    if (pos < 0 || (!stopped && (std::abs(pos % Width - m.target % Width) > 1 ||
        std::abs(pos / Width - m.target / Width) > 1))) return;
    auto* loco = static_cast<FootClass*>(u)->Locomotor.operator->();
    if (!loco || loco->Is_Moving() || loco->Is_Moving_Now() ||
        !resource(m.target) || m.owner != u->Owner || humanMinerOwner(m.owner) ||
        u->MindControlledBy || u->ParasiteEatingMe || u->Berzerk || u->BerzerkDurationLeft ||
        m.transitFrame >= 0 || m.escapingDock || !departReady(u) || !nx_can_restart_ore(u)) return;
    const int now = frame();
    if (previousOrphan < 0 || previousOrphan > now || m.orphanGoal != m.target ||
        m.orphanCell != pos || m.orphanLoad != cargo || (stopped && m.lastMission != 13)) {
        m.orphanStart = now;
        m.orphanCell = pos;
        m.orphanGoal = m.target;
        m.orphanLoad = cargo;
    }
    m.orphanFrame = now;
    // Same grace as the idle-trip branch. Never select another field or
    // displace a neighbour. At the centre, let Harvest scan the held cell.
    if (now - m.orphanStart < 90) return;
    if (stopped) {
        // Keep our reservation. An interrupted trip retains its original
        // target, while an arrival just rescans the current cell.
        for (const auto& entry : miners) {
            const Miner& other = entry.second;
            if (&other != &m && other.owner == m.owner && other.phase == Phase::Mining &&
                other.target == m.target) return;
        }
        if (pos != m.target) {
            m.orphanFrame = -1;
            nxminerhooks::SetManagedHarvestMission(u, 10, cell(m.target));
            nxlog("NMIN resume-route f=%d u=%lu h=%d pos=%d goal=%d from=%d",
                  now, m.id, m.owner->ArrayIndex, pos, m.target, m.orphanStart);
            return;
        }
        nxlog("NMIN resume-arrival f=%d u=%lu h=%d cell=%d from=%d",
              now, m.id, m.owner->ArrayIndex, pos, m.orphanStart);
    }
    if (empty) {
        // Two equal reservations can block each other even with no native
        // destination. Collect both checks before changing either reservation.
        if (resource(pos) == resource(m.target) &&
            std::binary_search(m.bound.begin(), m.bound.end(), pos) &&
            std::binary_search(m.bound.begin(), m.bound.end(), m.target)) crossed.push_back(&m);
        return;
    }
    m.orphanFrame = -1;
    nxminerhooks::SetManagedHarvestMission(u, 10, pos == m.target ? nullptr : cell(m.target));
    nxlog("NMIN resume-ore f=%d u=%lu h=%d pos=%d goal=%d cargo=%.2f from=%d",
          now, m.id, m.owner->ArrayIndex, pos, m.target, cargo, m.orphanStart);
}

// Only two empty AI miners parked on one another's assigned cells in
// the same field may exchange those two claims. A third claim vetoes it.
inline void exchangeCrossedClaims(const std::vector<Miner*>& crossed) {
    for (size_t i = 0; i < crossed.size(); ++i) {
        Miner& first = *crossed[i];
        if (first.orphanFrame != frame()) continue;
        for (size_t j = i + 1; j < crossed.size(); ++j) {
            Miner& second = *crossed[j];
            if (second.orphanFrame != frame() || first.owner != second.owner ||
                first.orphanCell != second.target || second.orphanCell != first.target ||
                !knownLive(first) || !knownLive(second) || first.unit->Type != second.unit->Type) continue;
            bool collision = false;
            for (const auto& entry : miners) {
                const Miner& other = entry.second;
                if (&other != &first && &other != &second && other.owner == first.owner &&
                    other.phase == Phase::Mining && (other.target == first.target || other.target == second.target)) {
                    collision = true;
                    break;
                }
            }
            if (collision) continue;
            std::swap(first.target, second.target);
            first.orphanFrame = second.orphanFrame = -1;
            nxminerhooks::SetManagedHarvestMission(first.unit, 10);
            nxminerhooks::SetManagedHarvestMission(second.unit, 10);
            nxlog("NMIN exchange-ore f=%d h=%d a=%lu ac=%d b=%lu bc=%d since=%d/%d",
                  frame(), first.owner->ArrayIndex, first.id, first.target, second.id, second.target,
                  first.orphanStart, second.orphanStart);
            break;
        }
    }
}

// Damage can start a native Enter while a chrono miner is evading on
// foot. Respect a confirmed return exactly as we do a clicked dock.
// The engine alone moves, detaches and unloads the vehicle.
inline bool acceptEscapeReturn(Miner& m, float cargo) {
    auto* u = m.unit;
    if (m.phase != Phase::Evading || m.transitFrame >= 0 || m.dockGranted ||
        m.escapingDock || m.tacticalPaused || cargo <= 0.001f ||
        (int(u->CurrentMission) != 7 && int(u->QueuedMission) != 7) ||
        (int(u->QueuedMission) >= 0 && int(u->QueuedMission) != 7) ||
        !linked(u) || m.owner != u->Owner || humanMinerOwner(m.owner) ||
        !chronoTypes.has(u->Type->ID) || u->MindControlledBy || u->Berzerk ||
        u->BerzerkDurationLeft || u->TubeIndex >= 0 || !nx_can_restart_ore(u) ||
        nx_deso_miner_order(u)) return false;
    auto* all = BuildingClass::Array.get();
    for (int i = 0; all && i < all->Count; ++i) {
        auto* b = all->Items[i];
        if (!b || !linkedTo(u,b) || !refineryLinkedTo(b,u) || !queueRefineryAllowed(u,b)) continue;
        startReturning(m,"escape-enter");
        m.refinery = b->UniqueID;
        m.dockGranted = m.dockSent = m.returnPrepared = true;
        m.escapeCell = m.clearDoor = -1;
        m.attackers.clear();
        nxlog("NDOCK escape-enter f=%d u=%lu ref=%lu cargo=%.2f mission=%d queued=%d",
              frame(),m.id,m.refinery,cargo,int(u->CurrentMission),int(u->QueuedMission));
        return true;
    }
    return false;
}

// A waiting miner has no claim. If it is parked on the one cell an
// adjacent loaded miner is already assigned, leave the claim, field and
// cargo untouched and give the waiting miner one unoccupied step.
inline bool quietOreMiner(const Miner& m, Phase expected = Phase::Mining) {
    auto* u = m.unit;
    if (m.phase != expected || !knownLive(m) || m.owner != u->Owner ||
        m.id != u->UniqueID || !chronoTypes.has(u->Type->ID) ||
        humanMinerOwner(m.owner) || m.tacticalPaused || m.escapingDock ||
        m.transitFrame >= 0 || !departReady(u) || magneticTrip(u) ||
        nx_gas_owned(u) || u->Target || int(u->QueuedMission) >= 0 ||
        u->MindControlledBy || u->ParasiteEatingMe || u->Berzerk ||
        u->BerzerkDurationLeft || u->Location.X % 256 != 128 || u->Location.Y % 256 != 128 ||
        int(u->PathDirections[0]) != -1 || !nx_can_restart_ore(u) || nx_deso_miner_order(u)) return false;
    auto* loco = static_cast<FootClass*>(u)->Locomotor.operator->();
    return loco && !loco->Is_Moving() && !loco->Is_Moving_Now();
}

inline void yieldHeldOre(Miner& m, int previous, std::set<int>& exits) {
    auto* u = m.unit;
    if (!m.cellWaitStopped || m.target >= 0 || int(u->CurrentMission) != 5 ||
        u->Destination || u->IsHarvesting || nxminerhooks::Cargo(u) != 0 ||
        !quietOreMiner(m)) return;
    const int pos = position(u);
    if (pos < 0 || !resource(pos) || !std::binary_search(m.bound.begin(),m.bound.end(),pos)) return;
    const Miner* claim = nullptr;
    bool shared = false;
    for (const auto& entry : miners) {
        const Miner& other = entry.second;
        if (other.phase != Phase::Mining || other.target != pos) continue;
        if (other.owner != m.owner) { shared = true; continue; }
        if (claim || other.waitingCell || !knownLive(other)) return;
        claim = &other;
    }
    if (!claim || !std::binary_search(claim->bound.begin(),claim->bound.end(),pos)) return;
    auto* v = claim->unit;
    if (!departReady(v) || v->Owner != m.owner || v->UniqueID != claim->id ||
        int(v->CurrentMission) != 10) return;
    const int nearCell = position(v);
    if (nearCell < 0 || nearCell == pos || std::abs(pos % Width - nearCell % Width) > 1 ||
        std::abs(pos / Width - nearCell / Width) > 1) return;
    const float load = nxminerhooks::Cargo(v);
    const bool empty = load == 0;
    if (empty) {
        // The unassigned car can be sitting on the only ore left in its
        // field. An empty claimant circles the occupied tile without ever
        // coming to rest. Follow only this owner's one live assignment.
        if (!v->Type || !chronoTypes.has(v->Type->ID) || !v->Locomotor.operator->() ||
            claim->tacticalPaused || claim->escapingDock || claim->transitFrame >= 0 ||
            magneticTrip(v) || nx_gas_owned(v) || v->Target || int(v->QueuedMission) >= 0 ||
            v->MindControlledBy || v->ParasiteEatingMe || v->Berzerk || v->BerzerkDurationLeft ||
            !nx_can_restart_ore(v) || nx_deso_miner_order(v)) return;
    } else if (!quietOreMiner(*claim) || (v->Destination && v->Destination != cell(pos)) ||
               load <= 0.001f || load >= v->Type->Storage - 0.01f) return;
    const bool together = shared && !empty;
    if (together) {
        // Several allied houses can hold the same last gem. Only step
        // our unassigned car away. Keep every house's claim and cargo.
        const int h = m.owner->ArrayIndex;
        if (h < 0 || h >= 24 || !v->IsHarvesting || v->Destination) return;
        for (const auto& item : miners) {
            const Miner& peer = item.second;
            if (peer.owner == m.owner || peer.phase != Phase::Mining || peer.target != pos) continue;
            if (peer.waitingCell || !quietOreMiner(peer) ||
                !std::binary_search(peer.bound.begin(),peer.bound.end(),pos)) return;
            auto* car = peer.unit;
            const int other = peer.owner->ArrayIndex, at = position(car);
            if (other < 0 || other >= 24 || other == h ||
                !(m.owner->Allies.data & (1u << other)) || !(peer.owner->Allies.data & (1u << h)) ||
                int(car->CurrentMission) != 10 || car->Destination ||
                nxminerhooks::Cargo(car) >= car->Type->Storage - 0.01f ||
                at < 0 || at == pos || std::abs(at % Width - pos % Width) > 1 ||
                std::abs(at / Width - pos / Width) > 1) return;
        }
    }
    const int now = frame();
    // Changing between solo and shared claims starts a fresh grace period.
    const int watch = empty ? -2 : (together ? -3 - nearCell : nearCell);
    if (previous < 0 || previous > now || m.waitClaim != claim->id ||
        m.orphanCell != pos || m.orphanGoal != watch || m.orphanLoad != load) {
        m.waitClaim = claim->id;
        m.orphanCell = pos; m.orphanGoal = watch;
        m.orphanLoad = load; m.orphanStart = now;
    }
    m.orphanFrame = now;
    if (now - m.orphanStart < ((empty || together) ? 240 : 90)) return;
    m.orphanFrame = -1;
    auto* all = BuildingClass::Array.get();
    for (int i = 0; all && i < all->Count; ++i) {
        auto* b = all->Items[i];
        if (b && b->Type && b->Type->Refinery && b->IsAlive && !b->InLimbo) exits.insert(refineryDoor(b));
    }
    for (const auto& entry : miners) {
        const Miner& other = entry.second;
        if (other.approachCell >= 0) exits.insert(other.approachCell);
        if (other.phase == Phase::Mining && other.target >= 0) exits.insert(other.target);
    }
    // Keep the claimant's current approach free as well. This car
    // receives no new assignment and retains the same waiting state.
    auto reserved = exits;
    if (empty || together) {
        for (int d = 0; d < 8; ++d) {
            int k = pos + nxminer::StepX[d] + nxminer::StepY[d] * Width;
            if (k < 0 || k >= Cells) continue;
            auto* tile = cell(k);
            if (!tile || tile == v->Destination || tile->OccupationFlags) reserved.insert(k);
        }
    }
    const int side = nxminer::EnginePaths(u).waitingExit(pos,nearCell,reserved);
    if (side < 0 || resource(side) || !cell(side)) return;
    exits.insert(side);
    nxminerhooks::SetManagedHarvestMission(u,2,cell(side));
    nxlog("NMIN yield-ore f=%d h=%d u=%lu pos=%d side=%d claim=%lu near=%d cargo=%.2f since=%d",
          now,m.owner->ArrayIndex,m.id,pos,side,claim->id,nearCell,load,m.orphanStart);
}

// A normal scheduled step can also own a vacant cell. Require the
// identical final step, a stopped drive, and no collection or intervening
// order for 240 game frames. A moving motor alone is not progress here.
inline void recoverHeldApproach(Miner& m, float cargo, int previous) {
    auto* u = m.unit;
    const bool empty = cargo == 0 && !u->IsHarvesting && u->MissionStatus == 0;
    const bool partial = cargo > 0.001f && u->IsHarvesting && u->MissionStatus == 1;
    if ((!empty && !partial) || m.target < 0 || m.target >= Cells || !u->Destination ||
        int(u->CurrentMission) != 10 || int(u->QueuedMission) >= 0 ||
        cargo >= u->Type->Storage - 0.01f || u->Target || m.waitingCell ||
        u->Location.X % 256 != 128 || u->Location.Y % 256 != 128 ||
        m.tacticalPaused || m.escapingDock || m.transitFrame >= 0 || u->OnBridge ||
        !standardTypes.has(u->Type->ID) || m.owner != u->Owner || humanMinerOwner(m.owner) ||
        u->MindControlledBy || u->ParasiteEatingMe || u->Berzerk || u->BerzerkDurationLeft ||
        u->Deactivated || u->EMPLockRemaining || u->WarpingOut || u->BeingWarpedOut ||
        u->TemporalTargetingMe || !departReady(u) || !nx_can_restart_ore(u)) return;
    const int direction = int(u->PathDirections[0]), pos = position(u);
    if (direction < 0 || direction >= 8 || pos < 0 ||
        pos % Width + nxminer::StepX[direction] != m.target % Width ||
        pos / Width + nxminer::StepY[direction] != m.target / Width ||
        u->Destination != cell(m.target) || !emptyVehicleReservation(m.target) ||
        !std::binary_search(m.bound.begin(),m.bound.end(),m.target)) return;
    auto* loco = static_cast<FootClass*>(u)->Locomotor.operator->();
    if (!loco || !loco->Is_Moving() || loco->Is_Moving_Now()) return;
    const int now = frame();
    if (previous < 0 || now < previous || now - previous > 8 ||
        m.blockedVehicle || m.blockedFrom != pos || m.blockedGoal != m.target || m.blockedCargo != cargo) {
        m.blockedVehicle = 0;
        m.blockedSince = now;
        m.blockedFrom = pos;
        m.blockedGoal = m.target;
        m.blockedCargo = cargo;
    }
    m.blockedSample = now;
    if (now - m.blockedSince < 240) return;
    const int old = m.target;
    if (!heldFor(m.owner,old)) {
        heldOre.push_back({m.owner,old,now});
        ++resourceRevision;
    }
    m.blockedSample = -1;
    const int target = nextCell(m);
    if (target >= 0) {
        nxminerhooks::SetManagedHarvestMission(u,10,cell(target));
    } else if (!hasResource(m)) {
        if (partial) startReturning(m,"field-blocked");
        else {
            m.phase = Phase::New; m.reason = "field-blocked";
            assign(m,true);
        }
    } else {
        // Other claims still count. Use the ordinary cell wait and resume.
        m.waitingCell = true; m.cellWaitStopped = false;
        m.cellWaitRevision = resourceRevision;
    }
    nxlog("NMIN avoid-held f=%d u=%lu h=%d pos=%d old=%d goal=%d cargo=%.2f from=%d",
          now,m.id,m.owner->ArrayIndex,pos,old,target,cargo,m.blockedSince);
}

// An adjacent vehicle can occupy the assigned tile until the engine
// drops the destination. Retry only our interrupted, partially loaded
// trip. The blocking vehicle gets no command and the tile stays usable
// by others. Check its identity again when choosing another ore cell.
inline void recoverOccupiedOre(Miner& m, float cargo, int previous) {
    auto* u = m.unit;
    if (m.target < 0 || m.target >= Cells || m.waitingCell || m.bound.size() < 2 ||
        !(cargo > 0.001f) || int(u->CurrentMission) != 10 || u->MissionStatus != 0 ||
        u->Destination || u->IsHarvesting ||
        u->OnBridge || u->Transporter || u->Team || u->Deactivated || u->EMPLockRemaining ||
        u->WarpingOut || u->BeingWarpedOut || u->TemporalTargetingMe ||
        !quietOreMiner(m) || !(cargo < u->Type->Storage - 0.01f) ||
        !std::binary_search(m.bound.begin(),m.bound.end(),m.target)) return;
    const int here = position(u), old = m.target;
    if (here < 0 || here == old || std::abs(here % Width - old % Width) > 1 ||
        std::abs(here / Width - old / Width) > 1 || !resource(old)) return;
    const DWORD vehicle = dockOccupant(old,u);
    if (!vehicle) return;
    const int now = frame();
    if (previous < 0 || previous > now || now - previous > 8 ||
        m.blockedVehicle != vehicle || m.blockedFrom != here ||
        m.blockedGoal != old || m.blockedCargo != cargo) {
        m.blockedSince = now; m.blockedVehicle = vehicle;
        m.blockedFrom = here; m.blockedGoal = old; m.blockedCargo = cargo;
    }
    m.blockedSample = now;
    if (now - m.blockedSince < 240) return;
    m.blockedSample = -1;
    // Reuse the normal in-field distance and claim checks. A failed
    // probe must not tear down the current assignment or spend its cargo.
    Miner trial = m;
    const int target = nextCell(trial,old);
    if (target < 0 || target >= Cells || target == old || !resource(target) ||
        !std::binary_search(m.bound.begin(),m.bound.end(),target) || dockOccupant(target,u)) return;
    m.occupiedTripCell = old; m.occupiedTripCar = vehicle;
    m.bound.swap(trial.bound); m.target = target; m.shortcutRoad = trial.shortcutRoad;
    nxminerhooks::ClearRememberedOre(u);
    nxminerhooks::SetManagedHarvestMission(u,10,cell(target));
    nxlog("NMIN avoid-vehicle f=%d u=%lu h=%d old=%d goal=%d vehicle=%lu cargo=%.2f since=%d",
          now,m.id,m.owner->ArrayIndex,old,target,vehicle,cargo,m.blockedSince);
}

// A vehicle left next to a dock can be cut off by other foundations
// and cliffs. Never move a merely oversubscribed or en-route miner.
inline bool bayQuiet(const Miner& m) {
    auto* u = m.unit;
    return chronoShortcut && m.phase == Phase::Waiting &&
        m.target < 0 && m.bound.empty() && !m.hadCargo && !m.waitingCell &&
        !m.dockGranted && !m.dockSent && !m.justDropped && knownLive(m) &&
        m.owner == u->Owner && !m.owner->IsHumanPlayer && !m.owner->IsInPlayerControl &&
        nx_tactical_managed(m.owner) && enabled(u) && canTeleport(u) &&
        int(u->CurrentMission) == 5 && !u->Destination && !u->IsHarvesting &&
        !u->OnBridge && !u->Transporter && !u->Team && !u->Deactivated &&
        !u->EMPLockRemaining && !u->WarpingOut && !u->BeingWarpedOut &&
        !u->TemporalTargetingMe && nxminerhooks::Cargo(u) == 0 &&
        quietOreMiner(m,Phase::Waiting);
}
inline bool bayDue(Miner& m,int previous) {
    if (!m.waitingStopped || !bayQuiet(m)) return false;
    const int now=frame(), here=position(m.unit);
    if (here<0) return false;
    if (previous<0 || now<previous || now-previous>8 || here!=m.bayFrom) {
        m.baySince=now; m.bayFrom=here;
    }
    m.baySample=now;
    if (now-m.baySince<240) return false;
    m.baySample=-1;
    return true;
}
inline bool bayReserved(Miner& m,BuildingClass* b) {
    for (const auto& it:miners) {
        const auto& other=it.second;
        if (&other==&m || other.owner!=m.owner ||
            (other.phase!=Phase::Returning && other.transitFrame<0 && !other.dockGranted)) continue;
        if ((other.refinery==0 || other.refinery==b->UniqueID) && knownLive(other)) return true;
    }
    return false;
}
// Reuse the normal field chooser and the engine's empty shortcut.
// No trip is committed until a fresh assignment after physical arrival.
inline void leaveClosedBay(Miner& m) {
    if (!bayQuiet(m) || m.bayFrom!=position(m.unit)) return;
    auto* u=m.unit;
    const int here=m.bayFrom;
    nxminer::EnginePaths local(u);
    if (!local.enclosedExit(here,here,resource)) return;
    BuildingClass* best=nullptr;
    int road=nxminer::Unreachable;
    auto* all=BuildingClass::Array.get();
    std::vector<BuildingClass*> choices;
    for (int i=0;all && i<all->Count;++i) {
        auto* b=all->Items[i];
        if (!transitCandidate(u,b) || !b->IsOnMap || cellGap(here,refineryDoor(b))<=4 ||
            bayReserved(m,b) || dockOccupant(refineryDoor(b),u)) continue;
        choices.push_back(b);
    }
    if (tracePaths) nxlog("NMIN enclosed-check f=%d u=%lu h=%d from=%d docks=%zu",frame(),m.id,m.owner->ArrayIndex,here,choices.size());
    if (choices.empty()) return;
    Snapshot scan(u);
    if (!scan.paths.valid() || scan.fields.list.empty()) return;
    std::vector<int> reserved(scan.fields.list.size(),0),claimed(Cells,0);
    for (const auto& r:heldOre) if (avoidsHeldOre(m.owner,r)) claimed[r.index]=1;
    for (const auto& it:miners) {
        const auto& other=it.second;
        if (&other==&m || other.owner!=m.owner || other.phase==Phase::Manual || !knownLive(other)) continue;
        Miner copy=other;
        const int field=reconcile(copy,scan.fields);
        if (field>=0) ++reserved[field];
        if (copy.phase==Phase::Mining && copy.target>=0) ++claimed[copy.target];
    }
    for (auto* b:choices) {
        const int door=refineryDoor(b);
        if (scan.paths.dockEntries(b,door).empty()) continue;
        auto choice=scan.paths.chooseFieldFromUnit(scan.fields,scan.kind,reserved,claimed,
            cellsPerMiner,minimumCells,gemExtraDistance,nullptr,door);
        if (choice.field<0 || choice.cell<0 || choice.distance>=nxminer::Unreachable) continue;
        if (!best || choice.distance<road || (choice.distance==road && b->UniqueID<best->UniqueID)) {
            best=b;road=choice.distance;
        }
    }
    if (best && beginTransit(m,best))
        nxlog("NMIN sealed-bay f=%d u=%lu h=%d from=%d ref=%lu road=%d since=%d",
              frame(),m.id,m.owner->ArrayIndex,here,best->UniqueID,road,m.baySince);
}

inline void tick() {
    if (!active) return;
    readConfig();
    auto* units = UnitClass::Array.get();
    if (!units) return;
    std::set<DWORD> present;
    for (int i = 0; i < units->Count; ++i) {
        UnitClass* u = units->Items[i];
        if (!live(u)) continue;
        present.insert(u->UniqueID);
        if (!enabled(u)) { miners.erase(u->UniqueID); continue; }
        track(u); // includes limbo; it must never look like a second birth
    }
    for (auto it = miners.begin(); it != miners.end();) {
        if (!present.count(it->first)) it = miners.erase(it); else ++it;
    }
    checkResources();
    refreshHeldOre();
    checkAvailability();
    std::vector<Miner*> crossed;
    std::set<int> waitingExits;
    std::vector<Miner*> bayChecks;
    for (auto& entry : miners) {
        Miner& m = entry.second;
        // This callback can repeat a frame or advance by several frames.
        // Clear before any early exit. Only uninterrupted eligible controller
        // observations accumulate game time.
        const int previousGate = m.gateSample;
        m.gateSample = -1;
        const int previousOrphan = m.orphanFrame;
        const int previousBay = m.baySample;
        m.baySample = -1;
        const int previousBlocked = m.blockedSample;
        m.blockedSample = -1;
        const bool pausedAtEntry = m.tacticalPaused;
        m.orphanFrame = -1;
        if (!knownLive(m)) continue;
        UnitClass* u = m.unit;
        if (!onMap(u)) continue;
        if (nx_gas_owned(u) || magneticTrip(u)) {
            m.miningIdleSince = -1;
            continue;
        }
        const int mission = static_cast<int>(u->CurrentMission);
        const float cargo = nxminerhooks::Cargo(u);
        const bool hit = m.hp>u->Health;
        // Consume once, after physical release. A transit, escape, tactical
        // order, ownership change or full load takes precedence over mining.
        const bool landed = m.justDropped;
        m.justDropped = false;
        // A managed trip can be interrupted without an unload. Reset the
        // timer on any genuine order, movement, return, or ownership change.
        bool idleTrip = m.phase == Phase::Mining && (mission == 5 || mission == 13)
            && !m.waitingCell && m.transitFrame < 0 && !m.tacticalPaused
            && !u->ParasiteEatingMe && !u->Target && !u->Destination
            && static_cast<int>(u->QueuedMission) < 0 && !humanMinerOwner(m.owner)
            && departReady(u);
        if (idleTrip) {
            // A Guard or Stop mission alone says nothing about the authority
            // to resume harvesting. A command can arrive before its new
            // destination, and the locomotor may still be completing a step.
            auto* loco = static_cast<FootClass*>(u)->Locomotor.operator->();
            idleTrip = m.owner == u->Owner && !m.escapingDock && !u->IsHarvesting &&
                !u->MindControlledBy && !u->Berzerk && !u->BerzerkDurationLeft &&
                nx_can_restart_ore(u) && loco && !loco->Is_Moving() && !loco->Is_Moving_Now();
        }
        if (!idleTrip) m.miningIdleSince = -1;
        m.hp=u->Health;
        if(m.transitFrame>=0) continue;
        if (m.escapingDock && escapingDock(m,cargo)) continue;
        if (cargo > 0.001f) m.hadCargo = true;
        if (u->Unloading || mission == 16) m.sawUnload = true;
        // Fallback covers save/reload or a chrono/extension unload that bypasses
        // Mission_Unload. Never treat cargo==0 alone as departure permission.
        if (m.phase == Phase::Returning && m.hadCargo && cargo <= 0.001f
            && departReady(u) && mission == 10) unloaded(u);
        if (u->ParasiteEatingMe) continue; // leave repair movement intact
        if (respectManualOrder(m)) continue;
        if (m.phase == Phase::Evading && acceptEscapeReturn(m,cargo)) continue;
        if (evade(m,hit)) continue;
        // A Python-validated DESO focus temporarily owns this AI HARV. Keep
        // its ore/return assignment; dead, allied or out-of-range targets end
        // the native lease even if the next Python decision is delayed.
        if (nx_deso_miner_order(u)) { m.tacticalPaused = true; continue; }
        if (m.tacticalPaused) {
            m.tacticalPaused = false;
            nx_control_release(u);
            event(u, 10);
        }
        if (m.phase == Phase::New || m.phase == Phase::Unloaded) {
            if (departReady(u) && (!humanMinerOwner(u->Owner) || mission == 10)) assign(m, true, previousGate);
        } else if (m.phase == Phase::Mining) {
            if (cargo >= u->Type->Storage - 0.01f) startReturning(m, "full");
            else if ((m.waitingCell || frame() == checkFrame) && !hasResource(m)) {
                if (cargo > 0.001f) startReturning(m, "field-empty");
                else { m.phase = Phase::New; m.reason = "empty-target"; assign(m, true); }
            } else if ((mission == 10 || (mission == 13 && u->Destination && !pausedAtEntry)) &&
                       m.phase == Phase::Mining && !hit) {
                restartOrphanedHarvest(m, cargo, previousOrphan, crossed);
                if (!pausedAtEntry && !landed && m.orphanFrame != frame()) {
                    if (u->Destination) recoverHeldApproach(m, cargo, previousBlocked);
                    else recoverOccupiedOre(m, cargo, previousBlocked);
                }
            } else if (idleTrip) {
                if (m.miningIdleSince < 0 || m.miningIdleSince > frame() ||
                    m.idleX != u->Location.X || m.idleY != u->Location.Y ||
                    m.idleCargo != cargo || m.idleGoal != m.target) {
                    m.miningIdleSince = frame();
                    m.idleX = u->Location.X;
                    m.idleY = u->Location.Y;
                    m.idleCargo = cargo;
                    m.idleGoal = m.target;
                }
                if (landed || frame() - m.miningIdleSince >= 90) {
                    // Recheck reachability inside the same assigned field.
                    // Keep other miners' claims and do not interrupt a dock.
                    m.miningIdleSince = -1;
                    m.target = -1;
                    int target = nextCell(m);
                    if (target >= 0) {
                        nxminerhooks::ClearRememberedOre(u);
                        nxminerhooks::SetManagedHarvestMission(u, 10, cell(target));
                        nxlog("NMIN resume-trip f=%d u=%lu mission=%d target=(%d,%d) cargo=%.2f",
                              frame(), m.id, mission, target % Width, target / Width, cargo);
                    } else {
                        m.waitingCell = true; m.cellWaitStopped = false;
                        m.cellWaitRevision = resourceRevision;
                    }
                }
            }
        }
        if (m.phase == Phase::Mining && m.waitingCell && departReady(u)) {
            if (!m.cellWaitStopped) {
                nxminerhooks::SetManagedHarvestMission(u, 5);
                m.cellWaitStopped = true;
                nxlog("NMIN cell-wait f=%d u=%lu cargo=%.2f", frame(), m.id, cargo);
            }
            if (m.cellWaitRevision != resourceRevision) {
                const int target = nextCell(m);
                m.cellWaitRevision = resourceRevision;
                if (target >= 0) {
                    m.waitingCell = false; m.cellWaitStopped = false;
                    nxminerhooks::SetManagedHarvestMission(u, 10, cell(target));
                    nxlog("NMIN cell-resume f=%d u=%lu target=(%d,%d)",
                          frame(), m.id, target % Width, target / Width);
                }
            }
        }
        if (m.phase == Phase::Mining && m.waitingCell && !hit && !pausedAtEntry && !landed)
            yieldHeldOre(m,previousOrphan,waitingExits);
        if (m.phase == Phase::Waiting) {
            if (!m.waitingStopped && departReady(u)) {
                nxminerhooks::ClearRememberedOre(u);
                event(u, 5);
                m.waitingStopped = true;
            }
            // No target exists to keep locked. Retry only after resources,
            // reservations, a claimed cell or building topology actually change.
            // A successful trip is never reselected by these revisions.
            // A failed revision-triggered search resets waitingStopped,
            // even if this vehicle never moved or changed its mission.
            const bool checkBay=!pausedAtEntry && !hit && !landed && bayDue(m,previousBay);
            if (m.waitRevision != resourceRevision && departReady(u)) assign(m, true);
            if (checkBay && m.phase==Phase::Waiting) bayChecks.push_back(&m);
        }
        m.lastMission = mission;
    }
    if (crossed.size() >= 2) exchangeCrossedClaims(crossed);
    // Collect every newly full/empty-field return before granting any dock.
    // Unit iteration/UniqueID order must never decide refinery priority.
    updateReturns();
    // Ordinary returns have priority over optional empty shortcuts.
    for(auto& entry:miners) {
        auto& m=entry.second;
        if(m.phase==Phase::Mining && m.shortcutRoad>0 && m.transitFrame<0
            && knownLive(m) && !m.tacticalPaused && !nx_gas_owned(m.unit) && !magneticTrip(m.unit))tryShortcut(m);
    }
    // Loaded returns and ordinary shortcuts retain their original priority.
    for (auto* m : bayChecks) leaveClosedBay(*m);
    static int heartbeat = -1000;
    if (frame() < heartbeat || frame() - heartbeat >= 600) {
        heartbeat = frame();
        nxlog("NMIN status f=%d miners=%zu assignments=%lu unloads=%lu revision=%d",
              frame(), miners.size(), assignments, deposits, resourceRevision);
    }
}

} // namespace nxminerctl
