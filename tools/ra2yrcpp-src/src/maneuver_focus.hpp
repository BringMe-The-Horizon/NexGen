#pragma once
// Explicit Bot building objectives only. Do not change type-wide retaliation,
// weapon capability, human orders, or other units' target acquisition.
namespace nxfocus {
struct Focus { TechnoClass* unit; unsigned id, target, targetId; HouseClass* owner; int expiry; };
static std::map<unsigned, Focus> orders;
using SetTarget = void (__thiscall*)(TechnoClass*, AbstractClass*);
static std::map<void**, SetTarget> original;
static void __fastcall setTarget(TechnoClass* source, void*, AbstractClass* target) {
    auto** table=*reinterpret_cast<void***>(source);
    const auto fn=original.find(table);
    if(fn==original.end())return;
    const auto found=orders.find(source->UniqueID);
    if(found!=orders.end()) {
        const auto& s=found->second;
        auto* objective=nx_live_techno(s.target);
        const int now=int(Unsorted::CurrentFrame);
        if(s.unit==source && s.owner==source->Owner && !nx_gas_owned(source) && nx_tactical_managed(source->Owner) &&
           now<=s.expiry && now>=s.expiry-180 && objective && objective->UniqueID==s.targetId &&
           nxprimary::enemy(objective,source->Owner)) {
            if(target!=objective)return;
        } else orders.erase(found);
    }
    fn->second(source,target);
}
inline bool install(TechnoClass* source) {
    auto** table=*reinterpret_cast<void***>(source);
    if(original.count(table))return true;
    constexpr unsigned index=0x3C8/4;
    DWORD old=0;
    if(!VirtualProtect(table+index,sizeof(void*),PAGE_READWRITE,&old))return false;
    original[table]=reinterpret_cast<SetTarget>(table[index]);
    table[index]=reinterpret_cast<void*>(&setTarget);
    DWORD ignored=0;VirtualProtect(table+index,sizeof(void*),old,&ignored);
    return true;
}
}
static bool nx_focus_attack(TechnoClass* source,ObjectClass* target) {
    if(!nx_tactical_managed(source->Owner) || !target ||
       nxprimary::kind(target)!=AbstractType::Building ||
       !nxprimary::enemy(static_cast<TechnoClass*>(target),source->Owner) || !nxfocus::install(source))return false;
    // Normally only a handful of bombers; prune dead/expired leases on renewal.
    const int now=int(Unsorted::CurrentFrame);
    for(auto it=nxfocus::orders.begin();it!=nxfocus::orders.end();) {
        const auto& s=it->second;
        auto* u=nx_live_techno(unsigned(s.unit));
        if(now>s.expiry || now<s.expiry-180 || !u || u->UniqueID!=s.id)it=nxfocus::orders.erase(it);
        else ++it;
    }
    nxfocus::orders[source->UniqueID]={source,source->UniqueID,unsigned(target),target->UniqueID,source->Owner,now+180};
    return true;
}
static void nx_focus_release(TechnoClass* source) { nxfocus::orders.erase(source->UniqueID); }
