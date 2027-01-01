#pragma once
#define NX_PATHS_ONLY
#include "starting_land.hpp"
#undef NX_PATHS_ONLY
namespace nxmagnet {
// Inspect the current weapon slots. Veteran weapons and MOD units need
// not have TELE as their type ID or configured alias.
inline bool armed(TechnoClass* unit) {
    const auto kind=nxprimary::kind(unit);
    if(kind!=AbstractType::Unit && kind!=AbstractType::Infantry && kind!=AbstractType::Aircraft)return false;
    using Get=WeaponStruct* (__thiscall*)(TechnoClass*,int);
    auto get=nxsellctl::vt<Get>(unit,0x3F8);
    for(int i=0;i<2;++i) {
        auto* entry=get(unit,i);
        auto* weapon=entry ? entry->WeaponType : nullptr;
        if(weapon && weapon->Warhead && weapon->Warhead->IsLocomotor)return true;
    }
    return false;
}
// Only a MOD that switches magnetic release on/off between columns
// needs a geographic check in the engine. All clients use the same land
// query as the host, without consulting host-only process state.
static std::vector<std::pair<HouseClass*,HouseClass*>> links;
static bool surveyed=false;
inline bool together(HouseClass* owner) {
    if(!nxsellctl::ai(owner))return false;
    if(!surveyed) {
        links.clear();
        int count=0;bool ready=true;
        startingland::survey([&](HouseClass*,int,CellStruct,bool known){++count;ready&=known;},
            [](unsigned a,unsigned b){links.emplace_back(reinterpret_cast<HouseClass*>(a),reinterpret_cast<HouseClass*>(b));});
        surveyed=ready && count>0;
        if(!surveyed)return false;
    }
    auto mutual=[](HouseClass* a,HouseClass* b){return nxsuper::allied(a,b)&&nxsuper::allied(b,a);};
    std::set<HouseClass*> group{owner};
    for(size_t prior=0;prior!=group.size();) {
        prior=group.size();
        for(auto [a,b]:links)if(group.count(a)!=group.count(b)&&mutual(a,b)){
            group.insert(a);group.insert(b);
        }
    }
    for(auto* h:group)if(h!=owner && nxsellctl::ai(h) && mutual(owner,h))return true;
    return false;
}
inline bool releasePolicy(HouseClass* owner,const char* id) {
    const char* path=nxtoy::maneuverFile(owner);
    auto role=nxini::read(owner->Type->ID,id,"",path);
    if(role.empty())role=nxini::read("Default",id,"",path);
    if(role=="NEST_ONLY")return together(owner);
    if(role=="SOLO_ONLY")return !together(owner);
    return role=="YURITANK" || role=="NESTMOV";
}
struct Lift {
    unsigned victim=0;
    CoordStruct last{}, origin{};
    bool enabled=false;
    int drift=0;
    int released=-1;
    bool moved=false;
    CellStruct landing{};
};
static std::map<int,Lift> lifts;
inline bool holding(const TechnoClass* unit) {
    auto it=lifts.find(unit->UniqueID);
    return it!=lifts.end() && it->second.enabled;
}

inline bool obstruction(CellStruct p,FootClass* victim,TechnoClass* mag) {
    auto* c=MapClass::Instance->TryGetCellAt(p);
    if(!c)return false;
    if((c->LandType==LandType::Water && !c->ContainsBridge() && !nxsuper::type(victim)->Naval)
            || c->LandType==LandType::Rock || c->LandType==LandType::Wall)return true;
    for(auto* obj=c->GetContent();obj;obj=obj->NextObject) {
        if(obj==victim || obj==mag || !obj->IsAlive || obj->InLimbo)continue;
        auto kind=nxprimary::kind(obj);
        if(kind==AbstractType::Terrain || kind==AbstractType::Building || kind==AbstractType::Unit ||
           kind==AbstractType::Infantry)return true;
        if(kind==AbstractType::Aircraft) {
            using Height=int(__thiscall*)(ObjectClass*);
            if(nxsellctl::vt<Height>(static_cast<AircraftClass*>(obj),0x1C8)(obj)<=0)return true;
        }
    }
    return false;
}
// The tank loses the beam before it starts its final fall. Track the
// two generations by ID, never by a pointer saved across a destruction.
inline bool canIntercept(UnitClass* mag,UnitClass* victim,CellStruct dest) {
    // Tested timing is for a stationary Drive vehicle and at most a 45 degree
    // turn on flat land. A different speed or turn rate can kill BOTH.
    if(!mag->Type || mag->Type->Speed!=12 || mag->Type->ROT!=5 ||
       mag->SpeedMultiplier!=1.0 || mag->Veterancy.IsVeteran() || mag->Veterancy.IsElite() ||
       mag->OnBridge || victim->OnBridge || mag->PrimaryFacing.IsRotating() ||
       mag->Location.X%256!=128 || mag->Location.Y%256!=128 ||
       mag->IsBeingManipulated || mag->IsFallingDown || mag->BeingWarpedOut ||
       !victim->Type || victim->Type->Naval)return false;
    CellStruct from{short(mag->Location.X/256),short(mag->Location.Y/256)};
    const int dx=dest.X-from.X,dy=dest.Y-from.Y;
    if(std::abs(dx)!=1 || std::abs(dy)!=1)return false;
    const int face=mag->PrimaryFacing.Current().Raw;
    const int aim=dx>0?(dy<0?1:3):(dy<0?7:5);
    const int turn=std::abs(face/8192-aim);
    if(face%8192 || (turn!=0 && turn!=1 && turn!=7))return false;
    auto* a=MapClass::Instance->TryGetCellAt(from);
    auto* b=MapClass::Instance->TryGetCellAt(dest);
    if(!a || !b || a->SlopeIndex || b->SlopeIndex || a->Level!=b->Level ||
       a->ContainsBridge() || b->ContainsBridge() || b->LandType==LandType::Water ||
       b->LandType==LandType::Rock || b->LandType==LandType::Wall)return false;
    return !obstruction(dest,victim,mag);
}

inline void intercept(int id,Lift& lift,int frame) {
    UnitClass *mag=nullptr,*victim=nullptr;
    auto* units=UnitClass::Array.get();
    if(!units){lift.enabled=false;return;}
    for(auto* unit:*units) {
        if(!unit)continue;
        if(unit->UniqueID==id)mag=unit;
        if(unit->UniqueID==lift.victim)victim=unit;
    }
    if(frame-lift.released>64 || !nxsuper::live(mag) || !nxsuper::live(victim) ||
       !nx_tactical_managed(mag->Owner) || !nxsuper::enemy(mag->Owner,victim->Owner)) {
        lift.enabled=false;return;
    }
    if(lift.moved)return;
    const auto p=victim->Location;
    const int dz=p.Z-lift.last.Z;
    lift.last=p;
    // While being pulled a unit drifts sideways. Only count a descent
    // that has settled on the selected cell and follows normal gravity.
    if(dz>=-9 || p.X!=lift.landing.X*256+128 || p.Y!=lift.landing.Y*256+128)return;
    int eta=0,rate=dz;
    for(int z=p.Z-mag->Location.Z;z>0 && eta<50;++eta)z+=--rate;
    const int lead=mag->PrimaryFacing.Current().Raw%16384==0 ? 16 : 11;
    if(eta!=lead || !canIntercept(mag,victim,lift.landing))return;
    // Normal move only. Let the engine resolve the collision. Claiming
    // the cell a few frames earlier would put us under the falling tank.
    lift.moved=true;
    nxsentry::issue(mag,2,nullptr,p.X,p.Y);
    nxlog("MAGNETRON intercept f=%d mag=%u victim=%u cell=%d,%d z=%d dz=%d eta=%d",frame,
          mag->UniqueID,victim->UniqueID,lift.landing.X,lift.landing.Y,p.Z-mag->Location.Z,dz,eta);
}

inline void tick() {
    // Use the same movement-fire rule for engine orders, player targeting and
    // the AI. Apply it after the scenario's unit types have been loaded.
    static int lastFrame=-1;
    static UnitTypeClass** typeItems=nullptr;
    static int typeCount=-1;
    const int frame=nxsuper::now();
    if(frame<lastFrame) {typeCount=-1;lifts.clear();links.clear();surveyed=false;}
    lastFrame=frame;
    auto* types=UnitTypeClass::Array.get();
    if(types && (types->Items!=typeItems || types->Count!=typeCount)) {
        typeItems=types->Items;typeCount=types->Count;
        for(auto* type:*types) {
            if(type && nxroles::is(type->ID,"TELE")) {
                type->OpportunityFire=false;
            }
        }
    }
    std::set<int> active;
    auto scan=[&](auto* group) {
      if(!group)return;
      for(auto* victim:*group) {
        // Attribute the beam to the unit actually applying the locomotor.
        auto* source = victim ? victim->LocomotorSource : nullptr;
        if(!source)continue;
        auto* mag=static_cast<TechnoClass*>(source);
        if(!nxsuper::live(mag) || !nx_tactical_managed(mag->Owner) ||
                !armed(mag) || !nxsuper::enemy(mag->Owner,victim->Owner))continue;
        active.insert(mag->UniqueID);
        auto& lift=lifts[mag->UniqueID];
        if(lift.victim!=victim->UniqueID) {
            auto* type=nxsuper::type(mag);
            lift={victim->UniqueID,victim->Location,mag->Location,type && releasePolicy(mag->Owner,type->ID),0};
            if(lift.enabled) {
                // Replaying yesterday's accepted attack or a new formation
                // waypoint severs MagneticBeam before horizontal travel starts.
                nx_control_release(mag);nx_sentry_release(mag);nx_focus_release(mag);
                nxlog("MAGNETRON lift f=%d mag=%u victim=%u source=%d,%d",frame,mag->UniqueID,victim->UniqueID,
                      mag->Location.X,mag->Location.Y);
            }
        }
        if(lift.released>=0)continue;
        if(lift.enabled)lift.drift=std::max({lift.drift,std::abs(mag->Location.X-lift.origin.X),
                                            std::abs(mag->Location.Y-lift.origin.Y)});
        const auto pos=victim->Location;
        CellStruct next{short((pos.X+pos.X-lift.last.X)/256),short((pos.Y+pos.Y-lift.last.Y)/256)};
        lift.last=pos;
        using Height=int(__thiscall*)(ObjectClass*);
        if(!lift.enabled || nxsellctl::vt<Height>(victim,0x1C8)(victim)<=0)continue;
        if(obstruction({short(pos.X/256),short(pos.Y/256)},victim,mag) || obstruction(next,victim,mag)) {
            nx_control_release(mag);nx_sentry_release(mag);nx_focus_release(mag);
            nxrunfire::setTarget(mag,nullptr);
            using Force=void(__thiscall*)(MissionClass*,Mission);
            nxsellctl::vt<Force>(mag,0x1F0)(mag,Mission::Guard);
            lift.enabled=false;
            nxlog("MAGNETRON drop f=%d mag=%u victim=%u cell=%d,%d source-drift=%d",frame,mag->UniqueID,
                  victim->UniqueID,next.X,next.Y,lift.drift);
            continue;
        }
        if(lift.drift || pos.Z-mag->Location.Z<350 || nxprimary::kind(victim)!=AbstractType::Unit ||
           nxprimary::kind(mag)!=AbstractType::Unit)continue;
        CellStruct dest{short(pos.X/256),short(pos.Y/256)};
        if(!canIntercept(static_cast<UnitClass*>(mag),static_cast<UnitClass*>(static_cast<FootClass*>(victim)),dest))continue;
        lift.released=frame;lift.landing=dest;
        nx_control_release(mag);nx_sentry_release(mag);nx_focus_release(mag);
        nxrunfire::setTarget(mag,nullptr);
        nxcontrol::force(mag,Mission::Guard);
        nxlog("MAGNETRON diagonal f=%d mag=%u victim=%u cell=%d,%d",frame,mag->UniqueID,
              victim->UniqueID,dest.X,dest.Y);
      }
    };
    scan(UnitClass::Array.get());
    scan(AircraftClass::Array.get());
    for(auto it=lifts.begin();it!=lifts.end();) {
        auto& lift=it->second;
        if(lift.released>=0)intercept(it->first,lift,frame);
        if(lift.released>=0 ? !lift.enabled : !active.count(it->first))it=lifts.erase(it);else ++it;
    }
}
} // namespace nxmagnet
