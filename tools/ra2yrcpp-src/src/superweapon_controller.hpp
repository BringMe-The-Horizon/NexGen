#pragma once
// Included after the native sell/movement controllers. Never call YRpp JMP_THIS
// wrappers from MinGW. All mutations below run on the simulation thread.
#include <SuperClass.h>
#include <WeaponTypeClass.h>
#include <BulletClass.h>
#include <sstream>

namespace nxsuper {
enum Kind { Disabled=0, Nuke=1, Storm=2, Iron=3, Para=4, Dominator=5, Recon=6, Shield=7, Genetic=8, Chrono=9 };
struct Hazard { unsigned id=0; HouseClass* owner=nullptr; int kind=0,x=0,y=0,until=0; double radius=0; };
struct IronTask { int stage=0,until=0,x=0,y=0; };
static bool enabled=false;
static int lastFrame=-1,configFrame=-10000,actionFrame=-10000;
static FILETIME stamp{};
static bool stamped=false;
static std::map<std::string,std::string> groups;
static std::set<std::string> protection;
static std::map<unsigned,bool> charged;
static std::map<HouseClass*,IronTask> tasks;
static std::vector<Hazard> hazards;
static int ironMinimum=1800;
static unsigned hazardId=0;
static HANDLE mapping=nullptr;
struct Shared { volatile LONG sequence; unsigned version,pid,length; char json[262144-16]; };
static Shared* shared=nullptr;

inline int now() { return int(Unsorted::CurrentFrame); }
inline int index(HouseClass* h) {
    auto* a=HouseClass::Array.get();
    for(int i=0;a && i<a->Count;++i)if(a->Items[i]==h)return i;
    return -1;
}
inline bool allied(HouseClass* a,HouseClass* b) {
    if(!a || !b)return false;
    if(a==b)return true;
    using Fn=bool(__thiscall*)(HouseClass*,HouseClass*);
    return reinterpret_cast<Fn>(0x4F9A50)(a,b);
}
inline bool enemy(HouseClass* a,HouseClass* b) {
    return a && b && b->Type && !b->Type->MultiplayPassive && !b->Defeated && !allied(a,b);
}
inline TechnoTypeClass* type(TechnoClass* u) {
    using Fn=TechnoTypeClass*(__thiscall*)(TechnoClass*);
    return u ? reinterpret_cast<Fn>((*reinterpret_cast<void***>(u))[0x84/4])(u) : nullptr;
}
inline bool live(TechnoClass* u) { return u && u->Owner && u->IsAlive && u->Health>0 && !u->InLimbo && u->IsOnMap; }
inline bool ironCombatVehicle(TechnoClass* u) {
    if (nxprimary::kind(u) != AbstractType::Unit) return false;
    const auto* t = static_cast<UnitTypeClass*>(type(u));
    if (!t || t->Organic || t->Harvester || t->Enslaves || t->BalloonHover ||
        (t->DeploysInto && t->DeploysInto->ConstructionYard) || u->IronCurtainTimer.GetTimeLeft() > 0) return false;

    // Siege choppers remain UnitClass while flying above the ground-cell stencil.
    using InAir = bool (__thiscall*)(AbstractClass*);
    if (nxsellctl::vt<InAir>(u, 0x54)(u)) return false;

    // Armed Rhinos can have HasPrimary cleared. Read the vehicle's live primary slot.
    using GetWeapon = WeaponStruct* (__thiscall*)(TechnoClass*, int);
    const auto* primary = nxsellctl::vt<GetWeapon>(u, 0x3F8)(u, 0);
    return primary && primary->WeaponType;
}
inline double dist(double x,double y,TechnoClass* u) { return std::hypot(x-u->Location.X/256.,y-u->Location.Y/256.); }
inline bool ironCovers(int x,int y,TechnoClass* u) {
    // Vanilla Launch(Type=IronCurtain) walks exactly the 3x3 cell stencil at
    // 0xB0C038..0xB0C05C. Range=1.4 is the sidebar indicator, not a circle test.
    const int ux=u->Location.X/256,uy=u->Location.Y/256;
    int w=1,h=1;
    if(nxprimary::kind(u)==AbstractType::Building) {auto* b=static_cast<BuildingClass*>(u);w=game_GetFW(b->Type);h=game_GetFH(b->Type,false);}
    return ux<=x+1 && ux+w-1>=x-1 && uy<=y+1 && uy+h-1>=y-1;
}
inline int kind(SuperClass* s) {
    if(!s || !s->Type)return Disabled;
    auto found=groups.find(s->Type->ID);
    if(found==groups.end())return Disabled;
    const auto& g=found->second;
    if(g=="MajorSP")return s->Type->Type==SuperWeaponType::LightningStorm ? Storm : Nuke;
    if(g=="IroCurtainSP")return Iron;
    if(g=="ChronoSphereSP" && s->Type->Type==SuperWeaponType::ChronoSphere)return Chrono;
    if(g=="ParaSP")return Para;
    if(g=="PsychicDominatorSP")return Dominator;
    if(g=="SpyPlaneSP")return Recon;
    if(g=="ForceShieldSP")return Shield;
    if(g=="GeneticConverterSP")return Genetic;
    return Disabled;
}
inline void readConfig() {
    if(now()>=configFrame && now()-configFrame<60)return;
    configFrame=now();
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if(!GetFileAttributesExA(".\\SuperWeapons.ini",GetFileExInfoStandard,&attr))return;
    if(stamped && CompareFileTime(&stamp,&attr.ftLastWriteTime)==0)return;
    char text[16384]{};
    GetPrivateProfileStringA("Settings","Enabled","no",text,32,".\\SuperWeapons.ini");
    enabled=!_stricmp(text,"yes") || !_stricmp(text,"true") || !strcmp(text,"1");
    ironMinimum=GetPrivateProfileIntA("Settings","IronMinimumValue",1800,".\\SuperWeapons.ini");
    std::map<std::string,std::string> next;
    GetPrivateProfileSectionA("Groups",text,sizeof(text),".\\SuperWeapons.ini");
    for(char* p=text;*p;p+=strlen(p)+1) { std::string row(p);auto eq=row.find('=');if(eq!=std::string::npos)next[row.substr(0,eq)]=row.substr(eq+1); }
    groups=std::move(next);
    GetPrivateProfileStringA("Settings","ProtectionBuildings","",text,sizeof(text),".\\SuperWeapons.ini");
    protection.clear();std::string token;
    for(char* p=text;;++p) { if(!*p || *p==',' || std::isspace(static_cast<unsigned char>(*p))) {if(!token.empty())protection.insert(token);token.clear();if(!*p)break;}else token+=char(std::toupper(*p)); }
    stamp=attr.ftLastWriteTime;stamped=true;
    nxlog("SUPER config enabled=%d groups=%u protected=%u",enabled,unsigned(groups.size()),unsigned(protection.size()));
}
inline bool ready(SuperClass* s) {
    if(!enabled || !s || !s->Type || !s->Granted || !s->IsCharged || s->IsOnHold || !nx_tactical_managed(s->Owner))return false;
    using Fn=char(__thiscall*)(SuperClass*);
    return reinterpret_cast<Fn>(0x6CC360)(s)!=0;
}
inline double radius(SuperClass* s) {
    auto* r=RulesClass::Instance.get();
    switch(kind(s)) {
    case Nuke:return r->NukeWarhead ? r->NukeWarhead->CellSpread : 10;
    case Storm:return r->LightningCellSpread;
    case Dominator:return std::max(double(r->DominatorCaptureRange),r->DominatorWarhead ? double(r->DominatorWarhead->CellSpread) : 0.);
    case Shield:return r->ForceShieldRadius;
    default:return s->Type->Range>0 ? s->Type->Range : 5;
    }
}
inline bool fire(SuperClass* s,CellStruct cell);
#include "genetic_mutator.hpp"
inline bool fire(SuperClass* s,CellStruct cell) {
    if(!ready(s) || cell.X<0 || cell.Y<0 || !MapClass::Instance->TryGetCellAt(cell))return false;
    if(kind(s)==Storm && (LightningStorm::Active || LightningStorm::Deferment>0))return false;
    if(kind(s)==Dominator && int(PsyDom::Status.get())!=0)return false;
    const unsigned id=s->UniqueID;const int h=index(s->Owner),k=kind(s);const std::string name=s->Type->ID;
    auto before=k==Genetic ? mutationInput(s->Owner,cell) : MutationInput{};
    using Fn=char(__thiscall*)(SuperClass*,bool,const CellStruct*);
    reinterpret_cast<Fn>(0x6CB920)(s,false,&cell);
    // ClickFire has a non-success return convention; charge consumption is evidence.
    const bool accepted=!s->IsCharged || !s->Granted;
    if(accepted && k==Genetic)recordMutation(s,cell,std::move(before));
    nxlog("SUPER fire f=%d house=%d id=%u type=%s kind=%d cell=%d,%d consumed=%d",now(),h,id,name.c_str(),k,cell.X,cell.Y,accepted);
    return accepted;
}
// Only task carriers explicitly named immediately after a successful
// Chronosphere launch are eligible. Never derive a team from proximity.
struct Launch {
    int at=-1, slot=-1, range=0;
    CellStruct source{}, dest{};
};
struct Carrier {
    HouseClass* owner;
    Launch shot;
    unsigned ptr, uid, passenger, passengerId;
    int request, landed=-1;
    bool passiveAim=false;
};
static std::map<HouseClass*,Launch> launches;
static std::vector<Carrier> carriers;
inline bool aiCarrierOwner(HouseClass* h) {
    return h && !h->IsHumanPlayer && !h->IsInPlayerControl && !nxminerctl::humanMinerOwner(h) &&
        nxsurrender::managed(h) && (!nxnet::multiplayer || nxnet::managed(h->ArrayIndex));
}
inline bool matchesTrip(const Carrier& c,const NxCmdSlot& q,HouseClass* h) {
    return c.owner==h && c.request==q.coord_x && c.uid==unsigned(q.heap_id) &&
        c.passengerId==unsigned(q.coord_z) && c.shot.dest.X==(q.coord_y&65535) &&
        c.shot.dest.Y==(q.coord_y>>16);
}
inline UnitClass* carrier(const Carrier& c) {
    auto* u=nx_live_techno(c.ptr);
    if(!u || u->UniqueID!=c.uid || u->Owner!=c.owner || nxprimary::kind(u)!=AbstractType::Unit ||
       !u->IsAlive || u->Health<=0 || u->Transporter || (u->Target && c.landed<0) || u->MindControlledBy ||
       static_cast<UnitClass*>(u)->ParasiteEatingMe || u->Berzerk || u->BerzerkDurationLeft || nx_magnetic_motion(u) ||
       nxmagnet::holding(u) || !aiCarrierOwner(u->Owner))return nullptr;
    auto* rider=u->Passengers.FirstPassenger;
    if(!rider || unsigned(rider)!=c.passenger || u->Passengers.NumPassengers!=1 ||
       rider->UniqueID!=c.passengerId || rider->Transporter!=u || !rider->IsAlive || rider->Health<=0 ||
       rider->Owner!=u->Owner || nxprimary::kind(rider)!=AbstractType::Infantry ||
       rider->MindControlledBy || rider->Berzerk || rider->BerzerkDurationLeft)return nullptr;
    auto* car=static_cast<UnitClass*>(u);
    if(!car->Type || car->Type->Harvester || car->Team || car->TubeIndex>=0)return nullptr;
    return car;
}
inline void endFlight(HouseClass* h) {
    launches.erase(h);
    carriers.erase(std::remove_if(carriers.begin(),carriers.end(),
        [h](const Carrier& c){return c.owner==h;}),carriers.end());
}
inline bool carrierOrder(HouseClass* h,const NxCmdSlot& q) {
    if(!aiCarrierOwner(h) || !q.heap_id || !q.coord_z || q.coord_x<0 || q.coord_y<0)return false;
    if(q.rtti_id==4) {
        carriers.erase(std::remove_if(carriers.begin(),carriers.end(),
            [&](const Carrier& c){return matchesTrip(c,q,h);}),carriers.end());
        return true;
    }
    const auto it=launches.find(h);
    if(it==launches.end() || !q.object_ptr || !q.type_ptr)return false;
    const auto& shot=it->second;
    if(now()<shot.at || now()-shot.at>2 || q.coord_x>shot.at)return false;
    Carrier c{h,shot,q.object_ptr,unsigned(q.heap_id),q.type_ptr,unsigned(q.coord_z),q.coord_x};
    if(!matchesTrip(c,q,h))return false;
    auto* u=carrier(c);
    if(!u || !u->IsOnMap || u->InLimbo)return false;
    const int x=std::abs(u->Location.X/256-int(shot.source.X)),y=std::abs(u->Location.Y/256-int(shot.source.Y));
    if(std::max(x,y)+std::min(x,y)/2>shot.range || int(u->CurrentMission)==16)return false;
    for(const auto& p:carriers)if(p.ptr==c.ptr)return false;
    carriers.push_back(c);
    nxlog("CHTEAM register f=%d h=%d uid=%u crew=%u sent=%d",now(),index(h),c.uid,c.passengerId,c.request);
    return true;
}
// Only clear the first unsolicited area-guard journey back to the source.
// No lease is installed, and none of the rider's orders is touched.
inline bool watchCarrier(Carrier& c) {
    const auto& shot=c.shot;
    if(now()<shot.at || now()-shot.at>150)return false;
    auto* u=carrier(c);
    if(!u)return false;
    if(!u->IsOnMap || u->InLimbo || u->BeingWarpedOut)return c.landed<0;
    auto idle=[](Mission m){return m==Mission::Guard || m==Mission::Area_Guard || m==Mission::Sleep || m==Mission::None;};
    if(!idle(u->QueuedMission))return false;
    const double dx=double(u->Location.X)-shot.dest.X*256-128,dy=double(u->Location.Y)-shot.dest.Y*256-128;
    if(dx*dx+dy*dy>1280.*1280.)return c.landed<0 && (idle(u->CurrentMission)||int(u->CurrentMission)==13);
    if(!idle(u->CurrentMission))return false;
    if(c.landed<0)c.landed=now();
    if(now()-c.landed>8)return false;
    // A landed guard can acquire a target for a few frames just before
    // the engine restores its old guard cell. Observe only while stationary.
    // Any active order or live aim at the start of a journey wins.
    if(u->Target) {
        if(u->CurrentMission!=Mission::Guard || u->QueuedMission!=Mission::None || u->Destination)return false;
        const auto* aim=nxcontrol::active(u);
        if(aim && (aim->command || aim->mode!=nxcontrol::Mode::Waiting))return false;
        c.passiveAim=true;
        return true;
    }
    if(u->CurrentMission!=Mission::Area_Guard || !u->Destination)return true;
    if(u->QueuedMission!=Mission::None || !nx_cell_destination(u->Destination))return false;
    const auto goal=static_cast<CellClass*>(u->Destination)->MapCoords;
    const int x=int(goal.X)-shot.source.X,y=int(goal.Y)-shot.source.Y;
    const int gx=int(goal.X)-shot.dest.X,gy=int(goal.Y)-shot.dest.Y;
    // The remembered guard cell can be the pickup rather than the launch
    // tile. Only handle an out-of-zone return on the departure side.
    if(gx*gx+gy*gy<=25 || x*x+y*y>=gx*gx+gy*gy)return false;
    auto* h=c.owner;
    bool granted=false;
    for(int i=0;i<h->Supers.Count;++i) {
        auto* sw=h->Supers.Items[i];
        if(sw && sw->Type && sw->Owner==h && sw->Type->ArrayIndex==shot.slot &&
           kind(sw)==Chrono && sw->Granted){granted=true;break;}
    }
    if(!granted)return false;
    const auto* state=nxcontrol::active(u);
    if(state && (state->command || state->mode!=nxcontrol::Mode::Waiting))return false;
    nxcontrol::clearMotion(u);
    nxcontrol::force(u,Mission::Guard);
    nxlog("CHTEAM guard f=%d h=%d uid=%u crew=%u from=%d landed=%d goal=%d,%d passiveAim=%d",now(),index(h),
          c.uid,c.passengerId,c.request,c.landed,goal.X,goal.Y,int(c.passiveAim));
    return false;
}
inline void checkCarriers() {
    if(!carriers.empty())carriers.erase(std::remove_if(carriers.begin(),carriers.end(),
        [](Carrier& c){return !watchCarrier(c);}),carriers.end());
    for(auto it=launches.begin();it!=launches.end();)
        if(now()-it->second.at>2)it=launches.erase(it);else ++it;
}


// Dispatch the pre-click and its matching post-click together. Never edit
// a player's active sidebar choice or inject a synthetic unit relocation.
inline bool shift(HouseClass* owner,int index,CellStruct src,CellStruct dst) {
    endFlight(owner);
    SuperClass *sphere=nullptr,*warp=nullptr;
    for(int i=0;i<owner->Supers.Count;++i) {
        auto* s=owner->Supers.Items[i];
        if(!s || !s->Type || s->Owner!=owner)continue;
        if(s->Type->ArrayIndex==index && kind(s)==Chrono)sphere=s;
        if(s->Type->Type==SuperWeaponType::ChronoWarp)warp=s;
    }
    auto valid=[](CellStruct c){return c.X>=0 && c.Y>=0 && MapClass::Instance->TryGetCellAt(c);};
    if(!sphere || !warp || !ready(sphere) || !valid(src) || !valid(dst))return false;
    using Click=char(__thiscall*)(SuperClass*,bool,const CellStruct*);
    const auto click=reinterpret_cast<Click>(0x6CB920);
    click(sphere,false,&src);
    if(sphere->ChronoMapCoords.X!=src.X || sphere->ChronoMapCoords.Y!=src.Y)return false;
    const int result=click(warp,false,&dst);
    // The post-click belongs to the hidden ChronoWarp instance. In a
    // non-player launch it can leave its source marked ready. Ask the
    // engine to start that source's configured recharge exactly once.
    if(sphere->Granted && sphere->IsCharged) {
        using Reset=void(__thiscall*)(SuperClass*);
        reinterpret_cast<Reset>(0x6CE0B0)(sphere);
    }
    const bool consumed=!sphere->IsCharged || !sphere->Granted;
    nxlog("CHRONO f=%d owner=%d src=%d,%d dst=%d,%d consumed=%d post=%d remaining=%d",now(),nxsuper::index(owner),src.X,src.Y,dst.X,dst.Y,consumed,result,sphere->RechargeTimer.GetTimeLeft());
    if(consumed && aiCarrierOwner(owner))
        launches[owner]={now(),index,int(std::floor(radius(sphere)+0.1)),src,dst};
    return consumed;
}
inline SuperClass* find(HouseClass* owner,int k) {
    for(int i=0;owner && i<owner->Supers.Count;++i) {auto* s=owner->Supers.Items[i];if(kind(s)==k && ready(s))return s;}
    return nullptr;
}
inline WarheadTypeClass* warhead(int k) {
    auto* r=RulesClass::Instance.get();return k==Nuke ? r->NukeWarhead : k==Storm ? r->LightningWarhead : r->DominatorWarhead;
}
inline int damage(int k) {
    auto* r=RulesClass::Instance.get();
    if(k==Storm)return r->LightningDamage;
    if(k==Dominator)return r->DominatorDamage;
    auto* a=WeaponTypeClass::Array.get();
    for(int i=0;a && i<a->Count;++i)if(!_stricmp(a->Items[i]->ID,"NukePayload"))return a->Items[i]->Damage;
    return 0; // Never invent damage for an unknown payload.
}
inline double hit(int k,TechnoClass* u,double x,double y) {
    auto* wh=warhead(k);auto* t=type(u);if(!wh || !t || u->IronCurtainTimer.GetTimeLeft()>0)return 0;
    double d=dist(x,y,u);
    if(nxprimary::kind(u)==AbstractType::Building) {
        auto* b=static_cast<BuildingClass*>(u);
        const int w=game_GetFW(b->Type),h=game_GetFH(b->Type,false);
        const double dx=std::max({u->Location.X/256.-x,0.,x-(u->Location.X/256.+w-1)});
        const double dy=std::max({u->Location.Y/256.-y,0.,y-(u->Location.Y/256.+h-1)});
        d=std::hypot(dx,dy);
    }
    if(k!=Storm && d>wh->CellSpread)return 0;
    using Fn=int(__fastcall*)(int,const WarheadTypeClass*,Armor,int);
    double armor=u->ArmorMultiplier*u->Owner->ArmorMultiplier;
    if(nxprimary::kind(u)==AbstractType::Building)armor*=static_cast<BuildingClass*>(u)->Type->IsBaseDefense ? u->Owner->Type->ArmorDefensesMult : u->Owner->Type->ArmorBuildingsMult;
    if(armor<=0)return 0;
    int raw=int(damage(k)/armor+.5);
    // Lightning's central strike is deterministic; scatter contribution is its
    // expected strike count over the storm area, not a guaranteed kill.
    if(k==Storm) {
        auto* r=RulesClass::Instance.get();double spread=std::max(1,r->LightningCellSpread);
        if(d>spread)return 0;
        double hits=(d<.75 ? double(r->LightningStormDuration)/std::max(1,r->LightningHitDelay) : 0.)
            + double(r->LightningStormDuration)/std::max(1,r->LightningScatterDelay)/(3.141592653589793*spread*spread);
        return reinterpret_cast<Fn>(0x489180)(raw,wh,t->Armor,0)*hits;
    }
    return reinterpret_cast<Fn>(0x489180)(raw,wh,t->Armor,int(d*256));
}
inline std::set<std::pair<int,int>> centers(const std::vector<TechnoClass*>& units,double radius) {
    std::set<std::pair<int,int>> out;
    int reach=std::min(32,int(std::ceil(radius)));
    for(auto* u:units)for(int dx=-reach;dx<=reach;++dx)for(int dy=-reach;dy<=reach;++dy) {
        int x=u->Location.X/256+dx,y=u->Location.Y/256+dy;
        if(x>=0 && y>=0 && dx*dx+dy*dy<=radius*radius+1)out.emplace(x,y);
    }
    return out;
}
inline CellStruct protectPoint(SuperClass* s,BuildingClass* required,bool ownOnly=false) {
    double r=radius(s),best=-1;CellStruct point{short(required->Location.X/256),short(required->Location.Y/256)};
    std::vector<TechnoClass*> one{required};auto* a=BuildingClass::Array.get();
    for(auto xy:centers(one,r)) {
        if(kind(s)==Iron ? !ironCovers(xy.first,xy.second,required) : dist(xy.first+.5,xy.second+.5,required)>r)continue;
        double value=0;
        for(int i=0;a && i<a->Count;++i) {auto* b=a->Items[i];if(live(b) && (ownOnly ? b->Owner==required->Owner : allied(b->Owner,required->Owner)) && (kind(s)==Iron ? ironCovers(xy.first,xy.second,b) : dist(xy.first+.5,xy.second+.5,b)<=r) && b->IronCurtainTimer.GetTimeLeft()<=0)value+=b->Type->Cost;}
        if(value>best) {best=value;point={short(xy.first),short(xy.second)};}
    }
    return point;
}
inline void autoFire(SuperClass* s);
inline bool protect(BuildingClass* b,bool emergency) {
    if(!enabled || !live(b) || b->IronCurtainTimer.GetTimeLeft()>0)return b && b->IronCurtainTimer.GetTimeLeft()>0;
    if(emergency && !protection.count(nxsellctl::upper(b->Type->ID)))return false;
    auto found=tasks.find(b->Owner);
    const bool preparing=found==tasks.end() || found->second.stage;
    if(!preparing)if(auto* s=find(b->Owner,Iron)) {
        autoFire(s); // Vehicle combat is above the building-protection fallback.
        if(ready(s) && fire(s,protectPoint(s,b,emergency)))return true;
    }
    // One simulation-thread coordinator sees the actual applied timer after
    // every cast, so allied protectors cannot spend twice on the same building.
    if(auto* s=find(b->Owner,Shield))if(fire(s,protectPoint(s,b,emergency)))return true;
    if(!emergency) {auto* a=HouseClass::Array.get();for(int i=0;a && i<a->Count;++i)if(allied(a->Items[i],b->Owner))if(auto* s=find(a->Items[i],Shield))if(fire(s,protectPoint(s,b)))return true;}
    return false;
}
inline void observe() {
    auto* a=SuperClass::Array.get();
    for(int i=0;a && i<a->Count;++i) {
        auto* s=a->Items[i];if(!s || !s->Owner || !s->Type)continue;
        if(kind(s)==Nuke && charged[s->UniqueID] && !s->IsCharged && s->Granted) {
            auto p=s->Owner->NukeTarget;
            if(p.X>=0 && p.Y>=0)hazards.push_back({++hazardId,s->Owner,Nuke,p.X*256+128,p.Y*256+128,now()+450,radius(s)});
        }
        charged[s->UniqueID]=s->IsCharged;
    }
    hazards.erase(std::remove_if(hazards.begin(),hazards.end(),[](const Hazard& h){return h.until<now() || h.kind!=Nuke;}),hazards.end());
    // Once the actual descending payload appears, follow its lifetime instead
    // of retaining an already-exploded missile's warning for a fixed 450 frames.
    auto* bullets=BulletClass::Array.get();
    for(int i=0;bullets && i<bullets->Count;++i) {auto* b=bullets->Items[i];
        if(!b || !b->WeaponType || _stricmp(b->WeaponType->ID,"NukePayload"))continue;
        for(auto& h:hazards)if(h.kind==Nuke && std::hypot(double(b->TargetCoords.X-h.x),double(b->TargetCoords.Y-h.y))<=512)h.until=now()+15;
    }
    if(LightningStorm::Active || LightningStorm::Deferment>0) {
        CellStruct p=LightningStorm::Coords.get();hazards.push_back({0xFFFFFFFE,LightningStorm::Owner.get(),Storm,p.X*256+128,p.Y*256+128,now()+30,double(RulesClass::Instance->LightningCellSpread)});
    }
    if(int(PsyDom::Status.get())!=0) {CellStruct p=PsyDom::Coords.get();auto* r=RulesClass::Instance.get();hazards.push_back({0xFFFFFFFD,PsyDom::Owner.get(),Dominator,p.X*256+128,p.Y*256+128,now()+30,std::max(double(r->DominatorCaptureRange),r->DominatorWarhead ? double(r->DominatorWarhead->CellSpread) : 0.)});}
}
inline void autoFire(SuperClass* s) {
    const int k=kind(s);if(!ready(s) || k==Disabled || k==Shield || k==Para || k==Recon || k==Chrono)return;
    if(k==Genetic){geneticFire(s);return;}
    if(k==Iron) {
        auto task=tasks.find(s->Owner);
        // Wait for the Python production policy's first decision. Otherwise a
        // map-provided charged curtain could fire before IronTeam reserves it.
        if(task==tasks.end())return;
        if(task->second.stage) {
            // A known 'no team' decision stays valid during slow production
            // queries. Only a launch coordinate requires a fresh readiness lease.
            if(task->second.stage==2 && task->second.until>=now())fire(s,{short(task->second.x/256),short(task->second.y/256)});
            return;
        }
    }
    std::vector<TechnoClass*> targets;auto* a=TechnoClass::Array.get();
    for(int i=0;a && i<a->Count;++i) {
        auto* u=a->Items[i];if(!live(u))continue;
        bool building=nxprimary::kind(u)==AbstractType::Building;
        if(k==Iron) {
            auto* t=type(u);
            if(!ironCombatVehicle(u) || !allied(s->Owner,u->Owner))continue;
            bool imminent=false;
            for(int j=0;j<a->Count && !imminent;++j) {auto* e=a->Items[j];if(!live(e) || !enemy(s->Owner,e->Owner))continue;
                using Select=int(__thiscall*)(TechnoClass*,AbstractClass*);using Weapon=WeaponStruct*(__thiscall*)(TechnoClass*,int);
                int n=nxsellctl::vt<Select>(e,0x2E4)(e,u);if(n<0 || n>=TechnoTypeClass::MaxWeapons)continue;
                auto* w=nxsellctl::vt<Weapon>(e,0x3F8)(e,n);if(w && w->WeaponType)imminent=dist(u->Location.X/256.,u->Location.Y/256.,e)<=w->WeaponType->Range/256.+2;
            }
            if(imminent)targets.push_back(u);
        } else if(enemy(s->Owner,u->Owner) && (building || k==Dominator))targets.push_back(u);
    }
    double best=-1,tie=-1;int countBest=-1;CellStruct point{-1,-1};double r=radius(s);
    for(auto xy:centers(targets,r)) {
        double value=0,secondary=0;int count=0;
        for(auto* u:targets) {
            auto* t=type(u);if(!t)continue;const double d=dist(xy.first+.5,xy.second+.5,u);
            if(k==Iron) {if(ironCovers(xy.first,xy.second,u)) {value+=t->Cost;++count;}continue;}
            if(nxprimary::kind(u)==AbstractType::Building) {double h=hit(k,u,xy.first+.5,xy.second+.5);if(h>=u->Health)value+=t->Cost;secondary+=std::min(double(u->Health),h);}
            else if(k==Dominator && d<=RulesClass::Instance->DominatorCaptureRange && !t->ImmuneToPsionics && u->IronCurtainTimer.GetTimeLeft()<=0)value+=t->Cost*1.5;
        }
        if(k==Iron && value<ironMinimum)continue;
        bool better=k==Iron ? (count>countBest || (count==countBest && value>best)) : (value>best || (value==best && secondary>tie));
        if(better) {best=value;tie=secondary;countBest=count;point={short(xy.first),short(xy.second)};}
    }
    if(point.X>=0)fire(s,point);
}
inline void publish() {
    if(!shared) {
        // The guest must not overwrite the coordinator's PID or object IDs.
        // Keep the same publication and simulation work on both peers.
        const bool localOnly=nxnet::multiplayer && !nxnet::host;
        mapping=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),
                                   localOnly ? nullptr : "NexGenSpecial");
        nxlog("NXMP intel pid=%lu localOnly=%d",GetCurrentProcessId(),int(localOnly));
        if(mapping)shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
        if(!shared)return;
        memset(shared,0,sizeof(Shared));shared->version=1;shared->pid=GetCurrentProcessId();
    }
    std::ostringstream out;out<<"{\"frame\":"<<now()<<",\"pid\":"<<GetCurrentProcessId()<<",\"supers\":[";
    bool comma=false;auto* a=SuperClass::Array.get();
    for(int i=0;a && i<a->Count;++i) {auto* s=a->Items[i];if(!s || !s->Granted || !kind(s))continue;
        if(comma)out<<',';comma=true;out<<'['<<index(s->Owner)<<','<<s->Type->ArrayIndex<<','<<kind(s)<<','<<ready(s)<<','<<radius(s)<<']';}
    // Keep the five-column supers contract intact. A selector can see more
    // than one publication of the same charge, even after a successful fire.
    out<<"],\"utility_charges\":[";comma=false;
    for(int i=0;a && i<a->Count;++i) {
        auto* s=a->Items[i];
        if(!s || !s->Type || !s->Granted || !s->IsCharged)continue;
        const int k=kind(s);
        if(k!=Para && k!=Recon)continue;
        if(comma)out<<',';comma=true;
        out<<'['<<index(s->Owner)<<','<<s->Type->ArrayIndex<<','<<s->UniqueID<<','<<s->ReadinessFrame<<']';
    }
    out<<"],\"units\":[";comma=false;auto* u=TechnoClass::Array.get();
    for(int i=0;u && i<u->Count;++i) {auto* t=u->Items[i];if(!live(t) || t->IronCurtainTimer.GetTimeLeft()<=0)continue;
        if(comma)out<<',';comma=true;out<<'['<<unsigned(t)<<','<<t->UniqueID<<','<<index(t->Owner)<<','<<t->IronCurtainTimer.GetTimeLeft()<<']';}
    out<<"],\"captives\":[";
    nxcaptive::publish(out);
    out<<"],\"reactors\":[";comma=false;auto* buildings=BuildingClass::Array.get();
    for(int i=0;buildings && i<buildings->Count;++i) {auto* b=buildings->Items[i];if(!live(b) || !b->Type->InfantryAbsorb || b->Type->ExtraPowerBonus<=0)continue;
        if(comma)out<<',';comma=true;out<<'['<<unsigned(b)<<','<<b->UniqueID<<','<<index(b->Owner)<<','<<b->Passengers.NumPassengers<<','<<b->Type->Passengers<<']';}
    out<<"],\"buildings\":[";comma=false;
    for(int i=0;buildings && i<buildings->Count;++i) {auto* b=buildings->Items[i];if(!live(b))continue;
        if(comma)out<<',';comma=true;out<<'['<<unsigned(b)<<','<<b->UniqueID<<','<<b->Type->CanBeOccupied<<','
            <<b->Type->MaxNumberOccupants<<','<<b->Occupants.Count<<','<<b->Type->Capturable<<','<<b->Type->CanC4<<','<<b->Type->Spyable<<']';}
    out<<"],\"walls\":[";comma=false;
    auto* overlays=OverlayTypeClass::Array.get();
    for(int i=0;overlays && buildings && i<buildings->Count;++i) {
        auto* b=buildings->Items[i];
        if(!live(b) || !b->Owner || !b->Owner->Type || strcmp(b->Owner->Type->ID,"YuriCountry") ||
                !b->Type->Capturable || strncmp(b->Type->ID,"CA",2))continue;
        const int left=b->Location.X/256, top=b->Location.Y/256;
        const int right=left+game_GetFW(b->Type), bottom=top+game_GetFH(b->Type,false);
        for(int x=left-1;x<=right;++x)for(int y=top-1;y<=bottom;++y) {
            if(x>=left && x<right && y>=top && y<bottom)continue;
            auto* cell=MapClass::Instance->TryGetCellAt(CellStruct{short(x),short(y)});
            if(!cell || cell->OverlayTypeIndex<0 || cell->OverlayTypeIndex>=overlays->Count)continue;
            auto* overlay=overlays->Items[cell->OverlayTypeIndex];
            if(!overlay || !overlay->Wall || cell->WallOwnerIndex!=index(b->Owner))continue;
            if(comma)out<<',';
            comma=true;out<<'['<<index(b->Owner)<<','<<x<<','<<y<<']';
        }
    }
    out<<"],\"mutations\":[";comma=false;
    for(const auto& m:mutations) {
        if(comma)out<<',';comma=true;
        out<<'['<<m.serial<<','<<m.frame<<','<<index(m.owner)<<','<<m.cell.X<<','<<m.cell.Y<<",[";
        bool sep=false;for(const auto& product:m.products){if(sep)out<<',';sep=true;out<<'['<<product.second<<','<<product.first<<']';}
        out<<"]]";
    }
    out<<"],\"hazards\":[";comma=false;
    for(auto& h:hazards) {if(comma)out<<',';comma=true;out<<'['<<h.id<<','<<index(h.owner)<<','<<h.kind<<','<<h.x<<','<<h.y<<','<<h.radius<<','<<h.until<<']';}
    out<<"]}";const auto text=out.str();if(text.size()>=sizeof(shared->json))return;
    InterlockedIncrement(&shared->sequence);MemoryBarrier();
    memcpy(shared->json,text.data(),text.size());shared->length=text.size();MemoryBarrier();InterlockedIncrement(&shared->sequence);
}
inline void tick() {
    if(now()==lastFrame)return;
    if(now()<lastFrame) {launches.clear();carriers.clear();charged.clear();tasks.clear();hazards.clear();mutations.clear();pendingMutationClicks.clear();
        answeredMutations.clear();eventTail=-1;mutationSerial=0;configFrame=actionFrame=-10000;stamped=false;}
    lastFrame=now();readConfig();
    if(!carriers.empty() || !launches.empty())checkCarriers();
    if(!enabled) {
        // Entry eligibility also serves special tasks when superweapons are off.
        if(now()-actionFrame>=15) {actionFrame=now();publish();}
        return;
    }
    const bool newProducts=observeMutations();
    observe();
    auto* a=BuildingClass::Array.get();
    for(auto& h:hazards)for(int i=0;a && i<a->Count;++i) {auto* b=a->Items[i];
        if(live(b) && enemy(h.owner,b->Owner) && dist(h.x/256.,h.y/256.,b)<=h.radius && hit(h.kind,b,h.x/256.,h.y/256.)>=b->Health)protect(b,false);
    }
    if(now()-actionFrame>=15) {
        actionFrame=now();auto* s=SuperClass::Array.get();
        // Copy pointers: firing can mutate the live super list through extensions.
        std::vector<SuperClass*> todo;for(int i=0;s && i<s->Count;++i)todo.push_back(s->Items[i]);
        for(auto* p:todo)autoFire(p);
        publish();
    }else if(newProducts) {
        // Notify the planner before ordinary maneuver takes these units.
        publish();
    }
}
} // namespace nxsuper

