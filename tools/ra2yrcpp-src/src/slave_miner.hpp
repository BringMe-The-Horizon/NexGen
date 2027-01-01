#pragma once
// The slave manager survives both Unit -> Building and Building -> Unit.
// Never edit ore, income, workers, ownership, health or construction queues.
#include <queue>
#include <tuple>
#include <unordered_map>
#include "primary_factory_paths.hpp"

namespace nxslave {
using nxminerctl::resource;
using nxminerctl::cellIndex;
constexpr int Width = nxprimary::Paths::Width, Cells = nxprimary::Paths::Cells;
constexpr int inf = nxminer::Unreachable;
struct Survey;
struct Order {
    SlaveManagerClass* manager = nullptr;
    HouseClass* owner = nullptr;
    int next = 0, seen = 0, issued = -1000, site = -1, target = -1, logged = -1000;
    unsigned body = 0, placingBody = 0;
    int placingTarget = -1, placingFrame = -1000;
    bool fresh = true, noLocalOre = false;
    std::shared_ptr<Survey> search;
};
// Slave managers can all report 0xffffffff as UniqueID. Their live object
// pointers remain distinct across simultaneous mines and both transformations.
static std::map<SlaveManagerClass*, Order> orders;
static int last = -1;

inline int pos(TechnoClass* u) { return cellIndex(u->Location.X/256,u->Location.Y/256); }
inline int preferred(int ore, int gems, int extra) {
    return gems != inf && (ore == inf || gems-ore <= extra) ? 2 : ore != inf ? 1 : 0;
}
struct Ore {
    int cell = -1, dist = inf;
};
struct Survey {
    Ore nearest[3];
    int digging = inf, closestWork = -1;
    using Pair=std::pair<int,int>;
    std::priority_queue<Pair,std::vector<Pair>,std::greater<Pair>> pending;
    std::unordered_map<int,int> best,parent;
    int origin=-1, extra=0;
    std::set<int> work;
};

// No map-wide flood in one simulation frame, even on a depleted island.
// Preserve the frontier across frames, never engine objects or navigation caches.
inline bool survey(Survey& result,nxprimary::Paths& paths,TechnoClass* u,BuildingClass* b,
                   const std::set<int>& digging,int extra,int& budget) {
    auto& pending=result.pending;
    auto& best=result.best;
    auto push = [&](int p,int cost,int from) {
        auto it = best.find(p);
        if (it!=best.end() && it->second<=cost) return;
        best[p]=cost;
        result.parent[p]=from;
        pending.emplace(cost,p);
    };
    if (result.origin<0) {
        result.origin=pos(u);
        result.work=digging;
        result.extra=extra;
        if (b) {
        for (int p:paths.perimeter(b)) {
            const int dx=p%Width-pos(u)%Width,dy=p/Width-pos(u)/Width;
            push(p, (dx<0 || dx>1) && (dy<0 || dy>1) ? 1414 : 1000,-1);
        }
    } else {
        const int p=pos(u);
        if(p>=0)push(p + (u->OnBridge ? Cells : 0),0,-1);
    }
    }
    while(!pending.empty()) {
        if(!budget)return false;
        --budget;
        auto [d,p]=pending.top();pending.pop();
        if(best[p]!=d)continue;
        const int cutoff=result.nearest[1].dist;
        if (digging.empty() && cutoff!=inf && d>cutoff+extra)break;
        if(p<Cells) {
            const int kind=resource(p);
            if(kind && result.nearest[kind].dist==inf)result.nearest[kind]={p,d};
            if(!digging.empty()) {
                if(digging.count(p)) {
                    result.digging=d;result.closestWork=p;
                    break;
                }
            } else if(kind==2)break; // All strictly shorter routes already examined.
        }
        const int i=p%Cells, x=i%Width, y=i/Width;
        for(int k=0;k<8;++k) {
            const int n=cellIndex(x+nxminer::StepX[k],y+nxminer::StepY[k]);
            int dest=-1;
            if(n>=0 && paths.step(p,n,k,dest))push(dest,d+nxminer::StepCost[k],p);
        }
        auto* here=paths.cell(i);
        auto* t=here && p<Cells ? paths.tube(here) : nullptr;
        if(t && t->enter==here->MapCoords && nxminer::tunnel_mouth_allows(t->facing,t->facing)) {
            const int n=cellIndex(t->exit.X,t->exit.Y);
            const int cost=nxminer::tunnel_distance(x,y,t->exit.X,t->exit.Y,t->faces,t->count);
            if(n>=0 && cost!=inf && paths.clear(n) && paths.tube(paths.cell(n)))push(n,d+cost,p);
        }
    }
    return true;
}

inline bool room(nxprimary::Paths& paths,int p) {
    if(p<0 || p>=Cells || p%Width==Width-1)return false;
    for(int offset:{0,1,Width,Width+1}) {
        if(!paths.clear(p+offset))return false;
        auto* c=paths.cell(p+offset);
        if(c->TubeIndex>=0 || c->ContainsBridge() || c->Level!=paths.cell(p)->Level)return false;
    }
    return true;
}
inline int siteFor(nxprimary::Paths& paths,const Survey& result,int target) {
    // A mine beside the ore leaves the harvestable tile exposed. Stay on
    // the reachable side of terrain and avoid occupying other buildings.
    int best=-1, penalty=inf;
    int p=target;
    for(int k=0;p>=0 && k<=3;++k,p=result.parent.at(p)) {
        if(!room(paths,p))continue;
        int dx=target%Width-p%Width,dy=target/Width-p/Width;
        if(dx>=0 && dx<2 && dy>=0 && dy<2)continue;
        int cost=10*k;
        for(int off:{0,1,Width,Width+1})if(resource(p+off))cost+=6;
        if(cost<penalty) {best=p;penalty=cost;}
    }
    return best;
}
// The final approach to a reachable ore tile can run up a slope or
// between buildings, with no space for a 2x2 foundation on that line.
// Try the other reachable sides of the SAME tile, only if the original
// drive path has no site. Identical three-step range and ore penalty.
inline int sideSite(nxprimary::Paths& paths,const Survey& result,int target) {
    using Rank=std::tuple<int,int,int>;
    Rank best{inf,inf,-1};
    std::queue<std::pair<int,int>> q;
    std::set<int> seen{target};
    q.emplace(target,0);
    while(!q.empty()) {
        const auto [p,k]=q.front();q.pop();
        int dx=target%Width-p%Width,dy=target/Width-p/Width;
        if((dx<0 || dx>=2 || dy<0 || dy>=2) && room(paths,p)) {
            int cost=10*k;
            for(int offset:{0,1,Width,Width+1})if(resource(p+offset))cost+=6;
            auto it=result.best.find(p);
            best=std::min(best,Rank{cost,it==result.best.end()?inf:it->second,p});
        }
        if(k==3)continue;
        for(int dir=0;dir<8;++dir) {
            int n=cellIndex(p%Width+nxminer::StepX[dir],p/Width+nxminer::StepY[dir]);
            int out=-1,back=-1;
            if(n<0 || seen.count(n) || !paths.step(p,n,dir,out) || out!=n ||
               !paths.step(n,p,(dir+4)%8,back) || back!=p)continue;
            seen.insert(n);
            q.emplace(n,k+1);
        }
    }
    return std::get<2>(best);
}
inline bool move(TechnoClass* u,BuildingClass* b,int p) {
    NxEventClass e{};
    e.HouseIndex=static_cast<int8_t>(u->Owner->ArrayIndex);
    if(b) {
        auto* type=b->Type->UndeploysInto;
        if(!type || !nxminerctl::slaveTypes.has(type->ID) || !b->Type->Unsellable || !b->SlaveManager)return false;
        auto* dest=nxminerctl::cell(p);
        if(!dest)return false;
        auto* previous=b->Focus;
        e.Type=30;
        game_TargetCtor(&e.Data.Archive.Whom,b);
        e.Data.Archive.Target.m_ID=p%Width+1000*(p/Width);
        e.Data.Archive.Target.m_RTTI=11;
        game_EventExecute(&e);
        if(b->Focus!=dest){b->Focus=previous;return false;}
        // YAREFN is unsellable and has the verified SMIN transformation.
        // A bare Move strands the workers. Use the archived undeploy branch.
        auto uid=b->UniqueID;
        game_RequestSellBuilding(b,1);
        if(nx_live_building(unsigned(b))!=b || b->UniqueID!=uid)return true;
        if(b->CurrentMission==Mission::Selling || b->QueuedMission==Mission::Selling)return true;
        b->Focus=previous;
        return false;
    }
    e.Type=4;
    game_TargetCtor(&e.Data.Mega.Whom,u);
    e.Data.Mega.Mission=2;
    e.Data.Mega.Destination.m_ID=p%Width+1000*(p/Width);
    e.Data.Mega.Destination.m_RTTI=11;
    e.Data.Mega.Follow.m_ID=e.Data.Mega.Whom.m_ID;
    game_EventExecute(&e);
    return true;
}
// The stock class also scans for a different deposit when a building
// has no local harvest and again after it turns into a vehicle. Keep its
// short-range worker dispatch and placement around OUR chosen deposit.
inline DWORD longScan(SlaveManagerClass* m, bool mobile, DWORD& cell) {
    if (!g_ai_disabled || !nxminerctl::active || !nxminerctl::aiEnabled) return 0U;
    auto* u = m ? m->Owner : nullptr;
    if (!u || !u->Owner || u->SlaveManager!=m || u->MindControlledBy ||
        !nxsellctl::ai(u->Owner) || nxminerctl::humanMinerOwner(u->Owner) || !nxrunfire::living(u)) return 0U;
    auto kind=nxprimary::kind(u);
    auto* b=kind==AbstractType::Building ? static_cast<BuildingClass*>(u) : nullptr;
    auto* v=kind==AbstractType::Unit ? static_cast<UnitClass*>(u) : nullptr;
    const int f=nxminerctl::frame();
    if (!mobile) {
        if (!b || !b->Type || !b->Type->UndeploysInto || !b->Type->Unsellable ||
            !nxminerctl::slaveTypes.has(b->Type->UndeploysInto->ID)) return 0U;
        auto& o=orders[m];
        if (o.manager!=m || o.owner!=u->Owner || f-o.seen>300 || f<o.seen) o={m,u->Owner};
        o.seen=f;
        if (!o.noLocalOre && nxminerctl::tracePaths)
            nxlog("NSLAVE claim f=%d manager=%u body=%u b=1",f,unsigned(m),u->UniqueID);
        o.noLocalOre=true;
        // Continue through worker updates. No new focus or pack command.
        return 0x6B01FCU;
    }
    if (!v || !v->Type || !v->Type->DeploysInto ||
        !nxminerctl::slaveTypes.has(v->Type->ID)) return 0U;
    auto it=orders.find(m);
    auto* o=it==orders.end()?nullptr:&it->second;
    if (o && o->owner==u->Owner && f>=o->seen && f-o->seen<=300 &&
        o->target>=0 && resource(o->target)) {
        const int goal=o->target;
        o->placingBody=u->UniqueID;
        o->placingTarget=goal;
        o->placingFrame=f;
        if (nxminerctl::tracePaths)
            nxlog("NSLAVE ready f=%d manager=%u body=%u b=0 target=%d,%d drive=%d",
                  f,unsigned(m),u->UniqueID,goal%Width,goal/Width,int(v->Destination!=nullptr));
        if (v->Destination) {
            // Retain the already dispatched route. Travelling will unfold
            // when the driver reaches its destination.
            m->State=SlaveManagerStatus::Travelling;
            m->LastScanFrame=inf;
            return 0x6B0231U;
        }
        // Input to the engine's local deployment-position search (CellStruct).
        cell=unsigned(goal%Width)|(unsigned(goal/Width)<<16);
        return 0x6AFE3DU;
    }
    // Stay in the scan state while the budgeted road search is in progress.
    return 0x6B0231U;
}

inline void tick() {
    if(!g_ai_disabled || !nxminerctl::active)return;
    const int f=nxminerctl::frame();
    if(f<last)orders.clear();
    last=f;
    auto* managers=SlaveManagerClass::Array.get();
    if(!managers)return;
    int budget=384;
    // Rotate the first manager so one remote island cannot starve another.
    for(int offset=0;offset<managers->Count;++offset) {
        const int i=(offset+f)%managers->Count;
        auto* mgr=managers->Items[i];
        auto* u=mgr ? mgr->Owner : nullptr;
        if(!u || !nxrunfire::living(u) || u->SlaveManager!=mgr || u->MindControlledBy ||
           !(nxminerctl::humanMinerOwner(u->Owner) ? nxminerctl::playerEnabled :
             nxminerctl::aiEnabled && !u->Owner->IsHumanPlayer))continue;
        auto* b=nxprimary::kind(u)==AbstractType::Building ? static_cast<BuildingClass*>(u) : nullptr;
        auto* v=nxprimary::kind(u)==AbstractType::Unit ? static_cast<UnitClass*>(u) : nullptr;
        if(b ? (!b->Type || !b->Type->UndeploysInto || !nxminerctl::slaveTypes.has(b->Type->UndeploysInto->ID))
             : (!v || !v->Type || !nxminerctl::slaveTypes.has(v->Type->ID) || !v->Type->DeploysInto ||
                !nxminerctl::departReady(v) || nxminerctl::insideFactory(v)))continue;
        auto& order=orders[mgr];
        if(order.manager!=mgr || order.owner!=u->Owner || f-order.seen>300)order={mgr,u->Owner};
        order.seen=f;
        if(order.body!=u->UniqueID) {
            order.body=u->UniqueID;
            order.fresh=order.site<0;
            if(v)order.noLocalOre=false;
            order.search.reset();
            order.next=f+3;
        }
        if(f<order.next || u->CurrentMission==Mission::Selling || u->CurrentMission==Mission::Construction ||
           u->QueuedMission==Mission::Selling || u->QueuedMission==Mission::Construction)continue;
        if(!budget)continue;
        order.next=f+(b?24:15);
        std::set<int> digging;
        bool inCycle=false;
        for(int j=0;j<mgr->SlaveNodes.Count;++j) {
            auto* n=mgr->SlaveNodes.Items[j];
            if(!n || !n->Slave || !nxrunfire::living(n->Slave))continue;
            const auto& cargo=n->Slave->Tiberium;
            if(n->State==SlaveControlStatus::Harvesting ||
               n->State==SlaveControlStatus::MovingToTiberium ||
               (n->State==SlaveControlStatus::BringingItBack &&
                cargo.Tiberium1+cargo.Tiberium2+cargo.Tiberium3+cargo.Tiberium4>0))
                inCycle=true;
            if(n->State!=SlaveControlStatus::Harvesting)continue;
            int p=pos(n->Slave);
            if(resource(p))digging.insert(p);
        }
        if(nxminerctl::tracePaths && f-order.logged>=120) {
            nxlog("NSLAVE state f=%d manager=%u body=%u b=%d state=%d mission=%d cell=%d,%d workers=%d digging=%d",
                f,unsigned(mgr),u->UniqueID,int(!!b),int(mgr->State),int(u->CurrentMission),
                pos(u)%Width,pos(u)/Width,mgr->SlaveNodes.Count,int(digging.size()));
            order.logged=f;
        }
        if(v && order.site>=0 && f-order.issued<450 && resource(order.target)) {
            if(pos(u)==order.site || v->Destination)continue;
        }
        if(b && (f-order.issued<240 || (digging.empty() && !order.fresh && !order.noLocalOre)))continue;
        // A local scan can miss while a worker clears the last unit of
        // one tile. Finish this trip before treating the field as empty.
        // Live digging cells still use the configured road distance.
        if(b && !order.fresh && order.noLocalOre && digging.empty() && inCycle &&
           nxsellctl::ai(u->Owner) && !nxminerctl::humanMinerOwner(u->Owner)) {
            if(nxminerctl::tracePaths && order.logged==f)
                nxlog("NSLAVE inTransit f=%d manager=%u body=%u",f,unsigned(mgr),u->UniqueID);
            continue;
        }
        if(v && (v->Deploying || v->Undeploying || mgr->State==SlaveManagerStatus::Deploying))continue;
        // A successful Deploy enters Working before the temporary vehicle
        // is replaced by the building. A Move in that gap cancels the
        // transformation. Failed attempts return to Scanning as usual.
        if(v && mgr->State==SlaveManagerStatus::Working &&
           nxsellctl::ai(u->Owner) && !nxminerctl::humanMinerOwner(u->Owner)) {
            if(nxminerctl::tracePaths)
                nxlog("NSLAVE unfolding f=%d manager=%u body=%u cell=%d,%d",f,unsigned(mgr),
                      u->UniqueID,pos(u)%Width,pos(u)/Width);
            continue;
        }
        if(v && nxminerctl::humanMinerOwner(u->Owner) && v->Destination)continue;
        // Choose ore for a newly available mine. Once any slave is working,
        // only the nearest actively harvested tile can trigger another move.
        const bool working=b && !digging.empty();
        if(!working)digging.clear();
        const int extra=nxminerctl::slaveGemExtra;
        auto& job=order.search;
        if(!job || job->work!=digging || job->extra!=extra || job->origin!=pos(u))
            job=std::make_shared<Survey>();
        nxprimary::Paths paths(u->Owner,working,false);
        if(!survey(*job,paths,u,b,digging,extra,budget)){
            if(nxminerctl::tracePaths && order.logged==f)
                nxlog("NSLAVE search f=%d body=%u origin=%d visited=%u left=%u",f,u->UniqueID,job->origin,
                      unsigned(job->best.size()),unsigned(job->pending.size()));
            order.next=f+1;
            continue;
        }
        auto result=std::move(*job);
        job.reset();
        order.fresh=false;
        const auto ore=result.nearest[1], gems=result.nearest[2];
        const int kind=working ? resource(result.closestWork) : preferred(ore.dist,gems.dist,extra);
        if(nxminerctl::tracePaths && (order.logged==f || order.noLocalOre))
            nxlog("NSLAVE survey f=%d body=%u ore=%d gems=%d work=%d kind=%d nearMiss=%d",
                  f,u->UniqueID,ore.dist,gems.dist,result.digging,kind,int(order.noLocalOre));
        if(!kind || (working && (result.digging==inf || result.digging<nxminerctl::slaveRedeploy)))continue;
        const int approach=kind==2 ? gems.dist : ore.dist;
        if(b && !working && ((kind!=2 && !order.noLocalOre) || approach<nxminerctl::slaveRedeploy))continue;
        const int target=working ? result.closestWork : result.nearest[kind].cell;
        if(target<0 || resource(target)!=kind)continue;
        // A short footpath can pass a cell a tracked mine cannot cross.
        // Verify that the vehicle can reach the chosen side before packing.
        std::unique_ptr<nxprimary::Paths> track;
        if(working)track.reset(new nxprimary::Paths(u->Owner,false,false));
        auto& drive=working ? *track : paths;
        int site=siteFor(drive,result,target);
        if(site<0 && !working && nxsellctl::ai(u->Owner) && !nxminerctl::humanMinerOwner(u->Owner)) {
            site=sideSite(drive,result,target);
            if(nxminerctl::tracePaths && site>=0)
                nxlog("NSLAVE side f=%d body=%u target=%d,%d site=%d,%d",f,u->UniqueID,
                    target%Width,target/Width,site%Width,site/Width);
        }
        if(nxminerctl::tracePaths && site<0 && (order.logged==f || order.noLocalOre))
            nxlog("NSLAVE blocked f=%d body=%u target=%d,%d reached=%u",
                  f,u->UniqueID,target%Width,target/Width,unsigned(result.best.size()));
        // A placement offset need not be the original approach cell. A
        // new Move on the arrival frame resets the deployment state before
        // the manager can unfold. Survey as usual, preserving only a live
        // attempt at the selected ore for this vehicle and controller.
        if(v && order.placingBody==u->UniqueID && mgr->State==SlaveManagerStatus::Travelling &&
           order.placingTarget>=0 && f-order.placingFrame<450 &&
           resource(order.placingTarget) && nxsellctl::ai(u->Owner) && !nxminerctl::humanMinerOwner(u->Owner)) {
            if(nxminerctl::tracePaths && !v->Destination)
                nxlog("NSLAVE arrived f=%d body=%u goal=%d,%d distance=%d",f,u->UniqueID,
                      order.placingTarget%Width,order.placingTarget/Width,approach);
            continue;
        }
        if(v && !nxminerctl::humanMinerOwner(u->Owner) && (approach<nxminerctl::slaveRedeploy || site<0 || site==pos(u)))
            order.target=target;
        if(site<0 || site==pos(u))continue;
        // The travelling body has no digging nodes. Use the same path-cost
        // boundary as the deployed mine to recognize arrival at the chosen
        // resource. The slave manager can shift a few subcells to unfold.
        // Reissuing Move here cancels that handoff, even after a native
        // relocation that did not originate in this controller.
        if(v && !nxminerctl::humanMinerOwner(u->Owner) && approach<nxminerctl::slaveRedeploy) {
            if(nxminerctl::tracePaths && order.logged==f)
                nxlog("NSLAVE handoff f=%d body=%u state=%d mission=%d d=%d target=%d,%d site=%d,%d",
                      f,u->UniqueID,int(mgr->State),int(u->CurrentMission),approach,
                      target%Width,target/Width,site%Width,site/Width);
            continue;
        }
        if(working) {
            bool valid=true;
            int gap=0;
            for(int q=target;q>=0;) {
                int prev=result.parent.at(q);
                if(prev<0)break;
                int dx=q%Width-prev%Width,dy=(q%Cells)/Width-(prev%Cells)/Width;
                if(q!=site)gap+=dx && dy ? 1414 : 1000;
                if(prev==site && gap>=result.digging){valid=false;break;}
                if(abs(dx)>1 || abs(dy)>1){valid=false;break;}
                int dir=0,dest=-1;
                while(dir<8 && (nxminer::StepX[dir]!=dx || nxminer::StepY[dir]!=dy))++dir;
                if(dir==8 || !drive.step(prev,q%Cells,dir,dest) || dest!=q){valid=false;break;}
                q=prev;
            }
            if(!valid)continue;
        }
        if(v && v->Destination) {
            auto* dest=nxminerctl::cell(site);
            if(dest && v->Destination==dest)continue;
        }
        const unsigned uid=u->UniqueID;
        const bool accepted=move(u,b,site);
        if(nxminerctl::tracePaths)
            nxlog("NSLAVE order f=%d manager=%u body=%u b=%d ore=%d gems=%d work=%d kind=%d target=%d,%d site=%d,%d accepted=%d",
                  f,unsigned(mgr),uid,int(!!b),ore.dist,gems.dist,result.digging,kind,
                  target%Width,target/Width,site%Width,site/Width,int(accepted));
        if(!accepted){order.next=f+120;continue;}
        order.site=site;order.target=target;order.issued=f;
        order.noLocalOre=false;
        order.placingTarget=-1;
        if (b && mgr->Owner==b && nxsellctl::ai(order.owner) && !nxminerctl::humanMinerOwner(order.owner)) {
            mgr->State=SlaveManagerStatus::PackingUp;
            mgr->LastScanFrame=inf;
        }
    }
    if(f%120==0)for(auto it=orders.begin();it!=orders.end();) {
        if(f-it->second.seen>300)it=orders.erase(it);else ++it;
    }
}
}

