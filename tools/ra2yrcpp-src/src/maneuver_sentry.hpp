#pragma once
#include "native_range_bound.hpp"
#include "native_elevation_cache.hpp"
#include "native_acquisition_points.hpp"
// Per-unit pressure leases. A completed waypoint may fire in place but must
// never fall back to native Guard pursuit. No type-wide or speed changes.
namespace nxsentry {

// Building centers and the InRange foundation bonus are audited stock code.
// Read the current native size helpers, including custom mod foundations.
// Unknown code/coordinates stay in the unbounded original target scan.
inline bool stockBuildingRange() {
    static const unsigned char code_447AC0[]={0x56,0x57,0x8B,0xF9,0x6A,0x00,0x8B,0x8F,0x20,0x05,0x00,0x00,0xE8,0xCF,0x71,0x01,0x00,0x8B,0x8F,0x20,0x05,0x00,0x00,0x8B,0xF0,0xC1,0xE6,0x07,0x81,0xEE,0x80,0x00,0x00,0x00,0xE8,0xA9,0x71,0x01,0x00,0x81,0xC7,0x9C,0x00,0x00,0x00,0xC1,0xE0,0x07,0x8B,0x0F,0x2D,0x80,0x00,0x00,0x00,0x03,0xC8,0x8B,0x44,0x24,0x0C,0x8B,0x57,0x04,0x03,0xD6,0x8B,0xF0,0x8B,0x7F,0x08,0x89,0x0E,0x89,0x56,0x04,0x89,0x7E,0x08,0x5F,0x5E,0xC2,0x04,0x00};
    if(std::memcmp(reinterpret_cast<const void*>(0x447AC0),code_447AC0,sizeof(code_447AC0)))return false;
    static const unsigned char code_6F751E[]={0x8B,0x7D,0x0C,0x8B,0xCF,0x8B,0x07,0xFF,0x50,0x2C,0x83,0xF8,0x06,0x75,0x29,0x8B,0x8F,0x20,0x05,0x00,0x00,0x6A,0x00,0xE8,0x66,0x77,0xD6,0xFF,0x8B,0x8F,0x20,0x05,0x00,0x00,0x8B,0xD0,0x89,0x54,0x24,0x18,0xE8,0x45,0x77,0xD6,0xFF,0x8B,0x4C,0x24,0x18,0x03,0xC8,0xC1,0xE1,0x06,0x03,0xD9};
    if(std::memcmp(reinterpret_cast<const void*>(0x6F751E),code_6F751E,sizeof(code_6F751E)))return false;
    return true;
}
inline bool buildingRangeFacts(TechnoClass* target,CoordStruct& point,std::int64_t& bonus) {
    auto** table=*reinterpret_cast<void***>(target);
    if(table[0x48/4]!=reinterpret_cast<void*>(0x447AC0) ||
       table[0x50/4]!=reinterpret_cast<void*>(0x5F6B60) || !stockBuildingRange())return false;
    auto* type=static_cast<BuildingClass*>(target)->Type;
    if(!type)return false;
    // InRange consumes full EAX, not a narrowed short from a C++ declaration.
    using Height=int (__thiscall*)(BuildingTypeClass*,bool);
    using Width=int (__thiscall*)(BuildingTypeClass*);
    const int height=reinterpret_cast<Height>(0x45ECA0)(type,false);
    const int width=reinterpret_cast<Width>(0x45EC90)(type);
    if(width<=0 || height<=0 || width>32767 || height>32767)return false;
    using Coords=CoordStruct* (__thiscall*)(TechnoClass*,CoordStruct*);
    CoordStruct storage{};
    const auto* result=nxsellctl::vt<Coords>(target,0x48)(target,&storage);
    if(!result)return false;
    point=*result;bonus=(std::int64_t(width)+height)*64;
    return true;
}

static_assert(offsetof(BulletTypeClass,SubjectToElevation)==0x297);
static_assert(offsetof(BulletTypeClass,Arcing)==0x29B);
static_assert(offsetof(WeaponTypeClass,Range)==0xB4);
static_assert(offsetof(WeaponTypeClass,Projectile)==0xA0);
static_assert(offsetof(TechnoTypeClass,AirRangeBonus)==0x68C);
struct RangeBound {
    nxrange::Bound area;
    TechnoClass* source=nullptr;
    bool elevation=false,arcingElevation=false;
    nxelevation::Pass elevationPass;
    using Coords=CoordStruct* (__thiscall*)(TechnoClass*,CoordStruct*);
    explicit RangeBound(TechnoClass* u,bool vehicles=false) {
        // Ordinary infantry and audited ground-vehicle acquisition. Occupants,
        // transports, bunkers and unsupported sources retain the full scan.
        // Techno::InRange (6F7220) includes these extra range mechanisms.
        const auto kind=nxprimary::kind(u);
        const bool vehicle=vehicles && kind==AbstractType::Unit;
        if((kind!=AbstractType::Infantry && !vehicle) || u->Transporter ||
           u->BunkerLinkedItem || u->InOpenToppedTransport)return;
        // Both audited Infantry/Unit vtables call this Techno predicate.
        // An overridden predicate must not inherit its conservative bound.
        if((*reinterpret_cast<void***>(u))[0x3A8/4]!=reinterpret_cast<void*>(0x6F77B0))return;
        using Type=TechnoTypeClass* (__thiscall*)(TechnoClass*);
        using Occupy=bool (__thiscall*)(TechnoClass*);
        auto* type=nxsellctl::vt<Type>(u,0x84)(u);
        if(!type || type->OpenTopped || nxsellctl::vt<Occupy>(u,0x400)(u))return;
        using Air=bool (__thiscall*)(TechnoClass*);
        if(vehicle && (type->Naval || nxsellctl::vt<Air>(u,0x54)(u)))return;
        using Weapon=WeaponStruct* (__thiscall*)(TechnoClass*,int);
        using Range=int (__thiscall*)(TechnoClass*,int);
        std::int64_t largest=-1;
        for(int i=0;i<TechnoTypeClass::MaxWeapons;++i) {
            const auto* slot=nxsellctl::vt<Weapon>(u,0x3F8)(u,i);
            const auto* weapon=slot ? slot->WeaponType : nullptr;
            if(!weapon)continue;
            const auto* projectile=weapon->Projectile;
            // The audited non-arcing Infantry path in 6F77B0/6F7220
            // does not inspect Proximity (0x29F). DOGJUMP has this flag;
            // its native range still comes from the same live virtual helper.
            // Arcing infantry and proximity vehicles keep the old fallback.
            if(weapon->Range<0 || !projectile || (projectile->Arcing && !vehicle) ||
               (projectile->Proximity && vehicle))return;
            elevation|=projectile->SubjectToElevation && !projectile->Arcing;
            arcingElevation|=projectile->SubjectToElevation && projectile->Arcing;
            // The virtual range function includes current elite/attached-effect
            // modifiers. Phobos 0.4.0.2 hooks both it and InRange through the
            // same GetRangeWithModifiers function. Never use raw INI range.
            const int range=nxsellctl::vt<Range>(u,0x168)(u,i);
            if(range<0)return;
            largest=std::max(largest,std::int64_t(range));
        }
        if(largest<0)return;
        CoordStruct storage{};
        const auto* origin=nxsellctl::vt<Coords>(u,0x48)(u,&storage);
        if(!origin)return;
        source=u;
        area.x=origin->X;area.y=origin->Y;
        // AirRangeBonus can enlarge the selected weapon. CellRangefinding
        // snaps the source to a cell centre (less than one cell per axis).
        // Add two leptons for the engine's integer distance conversion.
        area.radius=largest+std::max(0,type->AirRangeBonus)+256+2;
        if(elevation || arcingElevation)elevationPass.prepare(u,*origin);
    }
    bool outside(TechnoClass* target) const {
        nxprofile::acquisitionCount(2);
        if(area.radius<0)return false;
        CoordStruct storage{};std::int64_t foundation=0;
        const bool building=nxprimary::kind(target)==AbstractType::Building;
        if(building && !buildingRangeFacts(target,storage,foundation))return false;
        const auto* point=building ? &storage : nxsellctl::vt<Coords>(target,0x48)(target,&storage);
        auto extent=area;extent.radius+=foundation;
        if(!point || !extent.outside(point->X,point->Y))return false;
        if(!elevation && !arcingElevation) {nxprofile::acquisitionCount(3);return true;}
        // Non-arcing InRange adds 6F6F60's native elevation bonus whenever
        // Projectile.SubjectToElevation (offset 297) is set. This also adds
        // the vertical component; raw weapon range alone is NOT a bound.
        // Share exact native results only inside this read-only scan, under
        // audited stock helpers and unchanged rule inputs. Unknown hooks and
        // custom objects still call the current native pair function.
        int bonus=0;
        if(elevation) {
            nxprofile::acquisitionCount(4);
            bonus=elevationPass.value(target,*point,false);
            if(bonus<0)return false;
        }
        if(arcingElevation) {
            nxprofile::acquisitionCount(5);
            // The arcing branch rejects horizontal distance > weapon range
            // plus 6F70E0's current elevation bonus (6F7453..6F7478).
            // Keep that exact native function, not a guessed ballistic radius.
            const int arcBonus=elevationPass.value(target,*point,true);
            if(arcBonus<0)return false;
            bonus=std::max(bonus,arcBonus);
        }
        auto expanded=extent;expanded.radius+=bonus;
        const bool pruned=expanded.outside(point->X,point->Y);
        if(pruned)nxprofile::acquisitionCount(3);
        return pruned;
    }
};
// Shared only while this synchronous tick has made no engine mutation. A new
// tick starts empty. Every mutating sentry entry point invalidates all nested
// scopes before calling the engine, including commands rejected by a hook.
struct AcquisitionIndex {
    struct Group {
        nxacquire::Points points;
        TechnoClass* representative=nullptr;
        CoordStruct position{};
        bool onFloor=false;
        std::int64_t foundation=0;
    };
    bool prepared=false;
    unsigned queries=0;
    std::map<int,Group> groups;
    std::vector<int> unchecked;
    AcquisitionIndex* previous=nullptr;
    static AcquisitionIndex*& current() {static AcquisitionIndex* value=nullptr;return value;}
    AcquisitionIndex():previous(current()) {current()=this;}
    ~AcquisitionIndex() {current()=previous;}
    AcquisitionIndex(const AcquisitionIndex&)=delete;
    static void invalidate() {
        for(auto* scan=current();scan;scan=scan->previous) {
            scan->prepared=false;scan->queries=0;
        }
    }
    void prepare() {
        groups.clear();unchecked.clear();
        auto* array=TechnoClass::Array.get();
        for(int i=0;i<array->Count;++i) {
            auto* target=array->Items[i];
            if(!nxrunfire::living(target))continue;
            CoordStruct point=target->Location;std::int64_t foundation=0;
            const bool building=nxprimary::kind(target)==AbstractType::Building;
            if(building ? !buildingRangeFacts(target,point,foundation) : !nxelevation::stockObject(target)) {
                unchecked.push_back(i);continue;
            }
            const bool onFloor=reinterpret_cast<nxelevation::Floor>(0x5F6B60)(target);
            const int key=onFloor ? nxelevation::level(point) : -129;
            auto& group=groups[key];
            if(!group.representative) {
                group.representative=target;group.position=point;group.onFloor=onFloor;
            }
            // One conservative maximum per elevation group can only admit
            // additional candidates; native range/weapon checks remain final.
            group.foundation=std::max(group.foundation,foundation);
            group.points.rows.push_back({point.X,point.Y,i});
        }
        for(auto& entry:groups)entry.second.points.sort();
        prepared=true;
    }
    bool candidates(const RangeBound& bound,std::vector<int>& output,bool& built) {
        built=false;
        if(bound.area.radius<0)return false;
        // A lone acquisition keeps the old direct scan, with no index build.
        if(++queries<2 || !nxelevation::stockCode())return false;
        const bool elevated=bound.elevation || bound.arcingElevation;
        if(elevated) {
            bound.elevationPass.initialize();
            if(!bound.elevationPass.enabled)return false;
        }
        if(!prepared) {prepare();built=true;}
        output=unchecked;
        for(const auto& entry:groups) {
            const auto& group=entry.second;
            auto area=bound.area;area.radius+=group.foundation;
            int bonus=0;
            // Under the audited helpers, floor/level difference fully defines
            // the bonus. Ask the original native helper for one real member;
            // do not approximate its integer or x87 arithmetic.
            if(elevated && group.onFloor && bound.elevationPass.onFloor) {
                if(bound.elevation)
                    bonus=bound.elevationPass.value(group.representative,group.position,false);
                if(bonus>=0 && bound.arcingElevation) {
                    const int arc=bound.elevationPass.value(group.representative,group.position,true);
                    bonus=arc<0 ? -1 : std::max(bonus,arc);
                }
            }
            if(bonus<0)area.radius=-1;else area.radius+=bonus;
            group.points.append(area,output);
        }
        // Preserve first-legal engine-array order, including custom objects.
        std::sort(output.begin(),output.end());
        return true;
    }
};
constexpr int LeaseFrames=120;
constexpr int StallRetryFrames=120;
struct State {
    TechnoClass* unit; unsigned id; HouseClass* owner; int expiry,issuedFrame=0;
    int progressFrame=0,progressX=0,progressY=0,retryLogFrame=-10000;
    bool moving=false, command=false, holdFire=false; AbstractClass* destination=nullptr;
};
static std::map<unsigned,State> states;
using SetTarget=void (__thiscall*)(TechnoClass*,AbstractClass*);
using SetDestination=void (__thiscall*)(TechnoClass*,AbstractClass*,bool);
using OverrideMission=void (__thiscall*)(TechnoClass*,Mission,TechnoClass*,AbstractClass*);
struct Originals {SetTarget target;SetDestination destination;OverrideMission overrideMission;};
static std::map<void**,Originals> originals;
inline State* active(TechnoClass* u) {
    auto it=states.find(u->UniqueID);
    if(it==states.end())return nullptr;
    auto& s=it->second;const int now=Unsorted::CurrentFrame;
    if(s.unit!=u || s.owner!=u->Owner || nx_gas_owned(u) || nx_magnetic_motion(u) || !nx_tactical_managed(u->Owner) ||
       now<s.expiry-LeaseFrames)return nullptr;
    return &s;
}
inline bool canFire(TechnoClass* u,TechnoClass* t,const RangeBound* bound=nullptr) {
    if(!nxrunfire::living(t) || !nxprimary::enemy(t,u->Owner))return false;
    // Both are read-only native predicates. Distant units cannot be chosen;
    // reject them before the full CanFire chain (armor, targeting and mods).
    // Still scan in engine-array order on every original simulation frame.
    const bool pruned=bound && bound->outside(t);
    const bool result=!pruned && nxrunfire::inRange(u,t) && nxrunfire::weaponAllows(u,t);
    static const bool verify=[] {
        const char* flag=std::getenv("RA2AI_VERIFY_SENTRY_RANGES");
        return flag && flag[0]=='1';
    }();
    if(verify) {
        const bool original=nxrunfire::weaponAllows(u,t) && nxrunfire::inRange(u,t);
        static unsigned long long decisions=0,mismatches=0,prunedCount=0;
        static int nextLog=0;
        ++decisions;
        prunedCount+=pruned;
        if(result!=original) {
            ++mismatches;
            using Type=TechnoTypeClass* (__thiscall*)(TechnoClass*);
            using Select=int (__thiscall*)(TechnoClass*,AbstractClass*);
            using Range=int (__thiscall*)(TechnoClass*,int);
            auto* sourceType=nxsellctl::vt<Type>(u,0x84)(u);
            auto* targetType=nxsellctl::vt<Type>(t,0x84)(t);
            const int selected=nxsellctl::vt<Select>(u,0x2E4)(u,t);
            const int selectedRange=selected>=0 && selected<TechnoTypeClass::MaxWeapons ?
                nxsellctl::vt<Range>(u,0x168)(u,selected) : -1;
            nxlog("NSENTRY mismatch frame=%d unit=%u target=%u original=%d result=%d pruned=%d bound=%lld origin=(%lld,%lld) source=%s pos=(%d,%d,%d) victim=%s pos=(%d,%d,%d) weapon=%d range=%d after_range=%d",
                  int(Unsorted::CurrentFrame),u->UniqueID,t->UniqueID,int(original),int(result),int(pruned),
                  bound ? static_cast<long long>(bound->area.radius) : -1LL,
                  bound ? static_cast<long long>(bound->area.x) : 0LL,
                  bound ? static_cast<long long>(bound->area.y) : 0LL,
                  sourceType ? sourceType->ID : "?",u->Location.X,u->Location.Y,u->Location.Z,
                  targetType ? targetType->ID : "?",t->Location.X,t->Location.Y,t->Location.Z,
                  selected,selectedRange,int(nxrunfire::inRange(u,t)));
        }
        if(int(Unsorted::CurrentFrame)>=nextLog) {
            nxlog("NSENTRY parity decisions=%llu mismatches=%llu pruned=%llu",decisions,mismatches,prunedCount);
            decisions=mismatches=prunedCount=0;nextLog=int(Unsorted::CurrentFrame)+300;
        }
        return original;
    }
    return result;
}
static void __fastcall setTarget(TechnoClass* u,void*,AbstractClass* target) {
    AcquisitionIndex::invalidate();
    auto* s=active(u);
    if(s && target && (s->moving || s->holdFire || !canFire(u,nx_live_techno(unsigned(target)))))target=nullptr;
    originals.at(*reinterpret_cast<void***>(u)).target(u,target);
}
static void __fastcall setDestination(TechnoClass* u,void*,AbstractClass* destination,bool force) {
    AcquisitionIndex::invalidate();
    auto* s=active(u);
    // While moving, target acquisition is disabled and native pathing may
    // adjust intermediate destinations. Only a stationary lease clamps them.
    if(s && destination && !s->command && !s->moving)return;
    originals.at(*reinterpret_cast<void***>(u)).destination(u,destination,force);
}
static void __fastcall overrideMission(TechnoClass* u,void*,Mission mission,TechnoClass* target,AbstractClass* destination) {
    AcquisitionIndex::invalidate();
    auto* s=active(u);
    // ReceiveDamage retaliates through MissionClass::OverrideMission, which
    // clears the movement destination even when SetTarget rejects its victim.
    // Preserve the accepted protected move instead of replacing it with Attack.
    // Explicit ordinary orders release this unit's lease before execution.
    if(s && s->moving && !s->command && mission==Mission::Attack)return;
    originals.at(*reinterpret_cast<void***>(u)).overrideMission(u,mission,target,destination);
}
inline bool install(TechnoClass* u) {
    AcquisitionIndex::invalidate();
    auto** table=*reinterpret_cast<void***>(u);
    if(originals.count(table))return true;
    constexpr unsigned m=0x1F4/4,t=0x3C8/4,d=0x480/4;
    DWORD old=0;
    if(!VirtualProtect(table+m,(d-m+1)*sizeof(void*),PAGE_READWRITE,&old))return false;
    originals[table]={reinterpret_cast<SetTarget>(table[t]),reinterpret_cast<SetDestination>(table[d]),reinterpret_cast<OverrideMission>(table[m])};
    table[m]=reinterpret_cast<void*>(&overrideMission);
    table[t]=reinterpret_cast<void*>(&setTarget);table[d]=reinterpret_cast<void*>(&setDestination);
    DWORD ignored=0;VirtualProtect(table+m,(d-m+1)*sizeof(void*),old,&ignored);
    return true;
}
inline void issue(TechnoClass* u,int mission,TechnoClass* target=nullptr,int x=0,int y=0) {
    AcquisitionIndex::invalidate();
    auto* s=active(u);if(s)s->command=true;
    if(s)s->issuedFrame=Unsorted::CurrentFrame;
    NxEventClass e{};e.Type=4;e.HouseIndex=u->Owner->ArrayIndex;
    game_TargetCtor(&e.Data.Mega.Whom,u);e.Data.Mega.Mission=mission;
    if(target)game_TargetCtor(&e.Data.Mega.Target,target);
    if(mission==2) {e.Data.Mega.Destination.m_ID=x/256+1000*(y/256);e.Data.Mega.Destination.m_RTTI=11;}
    e.Data.Mega.Follow.m_ID=e.Data.Mega.Whom.m_ID;
    game_EventExecute(&e);
    if(s)s->command=false;
}
inline void stop(TechnoClass* u,State& s) {
    AcquisitionIndex::invalidate();
    s.moving=false;s.destination=nullptr;
    nxrunfire::setTarget(u,nullptr);
    originals.at(*reinterpret_cast<void***>(u)).destination(u,nullptr,true);
    // Same invalidation as native FootClass::EnterIdleMode (4D5660). A
    // locomotor stop alone can keep the old Attack's queued cell directions.
    static_cast<FootClass*>(u)->PathDirections[0]=-1;
    // Walk's Stop_Moving clears its final destination but lets an existing
    // Head_To_Coord finish. Release that reserved step before Clear_Coords,
    // as native FootClass cleanup (4DB260) does, so a protected retreat can
    // reverse immediately instead of completing the old attack approach.
    auto* loco=static_cast<FootClass*>(u)->Locomotor.operator->();
    using IsMoving=bool (__stdcall*)(ILocomotion*);
    if(loco && reinterpret_cast<IsMoving>((*reinterpret_cast<void***>(loco))[0x10/4])(loco)) {
        auto** lt=*reinterpret_cast<void***>(loco);
        using Unmark=void (__stdcall*)(ILocomotion*,int);
        using ClearCoords=void (__stdcall*)(ILocomotion*);
        reinterpret_cast<Unmark>(lt[0x9C/4])(loco,0);
        reinterpret_cast<ClearCoords>(lt[0xB0/4])(loco);
    }
    // MegaMission Stop is queued. Cancel locomotion before ForceMission
    // starts another Move and clears that queued Stop.
    using StopMoving=bool (__thiscall*)(FootClass*);
    auto** table=*reinterpret_cast<void***>(u);
    reinterpret_cast<StopMoving>(table[0x500/4])(static_cast<FootClass*>(u));
    // Stop cancels locomotion; Sleep suppresses native acquisition/pursuit.
    issue(u,13);issue(u,0);
}
inline void tick() {
    AcquisitionIndex scan;
    for(auto it=states.begin();it!=states.end();) {
        auto& s=it->second;auto* u=nx_live_techno(unsigned(s.unit));
        if(!u || u->UniqueID!=s.id || u->Owner!=s.owner || !nxrunfire::living(u) || nx_gas_owned(u) || nx_magnetic_motion(u)) {it=states.erase(it);continue;}
        if(!active(u)) {
            // Expired leases leave no attack/chase behind. A new ordinary
            // command explicitly releases the lease before its own event.
            if(nx_tactical_managed(u->Owner))stop(u,s);
            it=states.erase(it);continue;
        }
        if(s.moving && std::hypot(double(u->Location.X-s.progressX),double(u->Location.Y-s.progressY))>=16) {
            s.progressX=u->Location.X;s.progressY=u->Location.Y;
            s.progressFrame=Unsorted::CurrentFrame;
        }
        // A late Python refresh must not cancel an already accepted waypoint
        // halfway through. Keep the no-acquisition protection for that Move;
        // once it finishes, it keeps firing only in range until replaced.
        // Ordinary higher-priority orders release the lease before execution.
        if(s.moving && Unsorted::CurrentFrame>s.expiry &&
           !(u->CurrentMission==Mission::Move && static_cast<FootClass*>(u)->Destination)) {
            stop(u,s);
        }
        // MegaMission queues the next mission; it need not become current in
        // the command's simulation frame. Do not cancel that pending move.
        if(s.moving && (Unsorted::CurrentFrame-s.issuedFrame<=10 ||
           u->CurrentMission==Mission::Move && static_cast<FootClass*>(u)->Destination)) {++it;continue;}
        if(s.moving)stop(u,s);
        if(s.holdFire) {
            if(u->Target || u->CurrentMission!=Mission::Sleep)stop(u,s);
            ++it;continue;
        }
        auto* target=nx_live_techno(unsigned(u->Target));
        {
            nxprofile::AcquisitionScope profile(3);
            if(target && !canFire(u,target)) {stop(u,s);target=nullptr;}
        }
        if(!target) {
            // Native range and target legality are rechecked every simulation
            // frame; a departing target is released without a single chase.
            const RangeBound bound=[&] {
                nxprofile::AcquisitionScope profile(4);
                return RangeBound(u);
            }();
            {
                nxprofile::AcquisitionScope profile(5);
                std::vector<int> candidates;bool built=false;
                static bool enabled=true;
                const bool indexed=enabled && scan.candidates(bound,candidates,built);
                if(indexed) {
                    for(int i:candidates) {
                        nxprofile::acquisitionCount(1);
                        auto* v=TechnoClass::Array->Items[i];
                        if(canFire(u,v,&bound)) {target=v;break;}
                    }
                } else {
                    for(int i=0;i<TechnoClass::Array->Count;++i) {
                        nxprofile::acquisitionCount(1);
                        auto* v=TechnoClass::Array->Items[i];
                        if(canFire(u,v,&bound)) {target=v;break;}
                    }
                }
                static const bool verify=[] {
                    const auto* flag=std::getenv("RA2AI_VERIFY_ACQUISITION_INDEX");
                    return flag && flag[0]=='1';
                }();
                if(verify) {
                    TechnoClass* expected=nullptr;
                    // Full original scan, without either broad-phase bound.
                    for(int i=0;i<TechnoClass::Array->Count;++i) {
                        auto* v=TechnoClass::Array->Items[i];
                        if(canFire(u,v)) {expected=v;break;}
                    }
                    struct Counts {unsigned long long decisions=0,indexed=0,candidates=0,full=0,builds=0,mismatches=0;int next=0;};
                    static std::map<int,Counts> counts;
                    auto& row=counts[u->Owner->ArrayIndex];
                    ++row.decisions;row.indexed+=indexed;row.candidates+=indexed ? candidates.size() : TechnoClass::Array->Count;
                    row.full+=TechnoClass::Array->Count;row.builds+=built;
                    if(target!=expected) {
                        ++row.mismatches;enabled=false;
                        nxlog("NSENTRY_INDEX mismatch frame=%d house=%d source=%u result=%u expected=%u indexed=%d",
                            int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,u->UniqueID,
                            target ? target->UniqueID : 0,expected ? expected->UniqueID : 0,int(indexed));
                    }
                    if(int(Unsorted::CurrentFrame)>=row.next) {
                        nxlog("NSENTRY_INDEX parity house=%d decisions=%llu indexed=%llu candidates=%llu full=%llu builds=%llu mismatches=%llu",
                            u->Owner->ArrayIndex,row.decisions,row.indexed,row.candidates,row.full,row.builds,row.mismatches);
                        row=Counts{};row.next=int(Unsorted::CurrentFrame)+300;
                    }
                    // Diagnostic-only type coverage: verify that newly
                    // admitted DOG searches actually use the index and match
                    // the complete native-array scan, including no target.
                    struct TypeCounts {unsigned long long decisions=0,bounded=0,indexed=0,candidates=0,full=0,selected=0,mismatches=0;int next=0;};
                    static std::map<std::pair<int,std::string>,TypeCounts> typeCounts;
                    using Type=TechnoTypeClass* (__thiscall*)(TechnoClass*);
                    const auto* sourceType=nxsellctl::vt<Type>(u,0x84)(u);
                    const std::string name=sourceType ? sourceType->ID : "?";
                    auto& typed=typeCounts[{u->Owner->ArrayIndex,name}];
                    ++typed.decisions;typed.bounded+=bound.area.radius>=0;typed.indexed+=indexed;
                    typed.candidates+=indexed ? candidates.size() : TechnoClass::Array->Count;
                    typed.full+=TechnoClass::Array->Count;typed.selected+=expected!=nullptr;
                    typed.mismatches+=target!=expected;
                    if(int(Unsorted::CurrentFrame)>=typed.next) {
                        nxlog("NSENTRY_INDEX_TYPE parity frame=%d house=%d type=%s decisions=%llu bounded=%llu indexed=%llu candidates=%llu full=%llu selected=%llu mismatches=%llu",
                            int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,name.c_str(),typed.decisions,typed.bounded,typed.indexed,typed.candidates,typed.full,typed.selected,typed.mismatches);
                        typed=TypeCounts{};typed.next=int(Unsorted::CurrentFrame)+300;
                    }
                    target=expected;
                }
            }
            if(target)issue(u,1,target);
            else if(u->CurrentMission!=Mission::Sleep)stop(u,s);
        }
        ++it;
    }
}
}
static void nx_sentry_release(TechnoClass* u) {nxsentry::states.erase(u->UniqueID);}
static bool nx_sentry_command(TechnoClass* u,NxCmdSlot* slot) {
    auto reject=[&](const char* reason) {
        nxlog("SENTRY rejected frame=%d house=%d unit=%u uid=%u mission=%d reason=%s health=%d alive=%d onmap=%d limbo=%d warped=%d defeated=%d",
            int(Unsorted::CurrentFrame),slot->house_index,unsigned(u),u ? u->UniqueID : 0,
            slot->rtti_id,reason,u ? u->Health : 0,u ? int(u->IsAlive) : 0,
            u ? int(u->IsOnMap) : 0,u ? int(u->InLimbo) : 0,u ? int(u->BeingWarpedOut) : 0,
            u && u->Owner ? int(u->Owner->Defeated) : 0);
        return false;
    };
    if(!nxrunfire::living(u))return reject("source-not-live");
    if(!nx_tactical_managed(u->Owner))return reject("ownership");
    if(nxprimary::kind(u)!=AbstractType::Infantry)return reject("source-kind");
    if(!nxsentry::install(u))return reject("install");
    const bool moving=slot->rtti_id==0x79;
    const bool holdFire=!slot->type_ptr && slot->is_naval==0x5146;
    CellClass* destination=nullptr;
    if(moving) {
        if(slot->coord_x<0 || slot->coord_y<0 || slot->coord_x>=512*256 || slot->coord_y>=512*256)return reject("goal-bounds");
        destination=MapClass::Instance->TryGetCellAt(CellStruct{short(slot->coord_x/256),short(slot->coord_y/256)});
        if(!destination)return reject("goal-cell");
    }
    nx_maneuver_cancel(u);nx_focus_release(u);
    auto old=nxsentry::states.find(u->UniqueID);
    const bool same=old!=nxsentry::states.end() && nxsentry::active(u) && old->second.moving==moving &&
        old->second.holdFire==holdFire &&
        (!moving || old->second.destination==destination && u->CurrentMission==Mission::Move);
    auto& s=nxsentry::states[u->UniqueID];
    s.unit=u;s.id=u->UniqueID;s.owner=u->Owner;s.expiry=Unsorted::CurrentFrame+nxsentry::LeaseFrames;
    s.holdFire=holdFire;
    if(same && moving) {
        const int now=Unsorted::CurrentFrame;
        // Lease renewal is not movement progress. A real stopped Move must
        // eventually ask the engine for a new path to the same legal endpoint;
        // healthy movement and recent retries keep their existing path.
        if(now-s.progressFrame<nxsentry::StallRetryFrames || now-s.issuedFrame<nxsentry::StallRetryFrames)return true;
        if(now-s.retryLogFrame>=600) {
            nxlog("SENTRY stalled retry: uid=%u frame=%d cell=(%d,%d)",u->UniqueID,now,slot->coord_x/256,slot->coord_y/256);
            s.retryLogFrame=now;
        }
    }
    if(moving) {
        const bool interrupt=!same && (u->CurrentMission!=Mission::Move || u->Target);
        if(interrupt) {
            // MegaMission queues Move behind the current Attack. While taking
            // tower fire that attack can persist until the ten-frame pending
            // window ends, after which tick() returns to firing in place.
            // Cancel the old attack before starting this protected move.
            nxsentry::stop(u,s);
        }
        s.moving=true;s.destination=destination;
        s.progressFrame=Unsorted::CurrentFrame;s.progressX=u->Location.X;s.progressY=u->Location.Y;
        nxrunfire::setTarget(u,nullptr);nxsentry::issue(u,2,nullptr,slot->coord_x,slot->coord_y);
        if(interrupt) {
            using ForceMission=void (__thiscall*)(MissionClass*,Mission);
            auto** table=*reinterpret_cast<void***>(u);
            reinterpret_cast<ForceMission>(table[0x1F0/4])(u,Mission::Move);
            // Reapply after ForceMission: assigning the endpoint while Attack
            // is current can leave the locomotor's old approach still running.
            nxsentry::originals.at(table).destination(u,destination,true);
        }
    } else {
        if(!same)nxsentry::stop(u,s);
        auto* target=nx_live_techno(slot->type_ptr);
        if(target && (!slot->is_naval || unsigned(slot->is_naval)==target->UniqueID) &&
           nxsentry::canFire(u,target) && (u->Target!=target || u->CurrentMission!=Mission::Attack))nxsentry::issue(u,1,target);
    }
    return true;
}