static bool nx_super_emergency(BuildingClass* b) { nxsuper::readConfig();return nxsuper::protect(b,true); }
static void handle_special(NxCmdSlot* slot) {
    slot->status=NX_ERROR;slot->result=-20;
    auto* a=HouseClass::Array.get();int h=slot->house_index;
    if(!a || h<0 || h>=a->Count || !nx_tactical_managed(a->Items[h]))return;
    auto* owner=a->Items[h];bool ok=false;
    if(slot->rtti_id==0 && slot->heap_id>=0 && slot->heap_id<=2) {
        nxsuper::tasks[owner]={slot->heap_id,nxsuper::now()+300,slot->coord_x,slot->coord_y};ok=true;
    } else if(slot->rtti_id==2 && slot->coord_x>=0 && slot->coord_y>=0 && slot->coord_z>=0) {
        ok=nxsuper::shift(owner,slot->heap_id,{short(slot->coord_x/256),short(slot->coord_y/256)},
                          {short(slot->coord_z&65535),short(slot->coord_z>>16)});
    } else if(slot->rtti_id==3 || slot->rtti_id==4) {
        ok=nxsuper::carrierOrder(owner,*slot);
    } else if(slot->rtti_id==1) {
        bool found=false;
        for(int i=0;i<owner->Supers.Count;++i) {
            auto* s=owner->Supers.Items[i];
            if(!s || !s->Type || s->Type->ArrayIndex!=slot->heap_id)continue;
            found=true;
            const int k=nxsuper::kind(s);
            const auto id=s->UniqueID;
            const bool charged=s->IsCharged,granted=s->Granted,held=s->IsOnHold;
            if(k==nxsuper::Para || k==nxsuper::Recon)
                ok=nxsuper::fire(s,{short(slot->coord_x/256),short(slot->coord_y/256)});
            if(!ok)nxlog("SUPER refused f=%d house=%d id=%u index=%d kind=%d granted=%d charged=%d held=%d target=%d,%d",
                         nxsuper::now(),h,id,slot->heap_id,k,int(granted),int(charged),int(held),slot->coord_x/256,slot->coord_y/256);
        }
        if(!found)nxlog("SUPER missing f=%d house=%d index=%d",nxsuper::now(),h,slot->heap_id);
    }
    slot->result=ok ? 0 : -20;slot->status=ok ? NX_OK : NX_ERROR;
}
