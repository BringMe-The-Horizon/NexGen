#pragma once

#include "troop_paths.hpp"
#include <ScenarioClass.h>
#include <cstring>

namespace startingland {
constexpr double LimitCells = 30.0;

template<class Start, class Link>
inline void survey(Start start, Link link) {
    auto* scenario = ScenarioClass::Instance.get();
    auto* houses = HouseClass::Array.get();
    if (!scenario || !houses || !MapClass::Instance || !MapClass::Instance->Cells.Items) return;
    trooppaths::Paths paths;
    std::vector<std::pair<unsigned, trooppaths::Point>> points;
    for (int i=0; i<houses->Count; ++i) {
        auto* h = houses->Items[i];
        if (!h || !h->Type || std::strcmp(h->Type->ID,"Neutral")==0 ||
                std::strcmp(h->Type->ID,"Special")==0) continue;
        CellStruct cell{};
        int spawn=-1;
        bool known=false;
        // Scenario's assignment survives MCV movement, deployment and defeat.
        // Never substitute a currently visible construction yard as a start.
        for (int slot=0; slot<8; ++slot) {
            if (scenario->HouseIndices[slot] != h->ArrayIndex) continue;
            spawn=slot;
            // Ares replaces waypoint storage. Read through the engine ABI so
            // its extension participates; the vanilla inline array is empty.
            using Defined = bool (__thiscall*)(ScenarioClass*, int);
            using GetWaypoint = CellStruct* (__thiscall*)(ScenarioClass*, CellStruct*, int);
            if (!reinterpret_cast<Defined>(0x68BD80)(scenario, slot)) break;
            reinterpret_cast<GetWaypoint>(0x68BCC0)(scenario, &cell, slot);
            if (cell.X<0 || cell.Y<0 || cell.X>=trooppaths::Width || cell.Y>=trooppaths::Width) break;
            const int node = cell.Y*trooppaths::Width + cell.X;
            if (paths.clear(node)) {
                known=true;
                points.push_back({unsigned(h), trooppaths::center(node)});
            }
            break;
        }
        start(h,spawn,cell,known);
    }
    for (unsigned i=0; i<points.size(); ++i) for (unsigned j=i+1; j<points.size(); ++j) {
        const auto& a=points[i]; const auto& b=points[j];
        if (trooppaths::distance(a.second,b.second)>LimitCells*256.0) continue;
        if (paths.reaches(a.second,b.second,LimitCells*256.0) &&
                paths.reaches(b.second,a.second,LimitCells*256.0)) {
            link(a.first,b.first);
        }
    }
}
#ifndef NX_PATHS_ONLY
inline void read(const ra2yrproto::commands::StartingLandQuery& request,
                 ra2yrproto::commands::StartingLandQuery& result) {
    result.set_version(1);
    result.set_snapshot_frame(request.snapshot_frame());
    result.set_terrain_frame(Unsorted::CurrentFrame);
    result.set_limit_cells(LimitCells);
    survey([&](HouseClass* h,int slot,CellStruct cell,bool known){
        auto* start=result.add_starts();
        start->set_owner(unsigned(h)); start->set_array_index(h->ArrayIndex);
        start->set_spawn_index(slot); start->set_x(cell.X); start->set_y(cell.Y);
        start->set_known(known);
    },[&](unsigned a,unsigned b){
        auto* link=result.add_links(); link->set_first(a); link->set_second(b);
    });
}
#endif
} // namespace startingland
