#pragma once
// Checked live object identity, weapon legality and terrain routes. No orders,
// RNG, dummy units, or writes into the engine pathfinder's scratch storage.
#include "troop_paths.hpp"
#include "maneuver_live_lookup.hpp"
#include <WeaponTypeClass.h>
#include <WarheadTypeClass.h>
#include <BulletTypeClass.h>
#include <RadSiteClass.h>

namespace maneuverquery {
template<class Fn, class T> inline Fn vt(T* p, unsigned offset) {
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(p))[offset/4]);
}
inline bool living(ObjectClass* o) {
    return o && o->IsAlive && o->Health > 0 && !o->InLimbo && o->IsOnMap;
}
inline bool air(TechnoTypeClass* t) {
    return t->JumpJet || t->BalloonHover || t->ConsideredAircraft ||
           t->MovementZone == MovementZone::Fly || t->SpeedType == SpeedType::Winged;
}
inline bool blocked_allied_refinery_dock(UnitClass* vehicle, BuildingClass* refinery, int node) {
    if (!refinery->Type || !refinery->Type->Refinery || !refinery->Owner ||
        !vehicle->Type || vehicle->Type->Harvester || vehicle->Owner == refinery->Owner)
        return false;
    const int door = (refinery->Location.Y/256+1)*trooppaths::Width + refinery->Location.X/256+3;
    if (node != door || vehicle->Owner->Defeated || refinery->Owner->Defeated) return false;
    const int a = vehicle->Owner->ArrayIndex, b = refinery->Owner->ArrayIndex;
    if (a < 0 || a >= 32 || b < 0 || b >= 32) return false;
    if (!(vehicle->Owner->Allies.data & (1u << b)) && !(refinery->Owner->Allies.data & (1u << a)))
        return false;
    auto* units = UnitClass::Array.get();
    for (int i=0; units && i<units->Count; ++i) {
        auto* miner = units->Items[i];
        if (!miner || miner->Owner != refinery->Owner || !miner->Type || !miner->Type->Harvester ||
            !living(miner) || !miner->RadioLinks.Items || miner->RadioLinks.Capacity == 0 ||
            miner->RadioLinks.Items[0] != refinery)
            continue;
        if (miner->Tiberium.Tiberium1 + miner->Tiberium.Tiberium2
            + miner->Tiberium.Tiberium3 + miner->Tiberium.Tiberium4 > 0)
            return true;
    }
    return false;
}

