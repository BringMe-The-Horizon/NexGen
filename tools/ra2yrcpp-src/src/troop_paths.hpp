#pragma once

// Local grouping queries only. Reuses the checked, read-only clearance and
// height-transition ABIs documented in docs/miner_path_research.md. No orders,
// dummy units, RNG, or engine pathfinding scratch are used.
#include "ra2/yrpp_export.hpp"
#ifndef NX_PATHS_ONLY
#include "ra2yrproto/commands_yr.pb.h"
#endif
#include "miner_core.hpp"
#include <TerrainClass.h>
#include <TerrainTypeClass.h>
#include <cmath>
#include <memory>
#include <set>
#include <tuple>
#include <unordered_map>

namespace trooppaths {
constexpr int Width = 512, Cells = Width * Width;
constexpr double Limit = 5.0 * 256.0;
struct Point { double x, y; int node; };
inline double distance(const Point& a, const Point& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}
inline Point center(int node) {
    const int i = node % Cells;
    return {double((i % Width) * 256 + 128), double((i / Width) * 256 + 128), node};
}

class Paths {
    SpeedType speed_;
    MovementZone zone_;
    bool crusher_;
    bool geography_ = false;
    HouseClass* owner_;
    int restricted_;
    BuildingClass* exitSource_ = nullptr;
    std::unordered_map<int, bool> clear_;
public:
    Paths(TechnoTypeClass* type, HouseClass* owner, int restricted, BuildingClass* exitSource=nullptr)
        : speed_(type->SpeedType), zone_(type->MovementZone), crusher_(type->Crusher),
          owner_(owner), restricted_(restricted), exitSource_(exitSource) {}
    // Starting geography: a normal tracked tank, without transient buildings
    // or unit traffic. No dependency on a mod's HTNK/LTNK movement settings.
    Paths() : speed_(SpeedType::Track), zone_(MovementZone::Normal), crusher_(true),
              geography_(true), owner_(nullptr), restricted_(-1) {}
    CellClass* cell(int node) const {
        if (node < 0 || node >= Cells * 2) return nullptr;
        const int i = node % Cells;
        CellStruct p{short(i % Width), short(i / Width)};
        auto* c = MapClass::Instance->TryGetCellAt(p);
        return c && c->MapCoords == p ? c : nullptr;
    }
    bool clear(int node) {
        const auto found = clear_.find(node);
        if (found != clear_.end()) return found->second;
        auto* c = cell(node);
        const bool deck = node >= Cells;
        bool ok = c && (!deck || c->ContainsBridge());
        if (ok) {
            using Usable = bool (__thiscall*)(MapClass*, const CellStruct*, bool);
            using Clear = bool (__thiscall*)(CellClass*, SpeedType, bool, bool, int, MovementZone, int, bool);
            const int level = int(static_cast<signed char>(c->Level)) + (deck ? CellClass::BridgeLevels : 0);
            ok = reinterpret_cast<Usable>(0x578460)(MapClass::Instance, &c->MapCoords, true) &&
                reinterpret_cast<Clear>(0x4834A0)(c, speed_, true, true, -1,
                    zone_, level, true);
            if (ok && !deck && restricted_ >= 0 && int(c->LandType) != restricted_) ok = false;
        }
        // Restore static blockers hidden by native ignore-traffic flags.
        for (auto* o = ok ? (deck ? c->AltObject : c->FirstObject) : nullptr; o; o = o->NextObject) {
            if (o->InLimbo) continue;
            using Kind = AbstractType (__thiscall*)(ObjectClass*);
            const auto kind = reinterpret_cast<Kind>((*reinterpret_cast<void***>(o))[0x2C / 4])(o);
            if (kind == AbstractType::Terrain) {
                auto* t = static_cast<TerrainClass*>(o);
                if (t->Type && t->Type->Crushable && crusher_) continue;
                ok = false; break;
            }
            if (kind == AbstractType::Building) {
                if (geography_) continue;
                auto* b = static_cast<BuildingClass*>(o);
                // Only a query for an observed occupant of this own service
                // building gets this source exit. Other buildings still block.
                if (b == exitSource_) continue;
                if (b->Type && b->Type->InvisibleInGame) continue;
                using Ally = bool (__thiscall*)(HouseClass*, const HouseClass*);
                if (b->Type && b->Type->Gate && b->Owner && owner_ &&
                    reinterpret_cast<Ally>(0x4F9A50)(owner_, b->Owner)) continue;
                ok = false; break;
            }
        }
        clear_[node] = ok;
        return ok;
    }
    struct Tube { unsigned char pad[0x24]; CellStruct enter, exit; int facing, faces[100], count; };
    static_assert(offsetof(Tube, faces) == 0x30 && offsetof(Tube, count) == 0x1C0, "tube ABI");
    const Tube* tube(CellClass* c) const {
        if (!c || c->TubeIndex < 0 || c->TubeIndex > 127) return nullptr;
        using Fn = const Tube* (__thiscall*)(CellClass*);
        return reinterpret_cast<Fn>(0x484F20)(c);
    }
    bool step(int from, int direction, int& destination, bool occupiedStart=false) {
        auto* a = cell(from);
        if (!a || (!occupiedStart && !clear(from))) return false;
        const int x = a->MapCoords.X + nxminer::StepX[direction];
        const int y = a->MapCoords.Y + nxminer::StepY[direction];
        if (x < 0 || y < 0 || x >= Width || y >= Width) return false;
        auto* b = cell(y * Width + x);
        if (!b) return false;
        const auto* ta = tube(a); const auto* tb = tube(b);
        if ((ta && !nxminer::tunnel_mouth_allows((direction + 4) % 8, ta->facing)) ||
            (tb && !nxminer::tunnel_mouth_allows(direction, tb->facing))) return false;
        int level = int(static_cast<signed char>(a->Level)) + (from >= Cells ? CellClass::BridgeLevels : 0);
        const int delta = level - int(static_cast<signed char>(b->Level));
        bool deck = b->ContainsBridge() && (delta > 1 || delta < -1);
        using Fn = Move (__thiscall*)(void*, CellClass*, int, int*, bool*, CellClass*);
        if (reinterpret_cast<Fn>(0x4D9C60)(nullptr, b, direction, &level, &deck, a) == Move::No)
            return false;
        destination = y * Width + x + (deck ? Cells : 0);
        return clear(destination);
    }
    bool safeStep(int from, int d, int& to, bool occupiedStart=false) {
        // Native cell A* (0x429DC2/0x429F54) checks the actual destination.
        // Requiring both unused axial neighbours invents a restriction absent
        // from the engine, trapping the recorded ice-map factory survivors.
        // step still checks static occupancy, native slope/deck and tube gates.
        return step(from, d, to,occupiedStart);
    }
    bool line(const Point& a, const Point& b) {
        if (!clear(a.node) || !clear(b.node)) return false;
        int current = a.node;
        const double dx = b.x-a.x, dy = b.y-a.y;
        const int sx = (dx > 0) - (dx < 0), sy = (dy > 0) - (dy < 0);
        int x = (current % Cells) % Width, y = (current % Cells) / Width;
        const int tx = (b.node % Cells) % Width, ty = (b.node % Cells) / Width;
        const double inf = 1e100;
        double nx = sx ? ((sx>0 ? (x+1)*256.0 : x*256.0)-a.x)/dx : inf;
        double ny = sy ? ((sy>0 ? (y+1)*256.0 : y*256.0)-a.y)/dy : inf;
        const int crossings = std::abs(tx-x) + std::abs(ty-y) + 1;
        for (int guard=0; guard<crossings && (x!=tx || y!=ty); ++guard) {
            int mx=0, my=0;
            if (std::abs(nx-ny)<1e-9) { mx=sx; my=sy; nx+=256/std::abs(dx); ny+=256/std::abs(dy); }
            else if (nx<ny) { mx=sx; nx+=256/std::abs(dx); }
            else { my=sy; ny+=256/std::abs(dy); }
            int d=0;
            while (d<8 && (nxminer::StepX[d]!=mx || nxminer::StepY[d]!=my)) ++d;
            int next;
            if (d==8 || !safeStep(current, d, next)) return false;
            current=next; x+=mx; y+=my;
        }
        return current == b.node;
    }
    bool reaches(const Point& source, const Point& target, double limit=Limit) {
        if (distance(source,target)>limit || !clear(source.node) || !clear(target.node)) return false;
        if (line(source,target)) return true;
        // Bounded local route; endpoints keep subcell coordinates. Straight
        // visible segments retain Euclidean distance (3-4-5 stays exactly 5).
        using Item=std::pair<double,int>;
        std::priority_queue<Item,std::vector<Item>,std::greater<Item>> open;
        std::unordered_map<int,double> best;
        best[source.node]=0; open.push({0,source.node});
        while (!open.empty()) {
            const auto item=open.top(); open.pop();
            const double cost=item.first; const int node=item.second;
            if (best[node]!=cost) continue;
            const Point here=node==source.node ? source : center(node);
            if (cost+distance(here,target)<=limit+1e-7 && line(here,target)) return true;
            auto offer=[&](int next,double added) {
                const double total=cost+added;
                if (total+distance(center(next),target)>limit+1e-7) return;
                const auto old=best.find(next);
                if (old==best.end() || total<old->second) { best[next]=total; open.push({total,next}); }
            };
            for (int d=0;d<8;++d) {
                int next;
                if (safeStep(node,d,next)) offer(next,distance(here,center(next)));
            }
            const auto* t=node<Cells ? tube(cell(node)) : nullptr;
            if (t && t->enter==cell(node)->MapCoords && t->exit.X>=0 && t->exit.X<Width && t->exit.Y>=0 && t->exit.Y<Width) {
                const int dest=t->exit.Y*Width+t->exit.X;
                const int length=nxminer::tunnel_distance(t->enter.X,t->enter.Y,t->exit.X,t->exit.Y,t->faces,t->count);
                if (length!=nxminer::Unreachable && tube(cell(dest)) && clear(dest))
                    offer(dest,length*256.0/1000.0+distance(here,center(node)));
            }
        }
        return false;
    }
};

#ifndef NX_PATHS_ONLY
inline void read(const ra2yrproto::commands::TroopPathQuery& request,
                 ra2yrproto::commands::TroopPathQuery& result) {
    result.set_version(1); result.set_snapshot_frame(request.snapshot_frame());
    result.set_terrain_frame(Unsorted::CurrentFrame);
    if (!MapClass::Instance || !MapClass::Instance->Cells.Items) {
        for (const auto& u:request.units()) result.add_unavailable(u.pointer_self());
        return;
    }
    std::map<unsigned,std::pair<FootClass*,TechnoTypeClass*>> live;
    std::map<TechnoTypeClass*,int> restrictions;
    for (int i=0;i<UnitClass::Array->Count;++i) { auto* u=UnitClass::Array->Items[i]; if(u) {
        live[unsigned(u)]={u,u->Type}; if(u->Type) restrictions[u->Type]=int(u->Type->MovementRestrictedTo);
    } }
    for (int i=0;i<InfantryClass::Array->Count;++i) { auto* u=InfantryClass::Array->Items[i]; if(u) live[unsigned(u)]={u,u->Type}; }
    using Profile=std::pair<TechnoTypeClass*,HouseClass*>;
    std::map<Profile,std::unique_ptr<Paths>> profiles;
    struct Input { const ra2yrproto::ra2yr::Object* raw; Point point; Paths* paths; };
    std::vector<Input> inputs;
    std::set<unsigned> seen;
    for (const auto& r:request.units()) {
        if (!seen.insert(r.pointer_self()).second) continue;
        const auto found=live.find(r.pointer_self());
        if (found==live.end()) { result.add_unavailable(r.pointer_self()); continue; }
        auto* u=found->second.first; auto* t=found->second.second;
        const auto& pos=r.coordinates();
        if (!t || !u->IsAlive || u->InLimbo || !u->IsOnMap || u->Health<=0 || u->TubeIndex>=0 ||
                unsigned(u->UniqueID)!=r.unique_id() || unsigned(u->Owner)!=r.pointer_house() ||
                unsigned(t)!=r.pointer_technotypeclass() || pos.x()<0 || pos.y()<0 ||
                pos.x()>=Width*256 || pos.y()>=Width*256 || (r.movement_domain()!=1 && r.movement_domain()!=2)) {
            result.add_unavailable(r.pointer_self()); continue;
        }
        auto& p=profiles[{t,u->Owner}];
        if (!p) p.reset(new Paths(t,u->Owner,restrictions.count(t) ? restrictions[t] : -1));
        int node=(pos.y()/256)*Width+pos.x()/256;
        if (r.on_bridge() && p->cell(node) && p->cell(node)->ContainsBridge()) node+=Cells;
        inputs.push_back({&r,{double(pos.x()),double(pos.y()),node},p.get()});
    }
    std::vector<int> parent(inputs.size());
    for(int i=0;i<int(parent.size());++i) parent[i]=i;
    auto root=[&](int i) { while(parent[i]!=i) {parent[i]=parent[parent[i]];i=parent[i];} return i; };
    using Bucket=std::tuple<unsigned,int,int,int>;
    std::map<Bucket,std::vector<int>> buckets;
    for(int i=0;i<int(inputs.size());++i) {
        const auto& a=inputs[i]; const int bx=int(a.point.x)/1280, by=int(a.point.y)/1280;
        for(int dx=-1;dx<=1;++dx) for(int dy=-1;dy<=1;++dy) {
            const auto it=buckets.find({a.raw->pointer_house(),a.raw->movement_domain(),bx+dx,by+dy});
            if(it==buckets.end()) continue;
            for(int j:it->second) {
                int ri=root(i),rj=root(j); if(ri==rj) continue;
                const auto& b=inputs[j];
                if(distance(a.point,b.point)>Limit) continue;
                if(a.paths->reaches(a.point,b.point) && b.paths->reaches(b.point,a.point)) {
                    parent[rj]=ri;
                    auto* link=result.add_links(); link->set_first(a.raw->pointer_self()); link->set_second(b.raw->pointer_self());
                }
            }
        }
        buckets[{a.raw->pointer_house(),a.raw->movement_domain(),bx,by}].push_back(i);
    }
}
#endif
} // namespace trooppaths
