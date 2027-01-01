#include "mutation_origins.hpp"
// Included inside nxsuper. Coordinates are actual superweapon activation cells.
struct MutationInput {
    std::set<int> brutes;
    std::map<int,CoordStruct> infantry;
};
struct Mutation {
    unsigned serial;
    int frame;
    HouseClass* owner;
    CellStruct cell;
    double range;
    MutationInput before;
    std::map<int,unsigned> products;
    MutationOrigins origins;
};
static std::vector<Mutation> mutations;
struct MutationClick { int frame; CellStruct cell; MutationInput before; };
static std::map<unsigned,MutationClick> pendingMutationClicks;
static std::map<HouseClass*,unsigned> answeredMutations;
static unsigned mutationSerial=0;
static int eventTail=-1;

inline bool isBrute(InfantryClass* u) { return u && u->Type && !strcmp(u->Type->ID,"BRUTE"); }
inline double mutationRange() {
    auto* r=RulesClass::Instance.get();
    return r->MutateExplosion && r->MutateExplosionWarhead ? double(r->MutateExplosionWarhead->CellSpread) : 1.5;
}
inline MutationInput mutationInput(HouseClass* owner,CellStruct cell) {
    MutationInput result;
    if(!nx_tactical_managed(owner))return result;
    const double range=mutationRange();
    for(auto* u:*InfantryClass::Array) {
        if(isBrute(u))result.brutes.insert(u->UniqueID);
        if(live(u) && dist(cell.X+.5,cell.Y+.5,u)<=range+1)
            result.infantry.emplace(u->UniqueID,u->Location);
    }
    return result;
}
inline void recordMutation(SuperClass* s,CellStruct cell,MutationInput before) {
    mutations.push_back({++mutationSerial,now(),s->Owner,cell,mutationRange(),std::move(before),{},{}});
    nxlog("GENETIC activation f=%d h=%d serial=%u cell=%d,%d",now(),index(s->Owner),mutationSerial,cell.X,cell.Y);
}
inline bool observeMutations() {
    bool changed=false;
    const auto& list=EventClass::DoList.get();
    if(eventTail<0)eventTail=list.Head;
    for(int n=0;eventTail!=list.Tail && n<0x4000;++n,eventTail=(eventTail+1)&0x3fff) {
        const auto& event=list.List[eventTail];
        if(event.Type!=EventType::SPECIAL_PLACE || event.HouseIndex<0)continue;
        auto* houses=HouseClass::Array.get();
        if(event.HouseIndex>=houses->Count)continue;
        auto* house=houses->Items[int(event.HouseIndex)];
        const auto& data=event.Data.SpecialPlace;
        if(!house || data.ID<0 || data.ID>=house->Supers.Count)continue;
        auto* sw=house->Supers.Items[data.ID];
        if(kind(sw)==Genetic)pendingMutationClicks[sw->UniqueID]={
            int(event.Frame),data.Location,mutationInput(sw->Owner,data.Location)};
    }
    for(auto* sw:*SuperClass::Array) {
        if(kind(sw)!=Genetic)continue;
        auto found=pendingMutationClicks.find(sw->UniqueID);
        if(found==pendingMutationClicks.end())continue;
        auto& click=found->second;
        if(now()-click.frame>30){pendingMutationClicks.erase(found);continue;}
        if(!sw->IsCharged && charged[sw->UniqueID] && now()>=click.frame) {
            recordMutation(sw,click.cell,std::move(click.before));
            pendingMutationClicks.erase(found);
        }
    }
    mutations.erase(std::remove_if(mutations.begin(),mutations.end(),[](const Mutation& m){return now()-m.frame>300;}),mutations.end());
    for(auto& m:mutations) {
        if(now()-m.frame>150 || m.products.size()>=m.before.infantry.size())continue;
        std::set<int> survivors;
        for(auto* u:*InfantryClass::Array) {
            if(live(u))survivors.insert(u->UniqueID);
            else if(isBrute(u))m.before.brutes.insert(u->UniqueID); // including paid, undelivered infantry
        }
        for(auto* u:*InfantryClass::Array) {
            if(!isBrute(u) || !live(u) || u->Owner!=m.owner || m.before.brutes.count(u->UniqueID) ||
                    m.products.count(u->UniqueID) || dist(m.cell.X+.5,m.cell.Y+.5,u)>m.range+1)continue;
            std::vector<std::pair<double,int>> candidates;
            for(const auto& it:m.before.infantry) {
                if(survivors.count(it.first))continue;
                const double d=std::hypot(u->Location.X-it.second.X,u->Location.Y-it.second.Y);
                if(d<1.5*256)candidates.emplace_back(d,it.first);
            }
            std::sort(candidates.begin(),candidates.end());
            std::vector<int> sources;
            for(const auto& candidate:candidates)sources.push_back(candidate.second);
            if(m.origins.bind(u->UniqueID,std::move(sources))) {
                m.products.emplace(u->UniqueID,unsigned(u));
                changed=true;
            }
        }
    }
    return changed;
}
inline void geneticFire(SuperClass* sw) {
    const bool enemyDevice=std::any_of(BuildingClass::Array->begin(),BuildingClass::Array->end(),[&](BuildingClass* b) {
        return live(b) && enemy(sw->Owner,b->Owner) && b->Type->HasSuperWeapon(sw->Type->ArrayIndex);
    });
    if(enemyDevice) {
        for(auto it=mutations.rbegin();it!=mutations.rend();++it) {
            if(now()-it->frame>15 || it->serial<=answeredMutations[sw->Owner] || !enemy(sw->Owner,it->owner))continue;
            const auto serial=it->serial;const auto point=it->cell;
            if(fire(sw,point))answeredMutations[sw->Owner]=serial;
            break;
        }
        return;
    }
    int bruteCost=0;
    for(auto* t:*InfantryTypeClass::Array)if(!strcmp(t->ID,"BRUTE")){bruteCost=t->Cost;break;}
    const double range=mutationRange();
    const int reach=int(std::ceil(range));
    std::map<std::pair<int,int>,double> scores;
    std::set<HouseClass*> vats;
    for(auto* b:*BuildingClass::Array)if(live(b) && b->Type->Cloning)vats.insert(b->Owner);
    for(auto* u:*InfantryClass::Array) {
        if(!live(u) || u->IronCurtainTimer.GetTimeLeft()>0)continue;
        bool hostile=enemy(sw->Owner,u->Owner);
        if(!hostile && !allied(sw->Owner,u->Owner))continue;
        const double loss=u->Type->Cost*(vats.count(u->Owner) ? .5 : 1.);
        const double weight=(hostile ? loss : -loss)+bruteCost*.5;
        int cx=u->Location.X/256,cy=u->Location.Y/256;
        for(int x=cx-reach;x<=cx+reach;++x)for(int y=cy-reach;y<=cy+reach;++y)
            if(dist(x+.5,y+.5,u)<=range)scores[{x,y}]+=weight;
    }
    // An empty valid cell also competes at zero gain when every occupied
    // location costs more than it returns.
    CellStruct best{-1,-1};double high=-1.e20;
    for(const auto& value:scores) {
        CellStruct p{short(value.first.first),short(value.first.second)};
        if(value.second>high && MapClass::Instance->TryGetCellAt(p)){best=p;high=value.second;}
    }
    if(high<0) {
        for(auto* b:*BuildingClass::Array)if(live(b) && b->Owner==sw->Owner) {
            int cx=b->Location.X/256,cy=b->Location.Y/256;
            for(int r=0;r<=32 && high<0;++r)for(int x=cx-r;x<=cx+r && high<0;++x)
                for(int y=cy-r;y<=cy+r && high<0;++y) {
                    CellStruct p{short(x),short(y)};
                    if(!scores.count({x,y}) && MapClass::Instance->TryGetCellAt(p)){best=p;high=0;}
                }
            if(high==0)break;
        }
    }
    if(best.X>=0)fire(sw,best);
}
