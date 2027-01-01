#pragma once
#include "maneuver_hold_position.hpp"
// An accepted vehicle order owns its native mission until an explicit replacement.
// Python may take several seconds between snapshots. A timeout must not turn a
// retreat into ReceiveDamage retaliation, or a selected victim into auto-targeting.
namespace nxcontrol {
constexpr int OverloadAttackOpcode=0x74, ParasiteAttackOpcode=0x75, StandAttackOpcode=0x76, MoveOpcode=0x77, AttackOpcode=0x78, RetryFrames=120;
enum class Mode { Move, Attack, Waiting, StandAttack };
struct State {
    TechnoClass* unit=nullptr; HouseClass* owner=nullptr; unsigned id=0;
    Mode mode=Mode::Waiting; bool command=false,terrainTarget=false;
    int friendlyOrder=0; unsigned controllerId=0;
    bool approachShot=false,braking=false;
    bool dockMove=false;
    unsigned oreEscape=0;
    bool oreEnded=false,oreHold=false;
    unsigned target=0,targetId=0; CellClass* destination=nullptr;
    int issuedFrame=0,renewedFrame=0,progressFrame=0,progressX=0,progressY=0;
    int rejectionLogFrame=-10000;
    int fireScanFrame=-10000;
};
using SetTarget=void (__thiscall*)(TechnoClass*,AbstractClass*);
using SetDestination=void (__thiscall*)(TechnoClass*,AbstractClass*,bool);
using OverrideMission=void (__thiscall*)(TechnoClass*,Mission,TechnoClass*,AbstractClass*);
struct Originals { SetTarget target; SetDestination destination; OverrideMission overrideMission; };
static std::map<unsigned,State> states;
static std::map<void**,Originals> originals;
static int lastFrame=-1;

inline State* active(TechnoClass* unit) {
    const auto found=states.find(unit->UniqueID);
    if(found==states.end())return nullptr;
    auto& s=found->second;
    if(s.unit!=unit || s.owner!=unit->Owner || nx_gas_owned(unit) || nx_magnetic_motion(unit) || !nx_tactical_managed(unit->Owner) ||
       Unsorted::CurrentFrame<s.issuedFrame)return nullptr;
    return &s;
}
inline TerrainClass* liveTree(unsigned pointer,unsigned id) {
    if(!pointer || !id)return nullptr;
    for(int i=0;i<TerrainClass::Array->Count;++i) {
        auto* tree=TerrainClass::Array->Items[i];
        if(unsigned(tree)!=pointer)continue;
        return tree && tree->UniqueID==id && tree->IsAlive && tree->IsOnMap &&
            !tree->InLimbo && tree->Health>0 && tree->Type && !tree->Type->Immune ? tree : nullptr;
    }
    return nullptr;
}
inline bool treeWeaponAllows(TechnoClass* unit,ObjectClass* target) {
    using Select=int (__thiscall*)(TechnoClass*,AbstractClass*);
    using Get=WeaponStruct* (__thiscall*)(TechnoClass*,int);
    using Error=FireError (__thiscall*)(TechnoClass*,AbstractClass*,int,bool);
    const int index=nxsellctl::vt<Select>(unit,0x2E4)(unit,target);
    if(index<0 || index>=TechnoTypeClass::MaxWeapons)return false;
    const auto* weapon=nxsellctl::vt<Get>(unit,0x3F8)(unit,index);
    if(!weapon || !weapon->WeaponType || !weapon->WeaponType->Warhead ||
       !weapon->WeaponType->Warhead->Wood)return false;
    const auto error=nxsellctl::vt<Error>(unit,0x3C0)(unit,target,index,true);
    return error!=FireError::ILLEGAL && error!=FireError::CANT;
}
inline bool inRange(TechnoClass* unit,ObjectClass* target) {
    if(!target)return false;
    using Select=int (__thiscall*)(TechnoClass*,AbstractClass*);
    using Close=bool (__thiscall*)(TechnoClass*,AbstractClass*,int);
    const int index=nxsellctl::vt<Select>(unit,0x2E4)(unit,target);
    return index>=0 && index<TechnoTypeClass::MaxWeapons &&
        nxsellctl::vt<Close>(unit,0x3A8)(unit,target,index);
}
inline ObjectClass* objective(const State& s) {
    // A tree is an ObjectClass, never a TechnoClass. Only stationary fire may
    // own one; retain the same identity/range/destination guards as a unit.
    if(s.terrainTarget)return s.mode==Mode::StandAttack ? liveTree(s.target,s.targetId) : nullptr;
    auto* target=nx_live_techno(s.target);
    if(!target || target->UniqueID!=s.targetId || !nxrunfire::living(target))return nullptr;
    if(s.friendlyOrder==OverloadAttackOpcode) {
        if(target->Owner!=s.owner || (s.unit && int(Unsorted::CurrentFrame)-s.renewedFrame>60))return nullptr;
        auto* source=nxcaptive::controller(target);
        return nxcaptive::overloaded(source) && source->UniqueID==s.controllerId ? target : nullptr;
    }
    if(s.friendlyOrder==ParasiteAttackOpcode) {
        if(target->Owner!=s.owner || nxprimary::kind(target)!=AbstractType::Unit)return nullptr;
        auto* drone=nx_live_techno(unsigned(static_cast<FootClass*>(target)->ParasiteEatingMe));
        auto* t=static_cast<UnitClass*>(target)->Type;
        // Attached drones are deliberately in limbo. The ordinary on-map
        // enemy predicate would reject every real infection here.
        using Allied=bool(__thiscall*)(HouseClass*,const HouseClass*);
        const bool hostile=drone && drone->IsAlive && drone->Health>0 && drone->Owner &&
            drone->Owner!=s.owner && !reinterpret_cast<Allied>(0x4F9A50)(s.owner,drone->Owner);
        return hostile && t && !t->Harvester &&
            !(t->DeploysInto && t->DeploysInto->ConstructionYard) ? target : nullptr;
    }
    return nxprimary::enemy(target,s.owner) ? target : nullptr;
}
inline bool explicitMovingTarget(TechnoClass* unit,AbstractClass* target) {
    const auto found=nxrunfire::locks.find(unit->UniqueID);
    if(found==nxrunfire::locks.end())return false;
    const auto& lock=found->second;
    auto* live=nx_live_techno(unsigned(target));
    return lock.unit==unit && lock.unitID==unit->UniqueID && lock.owner==unit->Owner &&
        live && live==lock.target && live->UniqueID==lock.targetID &&
        nxrunfire::living(live) && nxprimary::enemy(live,unit->Owner);
}
inline void rejected(TechnoClass* unit,State& s,const char* reason) {
    const int now=Unsorted::CurrentFrame;
    if(now-s.rejectionLogFrame<90)return;
    s.rejectionLogFrame=now;
    nxlog("CONTROL retained uid=%u frame=%d mode=%d reason=%s",unit->UniqueID,now,int(s.mode),reason);
}
inline bool allowedTarget(TechnoClass* unit,const State& s,AbstractClass* target) {
    if(s.approachShot || s.braking)return false;
    if(s.mode==Mode::StandAttack) {
        auto* live=objective(s);
        return target==live && inRange(unit,live) && (!s.terrainTarget || treeWeaponAllows(unit,live));
    }
    if(s.mode==Mode::Attack)return target==objective(s);
    if(!explicitMovingTarget(unit,target))return false;
    // Completed moving-fire may finish a shot in range, never pursue it.
    return s.mode==Mode::Move || nxrunfire::inRange(unit,nx_live_techno(unsigned(target)));
}
// An engineer changes FV's weapon to RepairBullet. Even an ordinary
// ReceiveDamage retaliation would now heal the attacker for 50 points.
inline bool hostileRepair(TechnoClass* unit, AbstractClass* target,bool report=true) {
    if(!target || unit->CurrentWeaponNumber!=1 || nxprimary::kind(unit)!=AbstractType::Unit)return false;
    auto* type=static_cast<UnitClass*>(unit)->Type;
    if(!type || std::strcmp(type->ID,"FV") || !nxsurrender::managed(unit->Owner) || nx_gas_owned(unit))return false;
    auto* victim=nx_live_techno(unsigned(target));
    if(!nxprimary::enemy(victim,unit->Owner))return false;
    if(report)nxlog("REPAIR refused hostile frame=%d source=%u target=%u",
          int(Unsorted::CurrentFrame),unit->UniqueID,victim->UniqueID);
    return true;
}
static void __fastcall setTarget(TechnoClass* unit,void*,AbstractClass* target) {
    nxsentry::AcquisitionIndex::invalidate();
    if(hostileRepair(unit,target))return;
    auto* s=active(unit);
    // Ordinary move + target-only pairs also carry an explicit rule
    // preference without a control state. Releases and fresh orders still
    // pass through. Never hold on to a dead, allied or unreachable victim.
    if (!s && target && !nxrunfire::locks.empty()) {
        const auto it=nxrunfire::locks.find(unit->UniqueID);
        if (it!=nxrunfire::locks.end() && it->second.ruleAim && it->second.target!=target &&
            it->second.unit==unit && it->second.owner==unit->Owner &&
            nxsurrender::managed(unit->Owner) && !unit->Berzerk && !unit->BerzerkDurationLeft && !nx_gas_owned(unit) &&
            !nx_magnetic_motion(unit) && nxrunfire::moving(unit) &&
            (unit->QueuedMission==Mission::None || unit->QueuedMission==Mission::Move)) {
            auto* aim=nx_live_techno(unsigned(it->second.target));
            if (aim && aim->UniqueID==it->second.targetID && nxprimary::enemy(aim,unit->Owner) &&
                nxrunfire::inRange(unit,aim) && nxrunfire::weaponAllows(unit,aim)) target=aim;
        }
    }
    if(s && s->friendlyOrder && !s->command && !target)target=objective(*s);
    if(s && !s->command && target) {
        if(!allowedTarget(unit,*s,target)) {rejected(unit,*s,"auto-target");return;}
    }
    originals.at(*reinterpret_cast<void***>(unit)).target(unit,target);
}
static void __fastcall setDestination(TechnoClass* unit,void*,AbstractClass* destination,bool force) {
    nxsentry::AcquisitionIndex::invalidate();
    auto* s=active(unit);
    // Intermediate path destinations during an accepted Move remain native.
    // Guard/retaliation cannot start a fresh approach after that leg finishes.
    if(s && !s->command && destination && (s->mode==Mode::Waiting || s->mode==Mode::StandAttack ||
       s->mode==Mode::Move && unit->CurrentMission!=Mission::Move)) {
        rejected(unit,*s,"new-destination");return;
    }
    originals.at(*reinterpret_cast<void***>(unit)).destination(unit,destination,force);
}
static void __fastcall overrideMission(TechnoClass* unit,void*,Mission mission,TechnoClass* target,AbstractClass* destination) {
    nxsentry::AcquisitionIndex::invalidate();
    if(mission==Mission::Attack && hostileRepair(unit,target))return;
    auto* s=active(unit);
    // ReceiveDamage clears the locomotor's destination via OverrideMission,
    // even if a later SetTarget rejects the retaliatory victim. Guard both.
    if(s && !s->command && mission==Mission::Attack &&
       (s->mode==Mode::Move || !target || !allowedTarget(unit,*s,target))) {rejected(unit,*s,"retaliation");return;}
    originals.at(*reinterpret_cast<void***>(unit)).overrideMission(unit,mission,target,destination);
}
inline bool install(TechnoClass* unit) {
    nxsentry::AcquisitionIndex::invalidate();
    auto** table=*reinterpret_cast<void***>(unit);
    if(originals.count(table))return true;
    constexpr unsigned m=0x1F4/4,t=0x3C8/4,d=0x480/4;
    DWORD old=0;
    if(!VirtualProtect(table+m,(d-m+1)*sizeof(void*),PAGE_READWRITE,&old))return false;
    originals[table]={reinterpret_cast<SetTarget>(table[t]),reinterpret_cast<SetDestination>(table[d]),
        reinterpret_cast<OverrideMission>(table[m])};
    table[t]=reinterpret_cast<void*>(&setTarget);table[m]=reinterpret_cast<void*>(&overrideMission);
    table[d]=reinterpret_cast<void*>(&setDestination);
    DWORD ignored=0;VirtualProtect(table+m,(d-m+1)*sizeof(void*),old,&ignored);
    return true;
}
inline void force(TechnoClass* unit,Mission mission) {
    nxsentry::AcquisitionIndex::invalidate();
    using Force=void (__thiscall*)(MissionClass*,Mission);
    auto** table=*reinterpret_cast<void***>(unit);
    reinterpret_cast<Force>(table[0x1F0/4])(unit,mission);
}
inline void clearMotion(TechnoClass* unit) {
    nxsentry::AcquisitionIndex::invalidate();
    // Only the common FootClass interface is valid for Drive and Jumpjet.
    // In particular, do not call Walk's private Unmark/Clear_Coords slots.
    nxrunfire::setTarget(unit,nullptr);
    auto** table=*reinterpret_cast<void***>(unit);
    originals.at(table).destination(unit,nullptr,true);
    static_cast<FootClass*>(unit)->PathDirections[0]=-1;
    using Stop=bool (__thiscall*)(FootClass*);
    reinterpret_cast<Stop>(table[0x500/4])(static_cast<FootClass*>(unit));
}
inline void issue(TechnoClass* unit,State& s,int mission,ObjectClass* target=nullptr,CellClass* destination=nullptr,int x=0,int y=0) {
    nxsentry::AcquisitionIndex::invalidate();
    s.command=true;
    const bool interrupt=unit->CurrentMission!=static_cast<Mission>(mission);
    if(interrupt)clearMotion(unit);
    NxEventClass e{};e.Type=4;e.HouseIndex=unit->Owner->ArrayIndex;
    game_TargetCtor(&e.Data.Mega.Whom,unit);e.Data.Mega.Mission=mission;
    if(target)game_TargetCtor(&e.Data.Mega.Target,target);
    if(destination) {e.Data.Mega.Destination.m_ID=x/256+1000*(y/256);e.Data.Mega.Destination.m_RTTI=11;}
    e.Data.Mega.Follow.m_ID=e.Data.Mega.Whom.m_ID;
    game_EventExecute(&e);
    if(s.friendlyOrder && target) {
        // MegaMission's ordinary AI attack rejects an allied victim. This
        // special order revalidates its original friendly target on every frame.
        nxrunfire::setTarget(unit,target);
        force(unit,Mission::Attack);
    }
    if(interrupt) {
        force(unit,static_cast<Mission>(mission));
        if(destination)originals.at(*reinterpret_cast<void***>(unit)).destination(unit,destination,true);
    }
    s.issuedFrame=Unsorted::CurrentFrame;s.command=false;
}
inline void brakeForShot(TechnoClass* unit,State& s) {
    s.mode=Mode::StandAttack;s.approachShot=false;s.braking=true;s.destination=nullptr;
    s.progressX=unit->Location.X;s.progressY=unit->Location.Y;s.progressFrame=Unsorted::CurrentFrame;
    s.command=true;clearMotion(unit);force(unit,Mission::Sleep);s.command=false;
}
inline void event(NxEventClass* e) {
    nxsentry::AcquisitionIndex::invalidate();
    // Actual ordinary replacement orders release protection before execution.
    // An internal controlled event and target-only moving fire retain it.
    if(e->Type==4 && (e->Data.Mega.Mission==nxrunfire::TargetMission || e->Data.Mega.IsPlanningEvent))return;
    if(e->Type!=4 && e->Type!=5 && e->Type!=6 && e->Type!=7 && e->Type!=9)return;
    if(auto* unit=nxrunfire::resolve(e->Data.Mega.Whom)) {
        auto* s=active(unit);
        if(!s || !s->command)states.erase(unit->UniqueID);
    }
}
inline bool disc(TechnoClass* unit) {
    if (!unit || nxprimary::kind(unit)!=AbstractType::Unit) return false;
    auto* type=static_cast<UnitClass*>(unit)->Type;
    return type && !strcmp(type->ID,"DISK");
}
inline bool opportunity(TechnoClass* unit,TechnoClass* target,const nxsentry::RangeBound* bound=nullptr) {
    if(!nxrunfire::living(target) || !nxprimary::enemy(target,unit->Owner))return false;
    // A building is a dedicated hover/drain order, never a second
    // opportunistic shot on the approach or while leaving the building.
    if(nxprimary::kind(target)==AbstractType::Building && disc(unit))return false;
    const bool pruned=bound && bound->outside(target);
    const bool result=!pruned && nxrunfire::inRange(unit,target) && nxrunfire::weaponAllows(unit,target);
    static const bool verify=[] {
        const char* flag=std::getenv("RA2AI_VERIFY_CONTROL_RANGES");
        return flag && flag[0]=='1';
    }();
    if(verify && bound) {
        const bool original=nxrunfire::inRange(unit,target) && nxrunfire::weaponAllows(unit,target);
        static unsigned long long decisions=0,mismatches=0,prunedCount=0;
        static int nextLog=0;
        ++decisions;prunedCount+=pruned;
        if(result!=original) {
            ++mismatches;
            nxlog("NCONTROL_RANGE mismatch frame=%d unit=%u target=%u original=%d result=%d pruned=%d bound=%lld source=(%d,%d,%d) victim=(%d,%d,%d)",
                int(Unsorted::CurrentFrame),unit->UniqueID,target->UniqueID,int(original),int(result),int(pruned),
                static_cast<long long>(bound->area.radius),unit->Location.X,unit->Location.Y,unit->Location.Z,
                target->Location.X,target->Location.Y,target->Location.Z);
        }
        if(int(Unsorted::CurrentFrame)>=nextLog) {
            nxlog("NCONTROL_RANGE parity decisions=%llu mismatches=%llu pruned=%llu",decisions,mismatches,prunedCount);
            decisions=mismatches=prunedCount=0;nextLog=int(Unsorted::CurrentFrame)+300;
        }
        return original;
    }
    return result;
}
// The same selection applies to protected moves and ordinary Move events.
// Only the gun gets a target. Neither destination nor mission changes here.
inline TechnoClass* chooseOpportunity(TechnoClass* unit) {
    TechnoClass* target=nullptr;
    auto* array=TechnoClass::Array.get();double best=1.e30;
    const nxsentry::RangeBound bound=[&] {
        nxprofile::AcquisitionScope profile(1);
        return nxsentry::RangeBound(unit,true);
    }();
    nxprofile::AcquisitionScope profile(2);
    const auto consider=[&](int i,const nxsentry::RangeBound* limit,TechnoClass*& chosen,double& closest) {
        auto* candidate=array->Items[i];
        if(!nxprimary::enemy(candidate,unit->Owner))return;
        const double dx=double(candidate->Location.X)-unit->Location.X;
        const double dy=double(candidate->Location.Y)-unit->Location.Y;
        const double cost=dx*dx+dy*dy;
        if(cost>=closest || !opportunity(unit,candidate,limit) || !nxrunfire::automaticVisible(unit,candidate))return;
        chosen=candidate;closest=cost;
    };
    std::vector<int> candidates;bool built=false;
    static bool enabled=true;
    auto* scan=nxsentry::AcquisitionIndex::current();
    const bool indexed=enabled && scan && scan->candidates(bound,candidates,built);
    if(indexed) {
        for(int i:candidates) {nxprofile::acquisitionCount(0);consider(i,&bound,target,best);}
    } else {
        for(int i=0;i<array->Count;++i) {nxprofile::acquisitionCount(0);consider(i,&bound,target,best);}
    }
    static const bool verify=[] {
        const auto* flag=std::getenv("RA2AI_VERIFY_CONTROL_INDEX");
        return flag && flag[0]=='1';
    }();
    if(verify) {
        TechnoClass* expected=nullptr;double expectedCost=1.e30;
        for(int i=0;i<array->Count;++i)consider(i,nullptr,expected,expectedCost);
        struct Counts {unsigned long long decisions=0,indexed=0,candidates=0,full=0,builds=0,mismatches=0;int next=0;};
        static std::map<int,Counts> counts;
        auto& row=counts[unit->Owner->ArrayIndex];
        ++row.decisions;row.indexed+=indexed;row.candidates+=indexed ? candidates.size() : array->Count;
        row.full+=array->Count;row.builds+=built;
        if(target!=expected) {
            ++row.mismatches;enabled=false;
            nxlog("NCONTROL_INDEX mismatch frame=%d house=%d source=%u result=%u expected=%u indexed=%d",
                int(Unsorted::CurrentFrame),unit->Owner->ArrayIndex,unit->UniqueID,
                target ? target->UniqueID : 0,expected ? expected->UniqueID : 0,int(indexed));
        }
        if(int(Unsorted::CurrentFrame)>=row.next) {
            nxlog("NCONTROL_INDEX parity house=%d decisions=%llu indexed=%llu candidates=%llu full=%llu builds=%llu mismatches=%llu",
                unit->Owner->ArrayIndex,row.decisions,row.indexed,row.candidates,row.full,row.builds,row.mismatches);
            row=Counts{};row.next=int(Unsorted::CurrentFrame)+300;
        }
        target=expected;
    }
    return target;
}
// Stock damage and idle acquisition can both offer a target. They do
// not own the gun. A turret or a harvesting gun keeps an active legal
// objective, then uses the same visible, in-range selection as our patrols.
// No mission, mining assignment, destination or order lifetime is changed.
inline TechnoClass* passiveAim(TechnoClass* unit,AbstractClass* proposed,bool damage) {
    auto* old=nx_live_techno(unsigned(unit->Target));
    auto* pick=static_cast<TechnoClass*>(nullptr);
    const auto queued=unit->QueuedMission;
    if (nxrunfire::living(unit) && (queued==Mission::None || queued==Mission::Guard ||
        queued==Mission::Area_Guard || queued==Mission::Harvest)) {
        if (old && opportunity(unit,old) && nxrunfire::automaticVisible(unit,old))pick=old;
        else if (!unit->Target || unit->CurrentMission==Mission::Guard ||
                 unit->CurrentMission==Mission::Area_Guard || unit->CurrentMission==Mission::Harvest)
            pick=chooseOpportunity(unit);
    }
    if (nxminerctl::tracePaths) {
        auto* offered=nx_live_techno(unsigned(proposed));
        nxlog("NXOWN passive-aim f=%d h=%d uid=%u damage=%d mission=%d queued=%d old=%u offered=%u selected=%u",
              int(Unsorted::CurrentFrame),unit->Owner->ArrayIndex,unsigned(unit->UniqueID),int(damage),
              int(unit->CurrentMission),int(queued),old ? unsigned(old->UniqueID):0,
              offered ? unsigned(offered->UniqueID):0,pick ? unsigned(pick->UniqueID):0);
    }
    return pick;
}
// TargetSomethingNearby has a proposed object in EDI. Use our choice for
// both SetTarget and the engine's predicted damage accounting afterwards.
inline AbstractClass* movingAim(TechnoClass* unit,AbstractClass* proposed) {
    if (!unit || !nxsurrender::managed(unit->Owner) || unit->Berzerk || unit->BerzerkDurationLeft || nx_gas_owned(unit))
        return proposed;
    const auto kind=nxprimary::kind(unit);
    if (kind==AbstractType::Building)return passiveAim(unit,proposed,false);
    if (kind==AbstractType::Unit && unit->CurrentMission==Mission::Harvest) {
        if (nx_magnetic_motion(unit) || nx_deso_miner_order(unit))return nullptr;
        return passiveAim(unit,proposed,false);
    }
    if (kind!=AbstractType::Unit && kind!=AbstractType::Infantry) return proposed;
    // This call site is only automatic acquisition. Ares can convert an
    // engineer's target into a new destination even on the first idle tick.
    // Actual ordered Capture, Enter, repair and force-fire use other sites.
    if (kind==AbstractType::Infantry) {
        auto* type=static_cast<InfantryClass*>(unit)->Type;
        if (type && type->Engineer) {
            if(nxminerctl::tracePaths)nxlog("NXOWN engineer-auto-blocked f=%d h=%d uid=%u proposal=%u",
                  int(Unsorted::CurrentFrame),unit->Owner->ArrayIndex,
                  unsigned(unit->UniqueID),unsigned(proposed));
            return nullptr;
        }
    }
    const bool idle=unit->CurrentMission==Mission::Guard || unit->CurrentMission==Mission::Area_Guard;
    if (!idle && unit->CurrentMission!=Mission::Move && unit->QueuedMission!=Mission::Move)
        return proposed;
    if (!nxrunfire::living(unit) || nx_magnetic_motion(unit))return nullptr;
    // The sentry scan owns its own targets. Do not let an engine scan
    // replace them, pursue a target on a move or cancel a hold-fire.
    if (auto* sentry=nxsentry::active(unit))return sentry->command ? proposed : nullptr;
    const bool moving=(unit->CurrentMission==Mission::Move || unit->QueuedMission==Mission::Move) &&
        (unit->QueuedMission==Mission::None || unit->QueuedMission==Mission::Move) &&
        static_cast<FootClass*>(unit)->Destination;
    const bool guarding=!moving && (idle || unit->CurrentMission==Mission::Move) &&
        (unit->QueuedMission==Mission::None || unit->QueuedMission==Mission::Guard ||
         unit->QueuedMission==Mission::Area_Guard);
    // A queued explicit mission wins over passive targeting. In Guard a
    // stationary gun can defend itself even without OpportunityFire.
    if ((!moving && !guarding) || (moving && !nxrunfire::capable(unit))) return nullptr;
    auto* state=active(unit);
    // Controlled orders already reject all foreign targets through the
    // shared callbacks. Its own six-frame scan supplies the fallback.
    if (state) {
        if (state->command) return proposed;
        if (!allowedTarget(unit,*state,proposed)) {
            rejected(unit,*state,"auto-target");
            return nullptr;
        }
        return proposed;
    }
    TechnoClass* target=nullptr;
    const auto it=nxrunfire::locks.find(unit->UniqueID);
    if (it!=nxrunfire::locks.end()) {
        const auto& lock=it->second;
        auto* aim=nx_live_techno(unsigned(lock.target));
        if (lock.unit==unit && lock.owner==unit->Owner && lock.unitID==unit->UniqueID &&
            aim && aim->UniqueID==lock.targetID && opportunity(unit,aim) &&
            (lock.ruleAim || nxrunfire::automaticVisible(unit,aim))) target=aim;
    }
    const bool retained=target!=nullptr;
    if (!target) target=chooseOpportunity(unit);
    if (hostileRepair(unit,target)) target=nullptr;
    auto* proposal=nx_live_techno(unsigned(proposed));
    if(nxminerctl::tracePaths)nxlog("NXOWN moving-aim f=%d h=%d uid=%u proposed=%u selected=%u retained=%d guard=%d",
          int(Unsorted::CurrentFrame),unit->Owner->ArrayIndex,unit->UniqueID,
          proposal ? proposal->UniqueID : 0,target ? target->UniqueID : 0,int(retained),int(guarding));
    return target;
}
inline void maintainFire(TechnoClass* unit,State& s) {
    if(s.mode==Mode::Attack || s.mode==Mode::StandAttack || !nxrunfire::capable(unit))return;
    auto* target=nx_live_techno(unsigned(unit->Target));
    {
        nxprofile::AcquisitionScope profile(0);
        if(!opportunity(unit,target))target=nullptr;
    }
    if(!target) {
        // A target-only aim never owns the movement route. Replace dead or
        // out-of-range victims locally while the planner is between snapshots.
        if(unit->Target)nxrunfire::setTarget(unit,nullptr);
        nxrunfire::locks.erase(unit->UniqueID);
        const int now=Unsorted::CurrentFrame;
        if(now-s.fireScanFrame<6)return;
        s.fireScanFrame=now;
        target=chooseOpportunity(unit);
    }
    if(!target)return;
    // A normal fire tick maintaining a valid explicit aim must not
    // downgrade it to a local fallback. A late network route can arrive
    // several ticks after the aim. Never carry ownership across a new
    // target, a changed owner or either object's lifetime.
    auto& lock=nxrunfire::locks[unit->UniqueID];
    if(lock.unit!=unit || lock.unitID!=unit->UniqueID || lock.owner!=unit->Owner ||
       lock.target!=target || lock.targetID!=target->UniqueID)
        lock={unit,target,unit->Owner,unit->UniqueID,target->UniqueID,false};
    if(unit->Target!=target) {
        nxrunfire::setTarget(unit,target);
        nxlog("CONTROL opportunity uid=%u frame=%d target=%u mission=%d",unit->UniqueID,
              int(Unsorted::CurrentFrame),target->UniqueID,int(unit->CurrentMission));
    }
    // At a completed waypoint fire in place, still under the destination
    // guard. Leaving range revokes Attack before native pursuit can take over.
    if(s.mode==Mode::Waiting && unit->CurrentMission!=Mission::Attack)force(unit,Mission::Attack);
}
inline void friendlyFire(TechnoClass* unit,State& s,ObjectClass* target) {
    nxsentry::AcquisitionIndex::invalidate();
    if(!target)return;
    using Select=int(__thiscall*)(TechnoClass*,AbstractClass*);
    using Error=FireError(__thiscall*)(TechnoClass*,AbstractClass*,int,bool);
    using Fire=BulletClass*(__thiscall*)(TechnoClass*,AbstractClass*,int);
    const int weapon=nxsellctl::vt<Select>(unit,0x2E4)(unit,target);
    if(weapon<0 || weapon>=TechnoTypeClass::MaxWeapons)return;
    s.command=true;
    nxrunfire::setTarget(unit,target);
    // Use the engine's firing checks and real weapon/bullet path: retain
    // range, facing, reload, ammunition and damage. Ordinary AI Attack drops
    // an allied target before it reaches this path.
    const auto error=nxsellctl::vt<Error>(unit,0x3C0)(unit,target,weapon,false);
    if(error==FireError::OK) {
        nxsellctl::vt<Fire>(unit,0x3CC)(unit,target,weapon);
        nxlog("%s fired uid=%u frame=%d target=%u",s.friendlyOrder==ParasiteAttackOpcode ? "PARASITE" : "OVERLOAD",
              unit->UniqueID,int(Unsorted::CurrentFrame),s.targetId);
    }
    s.command=false;
}
// Only a tagged move on a managed computer miner is eligible. In
// particular, neither a player's opt-in micro nor a generic Move qualifies.
inline bool oreActor(TechnoClass* unit) {
    auto* h=unit->Owner;
    if (!h || h->IsHumanPlayer || h->IsInPlayerControl || nxminerctl::humanMinerOwner(h) ||
        !nxsurrender::managed(h) || (nxnet::multiplayer && !nxnet::managed(h->ArrayIndex)) ||
        nxprimary::kind(unit)!=AbstractType::Unit) return false;
    auto* u=static_cast<UnitClass*>(unit);
    return nxminerctl::enabled(u) && (nxroles::is(u->Type->ID,"CMIN") || nxroles::is(u->Type->ID,"HARV"));
}
inline bool finishedOreEscape(TechnoClass* unit,const State& s,bool& wake) {
    wake=false;
    if (!s.oreEscape || !s.oreEnded || s.dockMove || s.command || s.approachShot || s.braking ||
        s.mode!=Mode::Waiting || s.destination || s.target || !oreActor(unit)) return false;
    auto* u=static_cast<UnitClass*>(unit);
    auto it=nxminerctl::miners.find(s.id);
    if (it==nxminerctl::miners.end()) return false;
    const auto& m=it->second;
    if (m.unit!=u || m.id!=u->UniqueID || m.owner!=u->Owner || m.transitFrame>=0 ||
        m.phase==nxminerctl::Phase::Manual || m.tacticalPaused || m.escapingDock ||
        m.dockGranted || !nxminerctl::departReady(u) || u->Destination || u->Target ||
        u->ParasiteEatingMe || u->MindControlledBy || u->Berzerk || u->BerzerkDurationLeft ||
        u->BeingWarpedOut || u->IsHarvesting || nx_magnetic_motion(u) || nxmagnet::holding(u) ||
        int(u->QueuedMission)>=0) return false;
    const int mission=int(u->CurrentMission);
    if (mission!=5 && mission!=10 && mission!=13 && !(s.oreHold && u->CurrentMission==Mission::Sleep))return false;
    auto* loco=u->Locomotor.operator->();
    if (!loco || loco->Is_Moving() || loco->Is_Moving_Now()) return false;
    // Only our own explicit hold put a mining vehicle to Sleep. Leave an
    // ordinary Guard/Harvest trip to the existing miner controller.
    wake=s.oreHold && u->CurrentMission==Mission::Sleep && m.phase==nxminerctl::Phase::Mining && !m.waitingCell;
    return true;
}
inline void tick() {
    nxsentry::AcquisitionIndex acquisition;
    const int now=Unsorted::CurrentFrame;
    // The first repair vehicle may be hit before any controlled tank order.
    // Install the existing shared vehicle callbacks once, without taking
    // control of a vehicle or changing its orders.
    static bool vehicleCallbacks=false;
    if(g_ai_disabled && !vehicleCallbacks && UnitClass::Array.get()) {
        for(auto* u:*UnitClass::Array) {
            if(u && u->IsAlive && u->Type && nxsurrender::managed(u->Owner)) {
                vehicleCallbacks=install(u);
                break;
            }
        }
    }
    if(now<lastFrame)states.clear();
    lastFrame=now;
    for(auto it=states.begin();it!=states.end();) {
        auto& s=it->second;auto* unit=nx_live_techno(unsigned(s.unit));
        if(!unit || unit->UniqueID!=s.id || !nxrunfire::living(unit) || !active(unit)) {
            it=states.erase(it);continue;
        }
        if(s.approachShot) {
            auto* target=objective(s);
            if(!target || inRange(unit,target))brakeForShot(unit,s);
            else {
                auto* cell=MapClass::Instance->TryGetCellAt(CellStruct{short(target->Location.X/256),short(target->Location.Y/256)});
                if(cell && now-s.issuedFrame>=15 && (cell!=s.destination || !static_cast<FootClass*>(unit)->Destination)) {
                    s.destination=cell;issue(unit,s,2,nullptr,cell,target->Location.X,target->Location.Y);
                }
            }
        }
        if(s.mode==Mode::Move && std::hypot(double(unit->Location.X-s.progressX),double(unit->Location.Y-s.progressY))>=16) {
            s.progressX=unit->Location.X;s.progressY=unit->Location.Y;s.progressFrame=now;
        }
        if(s.mode==Mode::Move && !s.approachShot && now-s.issuedFrame>10 && !static_cast<FootClass*>(unit)->Destination) {
            s.mode=Mode::Waiting;s.destination=nullptr;
        }
        bool wake=false;
        if(s.oreEnded && finishedOreEscape(unit,s,wake)) {
            auto* u=static_cast<UnitClass*>(unit);
            nxlog("NMIN escape-release f=%d h=%d u=%u token=%u mission=%d cargo=%.2f wake=%d",
                  now,u->Owner->ArrayIndex,s.id,s.oreEscape,int(u->CurrentMission),nxminerhooks::Cargo(u),int(wake));
            it=states.erase(it);
            if(wake)nxminerctl::event(u,10);
            continue;
        }
        if(s.mode==Mode::Waiting && unit->Target && !allowedTarget(unit,s,unit->Target)) {
            s.command=true;clearMotion(unit);force(unit,Mission::Sleep);s.command=false;
        }
        auto* target=(s.mode==Mode::Attack || s.mode==Mode::StandAttack) ? objective(s) : nullptr;
        if((s.mode==Mode::Attack || s.mode==Mode::StandAttack) &&
           (!target || s.mode==Mode::StandAttack && (!inRange(unit,target) ||
               s.terrainTarget && !treeWeaponAllows(unit,target)))) {
            // A dead/recycled/allied target is not permission to chase a new
            // opponent. Wait for the planner's next explicit movement/attack.
            s.command=true;clearMotion(unit);force(unit,Mission::Sleep);s.command=false;
            s.mode=Mode::Waiting;s.target=0;s.targetId=0;s.terrainTarget=false;s.friendlyOrder=0;s.controllerId=0;
            s.approachShot=false;s.braking=false;
        }
        if(target && !s.terrainTarget && unit->DrainTarget==target &&
           static_cast<TechnoClass*>(target)->DrainingMe==unit && disc(unit)) {
            if(now-s.fireScanFrame>=120) {
                nxlog("CONTROL drain uid=%u frame=%d target=%u",s.id,now,s.targetId);
                s.fireScanFrame=now;
            }
            ++it;continue;
        }
        if(s.braking && target) {
            // Drive can still finish its current cell after Stop. Arming the
            // weapon while it coasts causes a moving beam even with OpportunityFire off.
            if(unit->Location.X!=s.progressX || unit->Location.Y!=s.progressY) {
                s.progressX=unit->Location.X;s.progressY=unit->Location.Y;s.progressFrame=now;
            }
            auto* loco=static_cast<FootClass*>(unit)->Locomotor.operator->();
            if(now-s.progressFrame>=2 && (!loco || !loco->Is_Moving_Now())) {
                s.braking=false;issue(unit,s,1,target);
            }
        }
        if(s.friendlyOrder)friendlyFire(unit,s,objective(s));
        else maintainFire(unit,s);
        ++it;
    }
}
}
static bool nx_end_ore_escape(TechnoClass* unit,const NxCmdSlot* slot) {
    const unsigned token=unsigned(slot->is_naval);
    if (!nx_ore_token(token) || slot->type_ptr || slot->coord_x || slot->coord_y || slot->coord_z ||
        !slot->heap_id || unsigned(slot->heap_id)!=unit->UniqueID || !nxcontrol::oreActor(unit)) return false;
    auto* s=nxcontrol::active(unit);
    if (!s || s->oreEscape!=token || s->id!=unit->UniqueID || s->command || s->approachShot ||
        (s->mode!=nxcontrol::Mode::Move && s->mode!=nxcontrol::Mode::Waiting)) return false;
    s->oreEnded=true;
    nxlog("NMIN escape-end f=%d h=%d u=%u token=%u mode=%d",
          int(Unsorted::CurrentFrame),unit->Owner->ArrayIndex,s->id,token,int(s->mode));
    return true;
}
static void nx_control_release(TechnoClass* unit) {nxcontrol::states.erase(unit->UniqueID);}
inline bool nxminerctl::finishDockMove(UnitClass* u) {
    if (u->Destination || u->Target) return false;
    auto* s=nxcontrol::active(u);
    if (!s) return true;
    if (!s->dockMove || s->mode!=nxcontrol::Mode::Waiting || s->command || s->approachShot) return false;
    nx_control_release(u);
    return true;
}
// The game asks for its exit destination when a service finishes. Installing a Waiting
// lease during the repair would reject that later destination in setDestination().
static bool nx_active_own_depot_hold(TechnoClass* object, const NxCmdSlot* slot, AbstractType kind) {
    if (kind != AbstractType::Unit || slot->rtti_id != nxcontrol::MoveOpcode ||
        slot->coord_z != nxhold::PositionMarker || slot->type_ptr || !slot->heap_id ||
        object->UniqueID != unsigned(slot->heap_id) || !object->Owner || object->OnBridge)
        return false;
    auto* vehicle=static_cast<UnitClass*>(object);
    if (!vehicle->Type || std::strcmp(vehicle->Type->ID,"HTNK") ||
        !vehicle->RadioLinks.Items || vehicle->RadioLinks.Capacity!=1 || !vehicle->RadioLinks.Items[0])
        return false;
    auto* link=nx_live_techno(unsigned(vehicle->RadioLinks.Items[0]));
    if (!link || !nxrunfire::living(link) || nxprimary::kind(link)!=AbstractType::Building ||
        link->Owner!=vehicle->Owner) return false;
    auto* depot=static_cast<BuildingClass*>(link);
    return depot->Type && depot->Type->UnitRepair && depot->Type->NumberOfDocks==1 &&
        nxroles::is(depot->Type->ID,"NADEPT") && depot->RadioLinks.Capacity==1 && depot->RadioLinks.Items &&
        depot->RadioLinks.Items[0]==vehicle && vehicle->Location.X/256==depot->Location.X/256+2 &&
        vehicle->Location.Y/256==depot->Location.Y/256+1;
}