inline BuildingClass* own_service_source(FootClass* u, trooppaths::Paths& paths, int node) {
    using Kind=AbstractType (__thiscall*)(ObjectClass*);
    if (!living(u) || !u->Owner || vt<Kind>(u,0x2C)(u)!=AbstractType::Unit) return nullptr;
    auto* c=paths.cell(node);
    if (!c) return nullptr;
    for (auto* o=node>=trooppaths::Cells?c->AltObject:c->FirstObject; o; o=o->NextObject) {
        if (!living(o) || vt<Kind>(o,0x2C)(o)!=AbstractType::Building) continue;
        auto* b=static_cast<BuildingClass*>(o);
        if (blocked_allied_refinery_dock(static_cast<UnitClass*>(u),b,node)) return b;
        if (b->Owner==u->Owner && b->Type &&
            (b->Type->Factory==AbstractType::UnitType || b->Type->Refinery)) return b;
    }
    return nullptr;
}
// Rust tags only a guard's two side steps with the negative factory UID.
// A successful check must not make the factory traversable in Paths' cache.
inline bool gate_edge(FootClass* u, trooppaths::Paths& paths, int start, int end,
                      unsigned factoryID, int dx, int dy) {
    using Kind=AbstractType (__thiscall*)(ObjectClass*);
    if (!factoryID || !living(u) || u->OnBridge || dx!=1 || (dy!=1 && dy!=-1) ||
        vt<Kind>(u,0x2C)(u)!=AbstractType::Unit || !u->Owner || u->Owner->Defeated ||
        u->Owner->IsHumanPlayer || u->Owner->IsInPlayerControl || u->Target ||
        u->Transporter || u->MindControlledBy || u->Berzerk || u->Destination ||
        (u->CurrentMission!=Mission::Sleep && u->CurrentMission!=Mission::Guard &&
         u->CurrentMission!=Mission::Area_Guard)) return false;
    auto* car=static_cast<UnitClass*>(u);
    if (!car->Type || car->Type->Harvester || car->Type->Naval || car->ParasiteEatingMe ||
        car->TubeIndex>=0 || (car->RadioLinks.Items && car->RadioLinks.Capacity>0 &&
                              car->RadioLinks.Items[0])) return false;
    auto* cell=paths.cell(start);
    if (!cell) return false;
    const int x=u->Location.X/256, y=u->Location.Y/256;
    for (auto* o=cell->FirstObject; o; o=o->NextObject) {
        if (!living(o) || o->UniqueID!=factoryID || vt<Kind>(o,0x2C)(o)!=AbstractType::Building) continue;
        auto* b=static_cast<BuildingClass*>(o);
        auto* host=b->Owner;
        if (!b->Type || b->Type->Factory!=AbstractType::UnitType ||
            !nxroles::is(b->Type->ID,"GAWEAP") || !host || host==u->Owner || host->Defeated ||
            b->Location.X/256+4!=x || b->Location.Y/256+1!=y) return false;
        const int a=u->Owner->ArrayIndex, h=host->ArrayIndex;
        if (a<0 || h<0 || a>=24 || h>=24 || a==h || !(host->Allies.data & (1u<<a)) ||
            !(u->Owner->Allies.data & (1u<<h))) return false;
        auto* units=UnitClass::Array.get();
        for (int j=0; units && j<units->Count; ++j) {
            auto* t=units->Items[j];
            if (!living(t) || t->Owner!=host || t->OnBridge || t->Transporter ||
                !t->Type || t->Type->Naval || t->Location.X/256!=x-2 || t->Location.Y/256!=y ||
                (t->CurrentMission!=Mission::Move && t->CurrentMission!=Mission::Guard &&
                 t->CurrentMission!=Mission::Sleep && t->CurrentMission!=Mission::Area_Guard)) continue;
            for (int d=0;d<8;++d) if (nxminer::StepX[d]==dx && nxminer::StepY[d]==dy) {
                int next=0;
                return paths.safeStep(start,d,next,true) && next==end;
            }
            return false;
        }
        return false;
    }
    return false;
}
struct RecoveryBudget { int searches=0; bool recovery=false; bool deferred=false; };
inline void route(FootClass* u, TechnoTypeClass* type, trooppaths::Paths& paths,
                  const ra2yrproto::commands::ManeuverProbe& q,
                  ra2yrproto::commands::ManeuverProbe* r, RecoveryBudget* budget) {
    using namespace trooppaths;
    const auto& g = q.goal();
    const double radius = std::max(0.0, std::min(30.0, q.stop_cells())) * 256;
    const double limit = (q.max_cells() > 0 ? std::min(1024.0,q.max_cells()) : 1024.0)*256;
    if (g.x()<0 || g.y()<0 || g.x()>=Width*256 || g.y()>=Width*256) return;
    int start=(u->Location.Y/256)*Width+u->Location.X/256;
    if (u->OnBridge) start+=Cells;
    const Point a{double(u->Location.X),double(u->Location.Y),start};
    const Point goal{double(g.x()),double(g.y()),(g.y()/256)*Width+g.x()/256};
    auto finish=[&](double length,const Point& waypoint) {
        r->set_reachable(true); r->set_distance_cells(length/256);
        r->mutable_waypoint()->set_x(int(waypoint.x));
        r->mutable_waypoint()->set_y(int(waypoint.y));
    };
    if (g.z()<0) {
        if (q.stop_cells()==0 && q.max_cells()>0 && q.max_cells()<=3 &&
            g.x()%256==128 && g.y()%256==128 && distance(a,goal)<=limit &&
            gate_edge(u,paths,start,goal.node,0u-unsigned(g.z()),
                      g.x()/256-u->Location.X/256,g.y()/256-u->Location.Y/256))
            finish(distance(a,goal),goal);
        return;
    }
    if (air(type)) {
        using Usable=bool (__thiscall*)(MapClass*,const CellStruct*,bool);
        const CellStruct c{short(g.x()/256),short(g.y()/256)};
        if (reinterpret_cast<Usable>(0x578460)(MapClass::Instance,&c,true) && distance(a,goal)<=limit)
            finish(distance(a,goal),goal);
        return;
    }
    // Infantry can occupy a tree subcell; a real vehicle can occupy its own
    // factory exit or refinery dock. Let these checked occupants leave only their
    // current cell. Destinations, corners, height/bridge transitions and all
    // later edges still use the normal static clearance rules.
    using Kind=AbstractType (__thiscall*)(ObjectClass*);
    const bool occupiedStart=!paths.clear(start) &&
        (vt<Kind>(u,0x2C)(u)==AbstractType::Infantry || own_service_source(u,paths,start));
    if (!paths.clear(start) && !occupiedStart) return;
    auto acceptable=[&](const Point& p) {return distance(p,goal)<=radius+1e-6;};
    if (acceptable(a)) {finish(0,a);return;}
    // A straight route to either current deck or ground avoids a map search.
    for (int deck=0;deck<2;++deck) {
        Point end=goal;
        const double d=distance(a,goal);
        if(radius>0 && d>radius) {
            end.x=goal.x+(a.x-goal.x)*radius/d;
            end.y=goal.y+(a.y-goal.y)*radius/d;
            end.node=(int(end.y)/256)*Width+int(end.x)/256;
        }
        end.node+=deck*Cells;
        if (paths.clear(end.node) && paths.line(a,end) && distance(a,end)<=limit) {
            finish(distance(a,end),end);return;
        }
    }
    // A blocked exact endpoint (for example an immune tree) cannot be found
    // by flooding the whole reachable map. Reject only when NO clear ground
    // or bridge node satisfies the same finish predicate used by A* below.
    // Keep the special occupied starting cell and subcell straight leg above.
    // radius is in leptons; the existing exact-cell exception is radius < 1.
    bool endpoint = radius < 1 && start % Cells == goal.node;
    const double reach = radius + 1e-6;
    const int minX = std::max(0,int(std::floor((goal.x-reach)/256)));
    const int maxX = std::min(Width-1,int(std::floor((goal.x+reach)/256)));
    const int minY = std::max(0,int(std::floor((goal.y-reach)/256)));
    const int maxY = std::min(Width-1,int(std::floor((goal.y+reach)/256)));
    for (int y=minY;y<=maxY && !endpoint;++y) {
        for (int x=minX;x<=maxX && !endpoint;++x) {
            const int cell=y*Width+x;
            if (!acceptable(center(cell)) && !(radius<1 && cell==goal.node)) continue;
            endpoint=paths.clear(cell) || paths.clear(cell+Cells);
        }
    }
    if (!endpoint) return;
    if (budget) {
        if (budget->recovery && budget->searches>=4) { budget->deferred=true; return; }
        ++budget->searches;
    }
    using Item=std::pair<double,int>;
    std::priority_queue<Item,std::vector<Item>,std::greater<Item>> open;
    std::unordered_map<int,double> best;
    best[start]=0;open.push({std::max(0.0,distance(a,goal)-radius),start});
    int visits=0;
    while(!open.empty() && visits<32768) {
        const auto item=open.top();open.pop();
        const int node=item.second;
        const Point here=node==start?a:center(node);
        const double cost=best[node];
        if(item.first>cost+std::max(0.0,distance(here,goal)-radius)+1e-6) continue;
        ++visits;
        if(acceptable(here) || (radius<1 && node%Cells==goal.node)) {
            // Give the engine the reachable endpoint, not just the first
            // straight segment. Native Move owns the complete path around
            // cliffs/bridges/tunnels and keeps moving between Python decisions.
            // Stopping at each visibility corner made the army wait for the
            // (much slower) production/placement loop to issue its next leg.
            finish(cost,here);return;
        }
        auto offer=[&](int next,double step) {
            const double total=cost+step;
            if(total+std::max(0.0,distance(center(next),goal)-radius)>limit) return;
            auto old=best.find(next);
            if(old==best.end() || total<old->second) {
                best[next]=total;
                open.push({total+std::max(0.0,distance(center(next),goal)-radius),next});
            }
        };
        for(int d=0;d<8;++d) {int next;if(paths.safeStep(node,d,next,occupiedStart && node==start)) offer(next,distance(here,center(next)));}
        const auto* t=node<Cells?paths.tube(paths.cell(node)):nullptr;
        if(t && t->enter==paths.cell(node)->MapCoords && t->exit.X>=0 && t->exit.X<Width && t->exit.Y>=0 && t->exit.Y<Width) {
            const int dest=t->exit.Y*Width+t->exit.X;
            const int length=nxminer::tunnel_distance(t->enter.X,t->enter.Y,t->exit.X,t->exit.Y,t->faces,t->count);
            if(length!=nxminer::Unreachable && paths.clear(dest) && paths.tube(paths.cell(dest)))
                offer(dest,length*256.0/1000.0);
        }
    }
    r->set_search_exhausted(!open.empty());
}

