#pragma once

// Per-house permission at the native auto-target disguise gate. Do not mutate
// target disguises or shared TechnoType::DetectDisguise (which affect humans).
static bool nx_disguise_hook_ready();
namespace nxcontrol { inline bool hostileRepair(TechnoClass*,AbstractClass*,bool); }
namespace nxdisguise {
struct HouseTier { HouseClass* house; int tier; };
static std::map<DWORD, HouseTier> tiers;
// ASCII public INI names for all modders. Original lobby difficulty, then feature.
static constexpr const char* Section="YiYanDZhen";
static bool enabled[3][3]{{true,true,true},{true,true,true},{true,true,true}};
static FILETIME stamp{};
static bool haveStamp = false;
static int configFrame = -10000;

inline void registerHouse(HouseClass* h, int tier) {
    tiers[h->UniqueID] = {h, tier}; // original lobby tier, before normalization
    nxlog("NDISGUISE house=%d lobby-tier=%d", h->ArrayIndex, tier);
}
inline void readConfig() {
    const int now = static_cast<int>(Unsorted::CurrentFrame);
    if (now >= configFrame && now - configFrame < 60) return;
    configFrame = now;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    const bool exists = GetFileAttributesExA(".\\NexGen.ini", GetFileExInfoStandard, &attr);
    if (exists && haveStamp && CompareFileTime(&attr.ftLastWriteTime, &stamp) == 0) return;
    haveStamp = exists;
    if (exists) stamp = attr.ftLastWriteTime;
    const char* tiers[]{"Hard", "Normal", "Easy"};
    const char* features[]{"AntiSpy", "AntiMirage", "AntiCloak"};
    for (int i = 0; i < 3; ++i) {
        for(int feature=0;feature<3;++feature) {
            const auto key=std::string(tiers[i])+"_"+features[feature];
            const auto value=nxsellctl::upper(nxini::read(Section,key.c_str(),"yes").c_str());
            if(value!="YES" && value!="NO") {
                nxlog("NDISGUISE invalid %s='%s'; keeping %s",key.c_str(),value.c_str(),enabled[i][feature]?"yes":"no");
                continue;
            }
            enabled[i][feature]=value=="YES";
            nxlog("NDISGUISE config %s=%s",key.c_str(),enabled[i][feature]?"yes":"no");
        }
    }
}
// Add one owned sensor contribution on each cloaked enemy's current cell, for
// the enabled AI house only. Native weapon selection/CanFire remain untouched:
// knowing a submarine's location does not turn a cannon into an ASW weapon.
// The lobby checkbox writes this action AND trigger into the synchronized
// scenario. FogOfWar=No alone is the normal shrouded game.
inline bool fullMap() {
    static const bool selected=[](){
        const auto action=nxini::read("Actions","RA2AIRevealMap","",".\\spawnmap.ini");
        const auto trigger=nxini::read("Triggers","RA2AIRevealMap","",".\\spawnmap.ini");
        const bool yes=action.rfind("1,16,",0)==0 && !trigger.empty();
        nxlog("NSUB reveal=%d",int(yes));return yes;
    }();
    return selected;
}
inline bool player(HouseClass* h) {
    return h && h->IsHumanPlayer && h!=HouseClass::Observer && !h->Defeated
        && h->Type && h->Type->Multiplay && h->ArrayIndex>=0 && h->ArrayIndex<24;
}
inline bool enemySub(TechnoClass* u,HouseClass* h) {
    if(!nxprimary::enemy(u,h) || !nxsellctl::ai(u->Owner) || nxprimary::kind(u)!=AbstractType::Unit)return false;
    auto* t=static_cast<UnitClass*>(u)->Type;
    return t && t->Underwater && (!_stricmp(t->ID,"SUB") || !_stricmp(t->ID,"BSUB"));
}
using SensorKey=std::pair<int,int>; // map cell index, house index
static std::map<SensorKey,CellClass*> sensors;
static int sensorFrame=-1;
static MapClass* sensorMap=nullptr;
// Native detection may let SelectWeapon fall back to a primary cannon when
// the configured ASW slot is unavailable. Knowledge must not grant that gun
// underwater capability. Chain the live virtual implementation (including
// other extensions). Also recheck ownership at fire time because a
// passenger or the target's owner can change after acquisition.
using FireFn=FireError (__thiscall*)(TechnoClass*,AbstractClass*,int,bool);
static std::map<void**,FireFn> fireOriginal;
static FireError __fastcall checkedFire(TechnoClass* source,void*,AbstractClass* target,int slot,bool ignoreRange) {
    auto** table=*reinterpret_cast<void***>(source);
    const auto original=fireOriginal.find(table);
    if(original==fireOriginal.end())return FireError::CANT;
    if(nxcheat::blocks(source,target,slot))return FireError::CANT;
    auto* h=source->Owner;
    const bool human=g_ai_disabled && target && fullMap() && player(h);
    if(g_ai_disabled && target && (human || nxsellctl::ai(h))) {
        if(!human && source->CurrentWeaponNumber==1 && nxcontrol::hostileRepair(source,target,false))
            return FireError::CANT;
        const auto tier=tiers.find(h->UniqueID);
        if(human || (tier!=tiers.end() && tier->second.house==h && tier->second.tier>=0 && tier->second.tier<3 && enabled[tier->second.tier][2])) {
            using Kind=AbstractType (__thiscall*)(AbstractClass*);
            const auto kind=reinterpret_cast<Kind>((*reinterpret_cast<void***>(target))[0x2C/4])(target);
            if(kind==AbstractType::Unit || kind==AbstractType::Infantry || kind==AbstractType::Aircraft || kind==AbstractType::Building) {
                auto* victim=static_cast<TechnoClass*>(target);
                if(victim->CloakState==CloakState::Cloaked && (!human || enemySub(victim,h))) {
                    using Type=TechnoTypeClass* (__thiscall*)(TechnoClass*);
                    auto* theirs=nxsellctl::vt<Type>(victim,0x84)(victim);
                    auto* ours=nxsellctl::vt<Type>(source,0x84)(source);
                    if(theirs && ours && theirs->Underwater) {
                        const unsigned naval=unsigned(ours->NavalTargeting);
                        const auto sourceKind=reinterpret_cast<Kind>(table[0x2C/4])(source);
                        // Osprey is an Aircraft with NavalTargeting=2: its
                        // primary is the depth charge, secondary is a crash.
                        // NAVAL_PRIMARY (7) uses the bow torpedoes against
                        // submarines. Its secondary launcher is for land.
                        const bool secondary=naval==1 || (naval==2 && sourceKind!=AbstractType::Aircraft);
                        if(naval==0 || naval==6 || (secondary && slot!=1) ||
                           ((naval==5 || naval==7) && slot!=0) || (naval==3 && theirs->Organic && slot!=1) ||
                           (naval==4 && slot!=(theirs->Organic?0:1)))return FireError::CANT;
                    }
                }
            }
        }
    }
    return original->second(source,target,slot,ignoreRange);
}
inline void installFireGate(TechnoClass* u) {
    if(!u)return;
    auto** table=*reinterpret_cast<void***>(u);
    if(fireOriginal.count(table))return;
    constexpr unsigned index=0x3C0/4;
    DWORD old=0;
    if(!VirtualProtect(table+index,sizeof(void*),PAGE_READWRITE,&old))return;
    fireOriginal[table]=reinterpret_cast<FireFn>(table[index]);
    table[index]=reinterpret_cast<void*>(&checkedFire);
    DWORD ignored=0;VirtualProtect(table+index,sizeof(void*),old,&ignored);
    nxlog("NDISGUISE weapon-gate table=%p original=%p",table,reinterpret_cast<void*>(fireOriginal[table]));
}
inline CellClass* cell(int index) {
    if(!MapClass::Instance || index<0 || index>=512*512)return nullptr;
    CellStruct coords{short(index%512),short(index/512)};
    auto* c=MapClass::Instance->TryGetCellAt(coords);
    return c && c->MapCoords==coords ? c:nullptr;
}
inline void tick() {
    readConfig();
    const int now=int(Unsorted::CurrentFrame);
    if(sensorMap!=MapClass::Instance || now<sensorFrame) {sensors.clear();sensorMap=MapClass::Instance;}
    if(now>=sensorFrame && now-sensorFrame<6)return;
    sensorFrame=now;
    std::map<SensorKey,CellClass*> desired;
    for(int i=0;i<TechnoClass::Array->Count;++i)installFireGate(TechnoClass::Array->Items[i]);
    uint32_t masks[3]{};
    for(int index=0;index<HouseClass::Array->Count;++index) {
        auto* h=HouseClass::Array->Items[index];
        if(g_ai_disabled && fullMap() && player(h)) {
            for(int i=0;i<UnitClass::Array->Count;++i) {
                auto* u=UnitClass::Array->Items[i];
                if(!u || u->CloakState==CloakState::Uncloaked || !enemySub(u,h))continue;
                const int x=u->Location.X/256,y=u->Location.Y/256;
                if(x<0 || y<0 || x>=512 || y>=512)continue;
                const int index=y*512+x;
                if(auto* c=cell(index))desired[{index,h->ArrayIndex}]=c;
            }
            continue;
        }
        if(!g_ai_disabled || !nxsellctl::ai(h))continue;
        const auto found=tiers.find(h->UniqueID);
        if(found==tiers.end() || found->second.house!=h)continue;
        const int tier=found->second.tier;
        if(tier<0 || tier>2 || h->ArrayIndex<0 || h->ArrayIndex>=24)continue;
        const int hi=h->ArrayIndex;
        for(int feature=0;feature<3;++feature)if(enabled[tier][feature])masks[feature]|=1u<<hi;
        if(!enabled[tier][2])continue;
        for(int i=0;i<TechnoClass::Array->Count;++i) {
            auto* u=TechnoClass::Array->Items[i];
            if(!nxprimary::enemy(u,h) || u->CloakState==CloakState::Uncloaked)continue;
            const int x=u->Location.X/256,y=u->Location.Y/256;
            if(x<0 || y<0 || x>=512 || y>=512)continue;
            const int index=y*512+x;
            if(auto* c=cell(index))desired[{index,hi}]=c;
        }
    }
    for(const auto& mark:sensors) {
        const auto found=desired.find(mark.first);
        if(found!=desired.end() && found->second==mark.second)continue;
        if(cell(mark.first.first)==mark.second && mark.second->Sensors_InclHouse(mark.first.second))
            mark.second->Sensors_RemOfHouse(mark.first.second);
    }
    for(const auto& mark:desired) {
        const auto found=sensors.find(mark.first);
        if(found==sensors.end() || found->second!=mark.second)
            mark.second->Sensors_AddOfHouse(mark.first.second);
    }
    sensors=std::move(desired);
    if(g_shm) {
        g_shm->recognize_spies=masks[0];g_shm->recognize_mirages=masks[1];g_shm->recognize_cloaks=masks[2];
        g_shm->capabilities|=8;
    }
}
inline bool recognizes(TechnoClass* attacker, TechnoClass* target) {
    if (!g_ai_disabled || !attacker || !nxsellctl::ai(attacker->Owner)) return false;
    auto* h = attacker->Owner;
    const auto found = tiers.find(h->UniqueID);
    if (found == tiers.end() || found->second.house != h || found->second.tier<0 || found->second.tier>2 ||
        !nxprimary::enemy(target, h)) return false;
    using TypeFn = TechnoTypeClass* (__thiscall*)(TechnoClass*);
    auto* type = nxsellctl::vt<TypeFn>(target, 0x84)(target);
    if (!type) return false;
    const auto kind = nxprimary::kind(target);
    const bool spy = kind == AbstractType::Infantry && type->CanDisguise;
    const bool mirage = kind == AbstractType::Unit && type->DisguiseWhenStill;
    return ((spy && enabled[found->second.tier][0]) || (mirage && enabled[found->second.tier][1])) && nx_disguise_hook_ready();
}
}