// Foot destinations can be cells or objects. Use the same engine slot as
// nxprimary::kind, with their common AbstractClass base for this check.
static bool nx_cell_destination(AbstractClass* goal) {
    using Kind = AbstractType (__thiscall*)(AbstractClass*);
    return goal && reinterpret_cast<Kind>((*reinterpret_cast<void***>(goal))[0x2C / 4])(goal)==AbstractType::Cell;
}

// A hold refers to the current cell at execution. During the round trip a
// moving vehicle can have entered its own service depot. Preserve its live
// outbound order when both observed endpoints were outside the foundation.
static bool nx_crossing_depot_hold(TechnoClass* unit,const NxCmdSlot* slot,AbstractType kind) {
    if (kind!=AbstractType::Unit || slot->rtti_id!=nxcontrol::MoveOpcode ||
        slot->coord_z!=nxhold::PositionMarker || slot->type_ptr || !slot->heap_id ||
        unsigned(slot->heap_id)!=unit->UniqueID || slot->is_naval || unit->OnBridge ||
        unit->CurrentMission!=Mission::Move || unit->Target || unit->Transporter ||
        static_cast<UnitClass*>(unit)->ParasiteEatingMe || unit->MindControlledBy || unit->Berzerk ||
        unit->BerzerkDurationLeft || slot->coord_x<0 || slot->coord_y<0) return false;
    auto* h=unit->Owner;
    if (!h || h->IsHumanPlayer || h->IsInPlayerControl || nxminerctl::humanMinerOwner(h) ||
        !nxsurrender::managed(h) || (nxnet::multiplayer && !nxnet::managed(h->ArrayIndex))) return false;
    auto* car=static_cast<UnitClass*>(unit);
    if (!car->Type || car->Type->Harvester || car->Type->Naval || car->Team ||
        car->Health<car->Type->Strength || !car->Destination || car->TubeIndex>=0) return false;
    const auto* s=nxcontrol::active(unit);
    if (!s || s->id!=unit->UniqueID || s->mode!=nxcontrol::Mode::Move || s->command ||
        s->dockMove || s->oreEscape || s->approachShot || s->braking ||
        !s->destination || !nx_cell_destination(car->Destination)) return false;
    const auto liveGoal=static_cast<CellClass*>(car->Destination)->MapCoords;
    const int now=Unsorted::CurrentFrame;
    if (s->progressFrame>now || now-s->progressFrame>=nxcontrol::RetryFrames) return false;
    const int x=unit->Location.X/256, y=unit->Location.Y/256;
    if (x==slot->coord_x/256 && y==slot->coord_y/256) return false;
    if (car->RadioLinks.Items) {
        for (int i=0;i<car->RadioLinks.Capacity;++i) if (car->RadioLinks.Items[i]) return false;
    }
    const CellStruct pos{short(x),short(y)};
    auto* c=MapClass::Instance->TryGetCellAt(pos);
    if (!c || !(c->MapCoords==pos)) return false;
    for (auto* obj=c->FirstObject;obj;obj=obj->NextObject) {
        if (nxprimary::kind(obj)!=AbstractType::Building || !obj->IsAlive ||
            obj->Health<=0 || !obj->IsOnMap || obj->InLimbo) continue;
        auto* b=static_cast<BuildingClass*>(obj);
        if (b->Owner!=h || !b->Type || !b->Type->UnitRepair) continue;
        const auto* shape=game_GetFoundation(b->Type,false);
        if (!shape) continue;
        const int bx=b->Location.X/256, by=b->Location.Y/256;
        bool current=false,observed=false,end=false;
        for (int i=0;i<256;++i) {
            if (shape[i].X==0x7fff && shape[i].Y==0x7fff) return current && !observed && !end;
            const int cx=bx+shape[i].X, cy=by+shape[i].Y;
            current|=cx==x && cy==y;
            observed|=cx==slot->coord_x/256 && cy==slot->coord_y/256;
            end|=(cx==s->destination->MapCoords.X && cy==s->destination->MapCoords.Y) ||
                 (cx==liveGoal.X && cy==liveGoal.Y);
        }
        return false;
    }
    return false;
}