inline void read_basic(const ra2yrproto::commands::ManeuverQuery& request,
                 ra2yrproto::commands::ManeuverQuery& result, RecoveryBudget* budget) {
    result.set_version(1);result.set_frame(Unsorted::CurrentFrame);
    if(!MapClass::Instance || !MapClass::Instance->Cells.Items) return;
    if(request.include_radiation()) {
        result.set_radiation_known(true);
        for(int i=0;i<RadSiteClass::Array->Count;++i) {
            const auto* site=RadSiteClass::Array->Items[i];
            if(!site || site->RadTimeLeft<=0 || site->RadLevel<=0 || site->Spread<=0)continue;
            auto* r=result.add_radiation_sites();
            r->set_pointer(unsigned(site));r->set_unique_id(site->UniqueID);
            r->set_x(int(site->BaseCell.X)*256+128);r->set_y(int(site->BaseCell.Y)*256+128);
            r->set_radius(site->Spread);r->set_level(site->RadLevel);r->set_frames_left(site->RadTimeLeft);
        }
    }
    auto live = [](unsigned pointer) -> TechnoClass* {
        auto* array = TechnoClass::Array.get();
        auto* object = array ? maneuverlive::find(array->Items, array->Count, pointer, "techno", int(Unsorted::CurrentFrame)) : nullptr;
        return living(object) ? object : nullptr;
    };
    auto trees = [](unsigned pointer) -> TerrainClass* {
        auto* array = TerrainClass::Array.get();
        auto* object = array ? maneuverlive::find(array->Items, array->Count, pointer, "terrain", int(Unsorted::CurrentFrame)) : nullptr;
        return living(object) && object->Type ? object : nullptr;
    };
    if(request.include_trees()) for(int i=0;i<TerrainClass::Array->Count;++i) {
        auto* t=TerrainClass::Array->Items[i];
        if(!living(t)||!t->Type) continue;
        if(request.include_trees()) {
            auto* r=result.add_trees();r->set_pointer(unsigned(t));r->set_unique_id(t->UniqueID);
            r->set_x(t->Location.X);r->set_y(t->Location.Y);r->set_immune(t->Type->Immune);
        }
    }
    using Key=std::pair<TechnoTypeClass*,HouseClass*>;
    std::map<Key,std::unique_ptr<trooppaths::Paths>> paths;
    int count=0;
    for(const auto& q:request.probes()) {
        if(++count>256) break;
        auto* r=result.add_probes();r->set_unit(q.unit());r->set_unique_id(q.unique_id());
        r->set_target(q.target());
        auto* u=live(q.unit());
        if(!u) continue;
        using Kind=AbstractType (__thiscall*)(ObjectClass*);
        using Type=TechnoTypeClass* (__thiscall*)(TechnoClass*);
        const auto kind=vt<Kind>(u,0x2C)(u);
        if(u->UniqueID!=q.unique_id() || unsigned(u->Owner)!=q.owner() ||
           (kind!=AbstractType::Unit && kind!=AbstractType::Infantry && kind!=AbstractType::Aircraft)) continue;
        auto* type=vt<Type>(u,0x84)(u);if(!type) continue;
        r->set_valid(true);
        if(q.target()) {
            ObjectClass* target=nullptr;
            auto* enemy=live(q.target());auto* tree=enemy?nullptr:trees(q.target());
            if(enemy) target=enemy;
            else if(tree) target=tree;
            if(target && target->UniqueID==q.target_id()) {
                // Native IsCrushable checks current deployment, protection,
                // alliances and the crusher's actual type. No game-state writes.
                if(kind==AbstractType::Unit && (type->Crusher || type->OmniCrusher) &&
                   enemy!=nullptr && vt<Kind>(target,0x2C)(target)==AbstractType::Infantry &&
                   !vt<bool (__thiscall*)(AbstractClass*)>(target,0x54)(target)) {
                    using Crush = bool (__thiscall*)(ObjectClass*,TechnoClass*);
                    r->set_can_crush(reinterpret_cast<Crush>(0x5F6CD0)(target,u));
                }
                using Select=int (__thiscall*)(TechnoClass*,AbstractClass*);
                using Get=WeaponStruct* (__thiscall*)(TechnoClass*,int);
                using Error=FireError (__thiscall*)(TechnoClass*,AbstractClass*,int,bool);
                using Close=bool (__thiscall*)(TechnoClass*,AbstractClass*,int);
                const int slot=vt<Select>(u,0x2E4)(u,target);
                if(slot>=0 && slot<TechnoTypeClass::MaxWeapons) {
                    const auto* w=vt<Get>(u,0x3F8)(u,slot);
                    if(w && w->WeaponType && w->WeaponType->Warhead) {
                        const auto err=vt<Error>(u,0x3C0)(u,target,slot,true);
                        bool allowed=err!=FireError::ILLEGAL && err!=FireError::CANT;
                        if(enemy!=nullptr) {
                            using Ally=bool (__thiscall*)(HouseClass*,const HouseClass*);
                            allowed=allowed && enemy->Owner &&
                                !reinterpret_cast<Ally>(0x4F9A50)(u->Owner,enemy->Owner);
                        } else allowed=allowed && w->WeaponType->Warhead->Wood && !tree->Type->Immune;
                        r->set_can_attack(allowed);
                        r->set_in_range(vt<Close>(u,0x3A8)(u,target,slot));
                        r->set_range_cells(w->WeaponType->Range/256.0);
                    }
                }
            }
        }
        if(q.has_goal()) {
            auto& p=paths[{type,u->Owner}];
            const int restricted=kind==AbstractType::Unit?int(static_cast<UnitClass*>(u)->Type->MovementRestrictedTo):-1;
            if(!p) p.reset(new trooppaths::Paths(type,u->Owner,restricted));
            auto* foot=static_cast<FootClass*>(u);
            int source=(u->Location.Y/256)*trooppaths::Width+u->Location.X/256;
            if(u->OnBridge)source+=trooppaths::Cells;
            if(auto* building=own_service_source(foot,*p,source); building && building->Owner==foot->Owner) {
                // Factories can have a 5x3 foundation: an actual product in
                // its central exit may need more than one interior step.
                // This path is private to this occupant; never cache it for
                // another unit or permit crossing a different building.
                trooppaths::Paths exit(type,u->Owner,restricted,building);
                route(foot,type,exit,q,r,budget);
            } else route(foot,type,*p,q,r,budget);
        }
    }
}
// Each primary callback keeps its four-search limit when examining conditionally supplied alternatives.
inline void read(const ra2yrproto::commands::ManeuverQuery& request,
                 ra2yrproto::commands::ManeuverQuery& result) {
    if (!request.initial_recovery_size()) {
        read_basic(request, result, nullptr);
        return;
    }
    RecoveryBudget budget;
    read_basic(request, result, &budget);
    if (!MapClass::Instance || !MapClass::Instance->Cells.Items ||
        request.include_trees() || request.include_radiation() ||
        request.probes_size()>24 || request.initial_recovery_size()>4) return;
    budget.recovery=true;
    int remaining=4;
    int previous=-1;
    for (const auto& group : request.initial_recovery()) {
        const auto index=group.primary_index();
        if (index>=static_cast<unsigned>(result.probes_size()) ||
            static_cast<int>(index)<=previous || !group.probes_size() ||
            group.probes_size()>2) return;
        if (group.probes_size()>remaining) break;
        previous=static_cast<int>(index);
        const auto& source=request.probes(index);
        const auto& observed=result.probes(index);
        if (!source.has_goal() || !observed.valid() || observed.reachable()) continue;
        ra2yrproto::commands::ManeuverQuery query, response;
        for (const auto& q : group.probes()) {
            if (q.unit()!=source.unit() || q.unique_id()!=source.unique_id() ||
                q.owner()!=source.owner() || q.target()!=source.target() ||
                q.target_id()!=source.target_id() || !q.has_goal() ||
                !(q.max_cells()>0 && q.max_cells()<=12 && q.stop_cells()>=0 && q.stop_cells()<=1)) return;
            query.add_probes()->CopyFrom(q);
        }
        remaining-=group.probes_size();
        budget.deferred=false;
        read_basic(query, response, &budget);
        if (budget.deferred) continue;
        if (response.probes_size()!=group.probes_size() || response.frame()!=result.frame()) continue;
        auto* saved=result.add_initial_recovery();
        saved->set_primary_index(index);
        saved->mutable_probes()->CopyFrom(response.probes());
    }
    // Preserve the complete first-pass allocation before considering a later group.
    int extra_targets=4;
    for (auto& saved : *result.mutable_initial_recovery()) {
        if (!extra_targets) break;
        const auto index=saved.primary_index();
        const auto& primary=request.probes(index);
        const ra2yrproto::commands::ManeuverInitialRecovery* proposed=nullptr;
        for (const auto& group : request.initial_recovery()) {
            if (group.primary_index()==index) { proposed=&group; break; }
        }
        if (!proposed || !proposed->following_size() || proposed->probes_size()!=2 ||
            proposed->following_size()>2 || proposed->following_size()>extra_targets) continue;
        bool failed=true;
        for (const auto& p : saved.probes()) if (!p.valid() || p.reachable()) failed=false;
        if (!failed) continue;
        ra2yrproto::commands::ManeuverQuery next, answer;
        for (const auto& q : proposed->following()) {
            if (q.unit()!=primary.unit() || q.unique_id()!=primary.unique_id() || q.owner()!=primary.owner() ||
                q.target()!=primary.target() || q.target_id()!=primary.target_id() || !q.has_goal() ||
                !(q.max_cells()>0 && q.max_cells()<=12 && q.stop_cells()>=0 && q.stop_cells()<=1)) break;
            next.add_probes()->CopyFrom(q);
        }
        if (next.probes_size()!=proposed->following_size()) continue;
        extra_targets-=next.probes_size();
        budget.deferred=false;
        read_basic(next,answer,&budget);
        if (budget.deferred || answer.probes_size()!=next.probes_size() || answer.frame()!=result.frame()) continue;
        saved.mutable_following()->CopyFrom(answer.probes());
    }
}
}
