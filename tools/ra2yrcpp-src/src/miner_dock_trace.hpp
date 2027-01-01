#pragma once

// Read-only docking observation. Include after NexGen's nxlog declaration and
// call nxminerdocktrace::trace(iniDockTrace) once per game frame. The caller's
// INI default must be false. This works independently of the miner controller
// so the same log format can compare native and managed harvesters.
#include <windows.h>
#include <Unsorted.h>
#include <BuildingClass.h>
#include <HouseClass.h>
#include <UnitClass.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace nxminerdocktrace {

using LiveTechnos = std::map<const TechnoClass*, DWORD>;

inline bool hasLink(const TechnoClass* sender, const TechnoClass* receiver) {
    for (int i = 0; sender->RadioLinks.Items && i < sender->RadioLinks.Capacity; ++i)
        if (sender->RadioLinks.Items[i] == receiver) return true;
    return false;
}

inline std::string links(const TechnoClass* sender, const LiveTechnos& live) {
    std::string result;
    for (int i = 0; sender->RadioLinks.Items && i < sender->RadioLinks.Capacity; ++i) {
        const TechnoClass* receiver = sender->RadioLinks.Items[i];
        if (!receiver) continue;
        if (!result.empty()) result += ',';
        const auto found = live.find(receiver);
        if (found == live.end()) {
            // Do not dereference a receiver no longer present in the live array.
            result += std::to_string(i) + ":stale";
        } else {
            result += std::to_string(i) + ':' + std::to_string(found->second)
                + "/back=" + (hasLink(receiver, sender) ? "1" : "0");
        }
    }
    return result.empty() ? "-" : result;
}

inline void trace(bool enabled) {
    static std::map<DWORD, std::string> previous;
    static int lastFrame = -1;
    if (!enabled) {
        previous.clear();
        lastFrame = -1;
        return;
    }
    const int currentFrame = static_cast<int>(Unsorted::CurrentFrame);
    if (currentFrame == lastFrame) return;
    if (currentFrame < lastFrame) previous.clear();
    lastFrame = currentFrame;

    LiveTechnos live;
    auto* technos = TechnoClass::Array.get();
    for (int i = 0; technos && i < technos->Count; ++i) {
        const TechnoClass* t = technos->Items[i];
        if (t) live.emplace(t, t->UniqueID);
    }
    std::vector<BuildingClass*> refineries;
    auto* buildings = BuildingClass::Array.get();
    for (int i = 0; buildings && i < buildings->Count; ++i) {
        BuildingClass* b = buildings->Items[i];
        if (b && b->Type && b->Type->Refinery && b->IsAlive
            && b->Health > 0 && !b->InLimbo) refineries.push_back(b);
    }

    std::set<DWORD> observed;
    auto* units = UnitClass::Array.get();
    for (int i = 0; units && i < units->Count; ++i) {
        UnitClass* u = units->Items[i];
        if (!u || !u->Type || !u->Type->Harvester || !u->IsAlive || u->Health <= 0) continue;
        const int cx = u->Location.X / 256, cy = u->Location.Y / 256;
        BuildingClass* nearest = nullptr;
        int nearestDistance = 9;
        for (BuildingClass* b : refineries) {
            const int dx = b->Location.X / 256 + 3, dy = b->Location.Y / 256 + 1;
            const int distance = std::max(std::abs(cx - dx), std::abs(cy - dy));
            if (distance <= 8 && (distance < nearestDistance
                || (distance == nearestDistance && nearest && b->UniqueID < nearest->UniqueID))) {
                nearest = b;
                nearestDistance = distance;
            }
        }
        if (!nearest) continue;

        // Prefer the actual linked refinery for handshake inspection, while
        // retaining nearest/near distance so the observation window is explicit.
        BuildingClass* refinery = nearest;
        for (BuildingClass* b : refineries)
            if (hasLink(u, b)) { refinery = b; break; }

        const std::string unitLinks = links(u, live);
        const std::string refineryLinks = links(refinery, live);
        const float cargo = u->Tiberium.Tiberium1 + u->Tiberium.Tiberium2
            + u->Tiberium.Tiberium3 + u->Tiberium.Tiberium4;
        // These Facing.h methods are local inline arithmetic and read timers;
        // they do not invoke a JMP_THIS stub or mutate the game's facing state.
        const unsigned primary = u->PrimaryFacing.Current().Raw;
        const unsigned primaryDesired = u->PrimaryFacing.Desired().Raw;
        const unsigned secondary = u->SecondaryFacing.Current().Raw;
        const unsigned secondaryDesired = u->SecondaryFacing.Desired().Raw;
        char state[1024];
        std::snprintf(state, sizeof(state),
            "u=%lu type=%s house=%d c=(%d,%d) lep=(%d,%d,%d)"
            " mission=%d status=%d queued=%d cargo=%.6g storage=%d"
            " pcur=%04X pdes=%04X prot=%d scur=%04X sdes=%04X srot=%d r6af=%d"
            " onmap=%d limbo=%d unloading=%d harvesting=%d tether=%d alt-tether=%d"
            " ref=%lu door=(%d,%d) nearest=%lu near=%d ulinks=[%s] rlinks=[%s]"
            " rtether=%d ralt-tether=%d rpower=%d",
            u->UniqueID, u->Type->ID, u->Owner ? u->Owner->ArrayIndex : -1,
            cx, cy, u->Location.X, u->Location.Y, u->Location.Z,
            static_cast<int>(u->CurrentMission), u->MissionStatus,
            static_cast<int>(u->QueuedMission), static_cast<double>(cargo), u->Type->Storage,
            primary, primaryDesired, u->PrimaryFacing.IsRotating(),
            secondary, secondaryDesired, u->SecondaryFacing.IsRotating(), u->unknown_bool_6AF,
            u->IsOnMap, u->InLimbo, u->Unloading, u->IsHarvesting,
            u->unknown_bool_418, u->unknown_bool_419,
            refinery->UniqueID, refinery->Location.X / 256 + 3, refinery->Location.Y / 256 + 1,
            nearest->UniqueID, nearestDistance, unitLinks.c_str(), refineryLinks.c_str(),
            refinery->unknown_bool_418, refinery->unknown_bool_419, refinery->HasPower);
        std::string record(state);
        observed.insert(u->UniqueID);
        const auto before = previous.find(u->UniqueID);
        if (before == previous.end() || before->second != record) {
            nxlog("NDTRACE f=%d %s", currentFrame, record.c_str());
            previous[u->UniqueID] = std::move(record);
        }
    }
    for (auto it = previous.begin(); it != previous.end();) {
        if (!observed.count(it->first)) {
            nxlog("NDTRACE f=%d u=%lu END reason=outside-window-or-removed", currentFrame, it->first);
            it = previous.erase(it);
        } else ++it;
    }
}

} // namespace nxminerdocktrace
