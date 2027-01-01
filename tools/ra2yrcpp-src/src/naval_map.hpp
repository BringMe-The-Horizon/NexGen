#pragma once

#include "ra2/yrpp_export.hpp"
#include "ra2yrproto/commands_yr.pb.h"
#include <TerrainClass.h>
#include <TerrainTypeClass.h>
#include <map>
#include <set>
#include <cstring>
#include <vector>

namespace navalmap {
constexpr int DX[8] = {0, 1, 1, 1, 0, -1, -1, -1};
constexpr int DY[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

inline bool speed(CellClass* c, int profile) {
    // Engine Ground[LandType].Cost[SpeedType], as read by 0x4834A0.
    // Ignore object occupation: this is geography, not a current unit path.
    const int land = int(c->LandType);
    return land >= 0 && land < 12 && profile >= 0 && profile < 8 &&
        reinterpret_cast<const float*>(0x89EA40)[land * 9 + profile] > 0;
}

inline bool transition(CellClass* a, CellClass* b, int direction) {
    // Same read-only height/slope transition used by native miner path queries.
    // Ground layer only; repaired bridge decks are joined separately.
    using Fn = Move (__thiscall*)(void*, CellClass*, int, int*, bool*, CellClass*);
    int level = int(static_cast<signed char>(a->Level));
    bool deck = false;
    const auto result = reinterpret_cast<Fn>(0x4D9C60)(nullptr, b, direction, &level, &deck, a);
    return result != Move::No && !deck;
}
inline bool bridgeTransition(CellClass* a,CellClass* b,int direction) {
    const bool fromDeck=a->ContainsBridge(),toDeck=b->ContainsBridge();
    if(!fromDeck && !toDeck)return false;
    using Fn=Move (__thiscall*)(void*,CellClass*,int,int*,bool*,CellClass*);
    int level=int(static_cast<signed char>(a->Level))+(fromDeck?CellClass::BridgeLevels:0);
    bool deck=toDeck && std::abs(level-int(static_cast<signed char>(b->Level)))>1;
    return reinterpret_cast<Fn>(0x4D9C60)(nullptr,b,direction,&level,&deck,a)!=Move::No &&
        deck==toDeck && (fromDeck || speed(a,int(SpeedType::Track))) &&
        (toDeck || speed(b,int(SpeedType::Track)));
}

inline void read(ra2yrproto::commands::NavalMapQuery& out) {
    auto* map = MapClass::Instance.get();
    if (!map || !map->Cells.Items) return;
    out.set_version(1);
    out.set_frame(static_cast<unsigned>(Unsorted::CurrentFrame));
    out.set_width(map->MapCoordBounds.Right + 1);
    out.set_height(map->MapCoordBounds.Bottom + 1);
    const int width=int(out.width()),height=int(out.height());
    std::vector<CellClass*> cells(size_t(width)*size_t(height),nullptr);
    auto at=[&](int x,int y) -> CellClass* {
        return x>=0 && x<width && y>=0 && y<height ? cells[size_t(y)*width+x] : nullptr;
    };
    using Usable = bool (__thiscall*)(MapClass*, const CellStruct*, bool);
    for (int y = 0; y < int(out.height()); ++y) for (int x = 0; x < int(out.width()); ++x) {
        CellStruct xy{short(x), short(y)};
        auto* c = map->TryGetCellAt(xy);
        if (c && c->MapCoords == xy &&
            reinterpret_cast<Usable>(0x578460)(map, &xy, true)) cells[size_t(y)*width+x] = c;
    }
    std::set<std::pair<int, int>> resources;
    for (int i = 0; i < TerrainClass::Array->Count; ++i) {
        auto* t = TerrainClass::Array->Items[i];
        if (t && t->Type && t->Type->SpawnsTiberium && !t->InLimbo && t->Health > 0)
            resources.insert({t->Location.X / 256, t->Location.Y / 256});
    }
    // Preserve std::map<pair<x,y>> publication order exactly. Membership and
    // all eight live engine transitions are still checked on every query.
    for (int x=0;x<width;++x) for (int y=0;y<height;++y) {
        auto* c = at(x,y);
        if (!c) continue;
        auto* dst = out.add_cells();
        dst->set_x(x); dst->set_y(y);
        using Tile = bool (__thiscall*)(CellClass*);
        auto* overlay = c->OverlayTypeIndex >= 0 && c->OverlayTypeIndex < OverlayTypeClass::Array->Count
                      ? OverlayTypeClass::Array->Items[c->OverlayTypeIndex] : nullptr;
        // Low bridges (including their destroyed/repairable placeholders) are
        // overlays, not the raised-bridge tile sets or CellFlags::Bridge.
        const bool lowBridge = (overlay && std::strncmp(overlay->ID, "LOBRD", 5) == 0) ||
                               reinterpret_cast<Tile>(0x486750)(c) ||
                               reinterpret_cast<Tile>(0x486770)(c);
        const bool highBridge = c->ContainsBridgeEx() || c->BridgeOwnerCell;
        dst->set_bridge(lowBridge || highBridge);
        dst->set_bridge_passable(c->ContainsBridge() || (lowBridge && speed(c,int(SpeedType::Track))));
        const int level = int(static_cast<signed char>(c->Level));
        dst->set_level(level);
        dst->set_bridge_level(level + (highBridge && !lowBridge ? CellClass::BridgeLevels : 0));
        dst->set_water(c->LandType == LandType::Water);
        dst->set_land(speed(c, int(SpeedType::Track)) && !dst->bridge());
        dst->set_resource_spawner(resources.count({x,y}) != 0);
        unsigned landEdges = 0, transportEdges = 0, bridgeEdges=0;
        for (int d = 0; d < 8; ++d) {
            auto* other = at(x+DX[d],y+DY[d]);
            if (!other) continue;
            if(bridgeTransition(c,other,d))bridgeEdges|=1u<<d;
            if (!transition(c, other, d)) continue;
            if (speed(c, int(SpeedType::Track)) && speed(other, int(SpeedType::Track)))
                landEdges |= 1u << d;
            // Landing craft use the hover terrain profile. The height/slope
            // test is essential: water next to a cliff is not a landing beach.
            if (speed(c, int(SpeedType::Hover)) && speed(other, int(SpeedType::Hover)))
                transportEdges |= 1u << d;
        }
        dst->set_land_edges(landEdges);
        dst->set_transport_edges(transportEdges);
        dst->set_bridge_land_edges(bridgeEdges);
        // Tunnels are land connections, independent of the bridge graph.
        struct Tube { unsigned char abstract[0x24]; CellStruct enter, exit; };
        if (c->TubeIndex >= 0 && c->TubeIndex <= 127) {
            using GetTube = const Tube* (__thiscall*)(CellClass*);
            auto* tube = reinterpret_cast<GetTube>(0x484F20)(c);
            if (tube && tube->enter == c->MapCoords && at(tube->exit.X,tube->exit.Y)) {
                dst->set_tunnel(true); dst->set_tunnel_x(tube->exit.X); dst->set_tunnel_y(tube->exit.Y);
            }
        }
    }
}
} // namespace navalmap
