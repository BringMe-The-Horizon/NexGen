#pragma once
#include <InfantryClass.h>
#include <InfantryTypeClass.h>
#include <WeaponTypeClass.h>
#include <WarheadTypeClass.h>
#include <RadSiteClass.h>
#include <map>
#include <cmath>

namespace nxmaneuver {
struct Cycle {
    unsigned ptr, id; HouseClass* owner;
    int expiry, phase=0, phaseFrame=0, nextClick=0;
    int deployedFrame=-1,fireFinishedFrame=-1; bool sawFire=false;
    int x=0,y=0; CoordStruct origin{}; double step=.5,avoid=20;
};
static std::map<unsigned,Cycle> cycles;
static int lastFrame=-1;

inline bool active_field(InfantryClass* u) {
    // Phobos manages radiation through RadSite, not CellClass::RadLevel.
    // The engine may skip a new shot while this exact cell is still emitting.
    for(int i=0;i<RadSiteClass::Array->Count;++i) {
        const auto* site=RadSiteClass::Array->Items[i];
        if(site && site->RadTimeLeft>0 && site->RadLevel>0 &&
           site->BaseCell.X==u->Location.X/256 && site->BaseCell.Y==u->Location.Y/256)return true;
    }
    return false;
}
template<class Fn> inline Fn virtual_fn(TechnoClass* u,unsigned offset) {
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(u))[offset/4]);
}
inline bool safe_to_radiate(InfantryClass* u,double avoid) {
    using Get=WeaponStruct* (__thiscall*)(TechnoClass*,int);
    using Type=TechnoTypeClass* (__thiscall*)(TechnoClass*);
    using Kind=AbstractType (__thiscall*)(TechnoClass*);
    using Ally=bool (__thiscall*)(HouseClass*,const HouseClass*);
    auto* w=virtual_fn<Get>(u,0x3F8)(u,1);
    const double radius=w && w->WeaponType && w->WeaponType->Warhead?w->WeaponType->Warhead->CellSpread:10;
    double friendly=0,enemy=0;
    for(int i=0;i<TechnoClass::Array->Count;++i) {
        auto* v=TechnoClass::Array->Items[i];
        if(!v || !v->Owner || !v->IsAlive || v->Health<=0 || v->InLimbo || !v->IsOnMap) continue;
        if(virtual_fn<Kind>(v,0x2C)(v)==AbstractType::Building) continue;
        auto* t=virtual_fn<Type>(v,0x84)(v);if(!t)continue;
        const bool ally=reinterpret_cast<Ally>(0x4F9A50)(u->Owner,v->Owner);
        const double d=std::hypot(double(v->Location.X-u->Location.X),double(v->Location.Y-u->Location.Y))/256;
        const bool air=t->JumpJet || t->BalloonHover || t->ConsideredAircraft || t->MovementZone==MovementZone::Fly;
        if(!ally && d<=avoid && (air || std::strcmp(t->ID,"DRON")==0))return false;
        if(d<=radius && !air && !t->ImmuneToRadiation) (ally?friendly:enemy)+=std::max(0,t->Cost);
    }
    return enemy>friendly;
}
inline bool clear_step(InfantryClass* u,int x,int y) {
    if(x<0 || y<0 || x>=512*256 || y>=512*256)return false;
    const CellStruct p{short(x/256),short(y/256)};
    auto* c=MapClass::Instance->TryGetCellAt(p);
    auto* from=MapClass::Instance->TryGetCellAt(u->Location);
    if(!c || !from)return false;
    const int dx=(p.X>from->MapCoords.X)-(p.X<from->MapCoords.X);
    const int dy=(p.Y>from->MapCoords.Y)-(p.Y<from->MapCoords.Y);
    int direction=0;
    while(direction<8 && (nxminer::StepX[direction]!=dx || nxminer::StepY[direction]!=dy))++direction;
    if(direction==8)return false;
    using Transition=Move (__thiscall*)(void*,CellClass*,int,int*,bool*,CellClass*);
    int level=int(static_cast<signed char>(from->Level))+(u->OnBridge?CellClass::BridgeLevels:0);
    bool deck=c->ContainsBridge() && std::abs(level-int(static_cast<signed char>(c->Level)))>1;
    if(reinterpret_cast<Transition>(0x4D9C60)(nullptr,c,direction,&level,&deck,from)==Move::No)return false;
    using Clear=bool (__thiscall*)(CellClass*,SpeedType,bool,bool,int,MovementZone,int,bool);
    return reinterpret_cast<Clear>(0x4834A0)(c,u->Type->SpeedType,true,false,-1,u->Type->MovementZone,
        int(static_cast<signed char>(c->Level))+(deck?CellClass::BridgeLevels:0),true);
}
inline void move(InfantryClass* u,int x,int y) {
    NxEventClass e{}; e.Type=4;e.HouseIndex=u->Owner->ArrayIndex;
    game_TargetCtor(&e.Data.Mega.Whom,u);
    e.Data.Mega.Mission=2;
    e.Data.Mega.Destination.m_ID=x/256+1000*(y/256);
    e.Data.Mega.Destination.m_RTTI=11;
    e.Data.Mega.Follow.m_ID=e.Data.Mega.Whom.m_ID;
    game_EventExecute(&e);
}
inline void deploy(InfantryClass* u) {
    if(!game_CanDeployUnit(u)) return;
    NxEventClass e{};e.Type=9;e.HouseIndex=u->Owner->ArrayIndex;
    game_TargetCtor(&e.Data.Mega.Whom,u);game_EventExecute(&e);
}
inline void tick() {
    const int frame=Unsorted::CurrentFrame;
    if(frame==lastFrame)return;
    if(frame<lastFrame)cycles.clear();
    lastFrame=frame;
    for(auto it=cycles.begin();it!=cycles.end();) {
        auto& s=it->second;
        auto* live=nx_live_techno(s.ptr);
        InfantryClass* u=nullptr;
        for(int i=0;i<InfantryClass::Array->Count;++i)
            if(InfantryClass::Array->Items[i]==live){u=static_cast<InfantryClass*>(live);break;}
        if(!u || u->UniqueID!=s.id || u->Owner!=s.owner || !u->IsAlive || u->Health<=0 ||
           u->InLimbo || !u->IsOnMap || u->BeingWarpedOut || frame>s.expiry ||
           (u->Owner->IsHumanPlayer && !nx_tactical_managed(u->Owner))) {
            it=cycles.erase(it);continue;
        }
        const bool deployed=u->SequenceAnim==Sequence::Deployed || u->SequenceAnim==Sequence::DeployedFire || u->SequenceAnim==Sequence::DeployedIdle;
        const bool animating=u->SequenceAnim==Sequence::Deploy || u->SequenceAnim==Sequence::Undeploy;
        // Recheck actual current units before every deployment, and frequently
        // while down: an ally entering the radius invalidates Python's lease.
        if(frame%6==0 && !safe_to_radiate(u,s.avoid)) {
            const int x=u->Location.X+256,y=u->Location.Y;
            if(clear_step(u,x,y))move(u,x,y);
            else if(clear_step(u,u->Location.X-256,y))move(u,u->Location.X-256,y);
            else if(deployed)deploy(u);
            cycles.erase(it++);continue;
        }
        if(s.phase==0) {
            if(!deployed && !animating && frame>=s.nextClick) {
                if(!safe_to_radiate(u,s.avoid)){cycles.erase(it++);continue;}
                s.origin=u->Location;s.sawFire=false;s.deployedFrame=-1;s.fireFinishedFrame=-1;
                deploy(u);s.nextClick=frame+30;s.phaseFrame=frame;
            }
            // Entering DeployedFire is the start of the shot animation, not its
            // completion. Let this cycle finish firing, then hold six frames.
            // Allow a still-active site at this cell after the same short dwell;
            // the native engine suppresses redundant eruptions there.
            if(deployed && s.deployedFrame<0)s.deployedFrame=frame;
            if(u->SequenceAnim==Sequence::DeployedFire)s.sawFire=true;
            else if(deployed && s.sawFire && s.fireFinishedFrame<0)s.fireFinishedFrame=frame;
            if(deployed && u->SequenceAnim!=Sequence::DeployedFire &&
               s.deployedFrame>=0 && frame-s.deployedFrame>=15 &&
               ((s.fireFinishedFrame>=0 && frame-s.fireFinishedFrame>=6) ||
                (!s.sawFire && active_field(u)))) {
                const double dx=s.x-u->Location.X,dy=s.y-u->Location.Y;
                const double d=std::max(1.0,std::hypot(dx,dy));
                const double step=s.step*256;
                int x=int(u->Location.X+dx/d*step),y=int(u->Location.Y+dy/d*step);
                if(x/256==u->Location.X/256 && y/256==u->Location.Y/256) {
                    if(std::abs(dx)>=std::abs(dy)) x=(u->Location.X/256+(dx>=0?1:-1))*256+128;
                    else y=(u->Location.Y/256+(dy>=0?1:-1))*256+128;
                }
                if(clear_step(u,x,y)) {
                    move(u,x,y);s.phase=1;s.phaseFrame=frame;
                    nxlog("MANEUVER rad-rise id=%u cell=(%d,%d)",s.id,x/256,y/256);
                }
            }
        } else if(!animating && !deployed &&
            (std::hypot(double(u->Location.X-s.origin.X),double(u->Location.Y-s.origin.Y))>=96 || frame-s.phaseFrame>=60)) {
            s.phase=0;s.nextClick=frame;s.phaseFrame=frame;
        }
        ++it;
    }
}
}
static bool nx_maneuver_rad_command(TechnoClass* live,NxCmdSlot* slot) {
    InfantryClass* u=nullptr;
    for(int i=0;i<InfantryClass::Array->Count;++i)
        if(InfantryClass::Array->Items[i]==live){u=static_cast<InfantryClass*>(live);break;}
    if(!u || !u->Type || !u->Owner || (u->Owner->IsHumanPlayer && !nx_tactical_managed(u->Owner)) || !u->Type->Deployer ||
       !u->Type->DeployFire || !u->IsOnMap || u->InLimbo || u->Health<=0) return false;
    auto found=nxmaneuver::cycles.find(u->UniqueID);
    if(found==nxmaneuver::cycles.end()) {
        nxmaneuver::Cycle s{};s.ptr=unsigned(u);s.id=u->UniqueID;s.owner=u->Owner;
        s.phaseFrame=Unsorted::CurrentFrame;s.origin=u->Location;
        found=nxmaneuver::cycles.emplace(u->UniqueID,s).first;
    }
    found->second.expiry=Unsorted::CurrentFrame+120;
    found->second.x=slot->coord_x;found->second.y=slot->coord_y;
    found->second.step=std::max(.1,std::min(2.0,std::atof(nxini::read("Maneuver","RadiationStep","0.5",nxtoy::maneuverFile(u->Owner)).c_str())));
    found->second.avoid=std::max(.1,std::min(10000.0,std::atof(nxini::read("Maneuver","RadiationAvoidRadius","20",nxtoy::maneuverFile(u->Owner)).c_str())));
    return true;
}
static void nx_maneuver_cancel(TechnoClass* u) {nxmaneuver::cycles.erase(u->UniqueID);}