static bool nx_control_command(TechnoClass* unit,NxCmdSlot* slot) {
    const auto kind=nxprimary::kind(unit);
    const auto reject=[&](const char* reason,ObjectClass* target=nullptr) {
        nxlog("CONTROL rejected frame=%d house=%d unit=%u uid=%u mission=%d reason=%s target=%u target_id=%d source=(%d,%d,%d) victim=(%d,%d,%d)",
            int(Unsorted::CurrentFrame),unit->Owner ? unit->Owner->ArrayIndex : -1,
            unsigned(unit),unit->UniqueID,slot->rtti_id,reason,slot->type_ptr,slot->is_naval,
            unit->Location.X,unit->Location.Y,unit->Location.Z,
            target ? target->Location.X : 0,target ? target->Location.Y : 0,target ? target->Location.Z : 0);
        return false;
    };
    const bool overload=slot->rtti_id==nxcontrol::OverloadAttackOpcode;
    const bool friendly=overload || slot->rtti_id==nxcontrol::ParasiteAttackOpcode;
    unsigned controllerId=0;
    if(!nxrunfire::living(unit))return reject("source-not-live");
    if(!nx_tactical_managed(unit->Owner))return reject("ownership");
    // Two infantry types use protected movement and focus orders in the
    // shipped maneuver rules. Yuri Prime has the YURITANK role. Keep the
    // ordinary infantry sentry path, and all live/ownership checks above.
    auto* infantry=kind==AbstractType::Infantry ? static_cast<InfantryClass*>(unit)->Type : nullptr;
    // Coordinated foot soldiers use the same range-limited fire order.
    // Require both identities and a live Techno. Terrain and movement
    // still use the existing per-kind rules.
    const bool infantryShot=infantry && slot->rtti_id==nxcontrol::StandAttackOpcode &&
        slot->heap_id && slot->is_naval && slot->type_ptr && nx_live_techno(slot->type_ptr);
    const bool controlledInfantry=infantry && (friendly || infantryShot || !strcmp(infantry->ID,"JUMPJET") ||
        ((!strcmp(infantry->ID,"YURIPR") || nxmagnet::armed(unit)) &&
         (slot->rtti_id==nxcontrol::MoveOpcode || slot->rtti_id==nxcontrol::AttackOpcode)));
    if(kind!=AbstractType::Unit && kind!=AbstractType::Aircraft && !controlledInfantry)
        return reject("source-kind");
    if(nx_active_own_depot_hold(unit,slot,kind))return reject("own-repair-in-progress");
    if(nx_crossing_depot_hold(unit,slot,kind))return reject("own-depot-crossing");
    const bool moving=slot->rtti_id==nxcontrol::MoveOpcode;
    const bool stationary=slot->rtti_id==nxcontrol::StandAttackOpcode;
    const bool magneticShot=!moving && !friendly && nxmagnet::armed(unit);
    const auto goal=nxhold::resolve(moving, slot->heap_id, slot->type_ptr, slot->coord_z,
        {slot->coord_x,slot->coord_y}, {unit->Location.X,unit->Location.Y});
    CellClass* destination=nullptr;ObjectClass* target=nullptr;bool terrainTarget=false;
    if(moving) {
        if(goal.x<0 || goal.y<0 || goal.x>=512*256 || goal.y>=512*256)return reject("goal-bounds");
        destination=MapClass::Instance->TryGetCellAt(CellStruct{short(goal.x/256),short(goal.y/256)});
        if(!destination)return reject("goal-cell");
    } else {
        auto* techno=nx_live_techno(slot->type_ptr);
        if(techno) {
            nxcontrol::State check;check.owner=unit->Owner;check.target=unsigned(techno);
            check.targetId=unsigned(slot->is_naval);check.friendlyOrder=friendly ? slot->rtti_id : 0;
            if(overload) {
                auto* controller=nxcaptive::controller(techno);
                if(!controller || techno==unit || controller==unit)return reject("overload-controller",techno);
                check.controllerId=controllerId=controller->UniqueID;
            }
            if(!nxrunfire::living(techno))return reject("target-not-live",techno);
            if(slot->is_naval && unsigned(slot->is_naval)!=techno->UniqueID)return reject("target-identity",techno);
            if(friendly ? !nxcontrol::objective(check) : !nxprimary::enemy(techno,unit->Owner))return reject("target-ownership",techno);
            if(!nxrunfire::weaponAllows(unit,techno))return reject("weapon",techno);
            if(stationary && !nxrunfire::inRange(unit,techno))return reject("range",techno);
            target=techno;
        } else {
            target=stationary ? nxcontrol::liveTree(slot->type_ptr,unsigned(slot->is_naval)) : nullptr;
            if(!target)return reject("target-missing");
            if(!nxcontrol::treeWeaponAllows(unit,target))return reject("tree-weapon",target);
            if(!nxcontrol::inRange(unit,target))return reject("tree-range",target);
            terrainTarget=true;
        }
    }
    if(!nxcontrol::install(unit))return reject("install");
    nx_maneuver_cancel(unit);nx_focus_release(unit);nx_sentry_release(unit);
    auto* previous=nxcontrol::active(unit);
    if(magneticShot && previous && previous->target==unsigned(target) && previous->targetId==target->UniqueID &&
       (previous->braking || previous->approachShot || (previous->mode==nxcontrol::Mode::StandAttack &&
        unit->CurrentMission==Mission::Attack && unit->Target==target)))return true;
    const bool waiting=moving && unit->Location.X/256==goal.x/256 && unit->Location.Y/256==goal.y/256;
    const bool same=previous && (moving ? previous->mode==nxcontrol::Mode::Move && previous->destination==destination :
        previous->mode==(stationary ? nxcontrol::Mode::StandAttack : nxcontrol::Mode::Attack) &&
        previous->target==unsigned(target) && previous->targetId==target->UniqueID &&
        previous->friendlyOrder==(friendly ? slot->rtti_id : 0) && previous->controllerId==controllerId);
    auto& s=nxcontrol::states[unit->UniqueID];const int now=Unsorted::CurrentFrame;
    s.unit=unit;s.owner=unit->Owner;s.id=unit->UniqueID;s.renewedFrame=now;
    s.approachShot=false;s.braking=false;
    s.dockMove=moving && !waiting && kind==AbstractType::Unit &&
        nxminerctl::beginDockEscape(static_cast<UnitClass*>(unit));
    // Replace the token even on a same-destination renewal. A new hold,
    // attack or non-escape route must invalidate the earlier handoff.
    s.oreEscape=moving && slot->heap_id && !slot->type_ptr && !slot->coord_z &&
        nx_ore_token(unsigned(slot->is_naval)) && nxcontrol::oreActor(unit) ? unsigned(slot->is_naval) : 0;
    s.oreEnded=false;s.oreHold=waiting && s.oreEscape;
    if(s.oreEscape)nxlog("NMIN escape-move f=%d h=%d u=%u token=%u hold=%d dock=%d",
        now,unit->Owner->ArrayIndex,s.id,s.oreEscape,int(s.oreHold),int(s.dockMove));
    if(moving) {
        // Each accepted Move explicitly cancels the previous moving-fire aim,
        // including a same-leg renewal that preserves healthy locomotion.
        // The caller may authorize its current valid aim with a following 7e.
        nxrunfire::locks.erase(unit->UniqueID);nxrunfire::setTarget(unit,nullptr);
    }
    if(!moving && nxcontrol::disc(unit))nxrunfire::locks.erase(unit->UniqueID);
    if(waiting) {
        // Explicit current-cell hold cancels an obsolete chase without a
        // cosmetic one-cell move or an unprotected Stop -> retaliation gap.
        if(s.mode==nxcontrol::Mode::Waiting && unit->CurrentMission==Mission::Sleep && !unit->Target &&
           !static_cast<FootClass*>(unit)->Destination)return true;
        s.command=true;nxcontrol::clearMotion(unit);nxcontrol::force(unit,Mission::Sleep);s.command=false;
        s.mode=nxcontrol::Mode::Waiting;s.target=0;s.targetId=0;s.terrainTarget=false;s.friendlyOrder=0;s.controllerId=0;s.destination=nullptr;s.issuedFrame=now;
        nxrunfire::locks.erase(unit->UniqueID);
        nxlog("CONTROL accepted uid=%u frame=%d mode=hold cell=(%d,%d)",unit->UniqueID,now,goal.x/256,goal.y/256);
        return true;
    }
    if(same) {
        // The engine drops Target after its FireOnce drain connects. That
        // does not release DrainTarget, and reissuing Attack restarts the beam.
        if(!moving && !terrainTarget && nxcontrol::disc(unit) && target && unit->DrainTarget==target &&
           static_cast<TechnoClass*>(target)->DrainingMe==unit)return true;
        if(!moving && unit->Target==target && unit->CurrentMission==Mission::Attack)return true;
        if(moving && unit->CurrentMission==Mission::Move && static_cast<FootClass*>(unit)->Destination &&
           (now-s.progressFrame<nxcontrol::RetryFrames || now-s.issuedFrame<nxcontrol::RetryFrames))return true;
    }
    s.mode=moving ? nxcontrol::Mode::Move : stationary ? nxcontrol::Mode::StandAttack : nxcontrol::Mode::Attack;
    if(stationary) {
        // Range-limited fire must also cancel a previous native chase whose
        // mission was already Attack. Works for Drive/Jumpjet via FootClass.
        s.command=true;nxcontrol::clearMotion(unit);s.command=false;
    }
    s.destination=destination;s.target=unsigned(target);s.targetId=target ? target->UniqueID : 0;s.terrainTarget=terrainTarget;s.friendlyOrder=friendly ? slot->rtti_id : 0;s.controllerId=controllerId;
    s.progressFrame=now;s.progressX=unit->Location.X;s.progressY=unit->Location.Y;
    if(magneticShot) {
        if(nxcontrol::inRange(unit,target)) {
            nxcontrol::brakeForShot(unit,s);
        } else {
            const auto loc=target->Location;
            s.destination=MapClass::Instance->TryGetCellAt(CellStruct{short(loc.X/256),short(loc.Y/256)});
            if(!s.destination)return reject("approach-cell",target);
            s.mode=nxcontrol::Mode::Move;s.approachShot=true;
            nxcontrol::issue(unit,s,2,nullptr,s.destination,loc.X,loc.Y);
        }
        return true;
    }
    nxcontrol::issue(unit,s,moving ? 2 : 1,target,destination,slot->coord_x,slot->coord_y);
    nxlog("CONTROL accepted uid=%u frame=%d mode=%s target=%u cell=(%d,%d)",unit->UniqueID,now,
        moving ? "move" : stationary ? "stand-attack" : "attack",s.targetId,slot->coord_x/256,slot->coord_y/256);
    return true;
}
