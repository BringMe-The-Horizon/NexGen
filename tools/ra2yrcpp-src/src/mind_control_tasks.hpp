#pragma once
#include <CaptureManagerClass.h>
#include <JumpjetLocomotionClass.h>
#include <RulesClass.h>
#include <sstream>

namespace nxsuper {
inline bool live(TechnoClass*);
inline bool enemy(HouseClass*,HouseClass*);
inline TechnoTypeClass* type(TechnoClass*);
}

namespace nxcaptive {
inline bool is(TechnoClass* unit,const char* id) {
    auto* t=nxsuper::type(unit);
    return t && nxroles::is(t->ID,id);
}
inline TechnoClass* controller(TechnoClass* victim) {
    if(!nxsuper::live(victim))return nullptr;
    auto* source=victim->MindControlledBy;
    if(!source || !nxsuper::live(source) || source->Owner!=victim->Owner || !source->CaptureManager)return nullptr;
    for(auto* node:source->CaptureManager->ControlNodes) {
        if(node && node->Unit==victim && nxsuper::enemy(source->Owner,node->OriginalOwner))return source;
    }
    return nullptr;
}
inline bool overloaded(TechnoClass* source) {
    return source && is(source,"MIND") && source->CaptureManager->ControlNodes.Count>3;
}
struct Admission {
    unsigned ptr,id,controllerId,stationId;
    HouseClass* owner;
};
static std::map<unsigned,Admission> admissions;
inline bool beginAdmission(TechnoClass* victim,BuildingClass* station) {
    auto* source=controller(victim);
    if(overloaded(source))
        admissions[victim->UniqueID]={unsigned(victim),victim->UniqueID,source->UniqueID,station->UniqueID,victim->Owner};
    return source && (overloaded(source) || is(source,"YURI") || is(source,"YURIPR") || is(source,"YAPSYT"));
}
// A capture while crossing a cliff may put a cruising jumpjet in the
// ground list. The locomotor never removes this entry on flying away.
// Only inspect live captives, never dereference a pointer from a map cell.
inline void checkFlightCells() {
    for(auto* manager:*CaptureManagerClass::Array) {
        if(!manager || !manager->Owner || !manager->ControlNodes.Count)continue;
        for(auto* node:manager->ControlNodes) {
            if(!node || !node->Unit)continue;
            auto* victim=nx_live_techno(unsigned(node->Unit));
            if(!nxsuper::live(victim) || victim->MindControlledBy!=manager->Owner ||
               victim->OnBridge || victim->Transporter)continue;
            auto* cell=MapClass::Instance->TryGetCellAt(victim->Location);
            if(!cell || cell->FirstObject!=victim || cell->Jumpjet==victim ||
               cell->AltObject==victim)continue;
            using Kind=AbstractType (__thiscall*)(AbstractClass*);
            auto** vt=*reinterpret_cast<void***>(victim);
            const auto kind=reinterpret_cast<Kind>(vt[0x2C/4])(victim);
            if(kind!=AbstractType::Infantry && kind!=AbstractType::Unit)continue;
            auto* move=static_cast<FootClass*>(victim)->Locomotor.get();
            auto* jet=move ? locomotion_cast<JumpjetLocomotionClass*>(move) : nullptr;
            if(!jet || jet->State!=JumpjetLocomotionClass::Cruising)continue;
            using Air=bool (__thiscall*)(AbstractClass*);
            if(!reinterpret_cast<Air>(vt[0x54/4])(victim))continue;
            // CellClass::RemoveContent maintains the engine's ground list.
            // No changes to target eligibility, the owner, flight or orders.
            using Remove=void (__thiscall*)(CellClass*,ObjectClass*,bool);
            reinterpret_cast<Remove>(0x47EA90)(cell,victim,false);
            nxlog("NXCELL flight f=%d uid=%u cell=%d,%d detached=%d",
                int(Unsorted::CurrentFrame),victim->UniqueID,cell->MapCoords.X,
                cell->MapCoords.Y,cell->FirstObject!=victim);
        }
    }
}


inline void checkAdmissions() {
    checkFlightCells();
    for(auto it=admissions.begin();it!=admissions.end();) {
        const auto& a=it->second;
        auto* victim=nx_live_techno(a.ptr);
        if(nxsuper::live(victim) && victim->UniqueID==a.id && victim->Owner==a.owner &&
           (victim->CurrentMission==Mission::Eaten || victim->QueuedMission==Mission::Eaten)) {
            auto* destination=static_cast<FootClass*>(victim)->Destination;
            auto* source=controller(victim);
            if(source && source->UniqueID==a.controllerId && overloaded(source)) {++it;continue;}
            if(destination && destination->UniqueID==a.stationId) {
                NxCmdSlot stop{};
                stop.coord_x=victim->Location.X;stop.coord_y=victim->Location.Y;
                if(nxprimary::kind(victim)==AbstractType::Infantry) {
                    stop.rtti_id=0x7a;nx_sentry_command(victim,&stop);
                } else {
                    stop.rtti_id=0x77;nx_control_command(victim,&stop);
                }
            }
        }
        it=admissions.erase(it);
    }
}
inline bool sell(TechnoClass* victim,NxCmdSlot* slot) {
    auto* source=controller(victim);
    if(!source || unsigned(source)!=slot->type_ptr || source->UniqueID!=unsigned(slot->is_naval) ||
       nxprimary::kind(victim)!=AbstractType::Building || !is(source,"YURIPR"))return false;
    const auto id=victim->UniqueID;
    if(!nx_request_sell(static_cast<BuildingClass*>(victim)))return false;
    nxlog("CAPTIVE sale f=%d controller=%u building=%u",int(Unsorted::CurrentFrame),unsigned(slot->is_naval),id);
    return true;
}

// Read the current overload band and the already-running damage timer. A new
// captive does not restart the timer. Return -1 for no impending red health.
inline int framesUntilRed(TechnoClass* source) {
    auto* r=RulesClass::Instance.get();
    auto* manager=source->CaptureManager;
    if(!overloaded(source) || !r)return -1;
    const int n=std::min({r->OverloadCount.Count,r->OverloadDamage.Count,r->OverloadFrames.Count});
    if(!n)return -1;
    int band=0;
    while(band+1<n && manager->ControlNodes.Count>r->OverloadCount[band])++band;
    const int damage=r->OverloadDamage[band];
    if(damage<=0)return -1;
    const int hp=source->Health-int(std::floor(nxsuper::type(source)->Strength*r->ConditionRed));
    if(hp<=0)return 0;
    return std::max(0,manager->OverloadDamageDelay)+((hp-1)/damage)*std::max(1,r->OverloadFrames[band]);
}
inline void publish(std::ostringstream& out) {
    bool sep=false;
    for(auto* manager:*CaptureManagerClass::Array) {
        if(!manager || !manager->ControlNodes.Count)continue;
        auto* source=manager->Owner;
        if(!nxsuper::live(source) || !source->Owner->Type || (!nxroles::controller(source->Owner->Type->ID) && !nx_tactical_managed(source->Owner)))continue;
        bool first=true;
        for(auto* node:manager->ControlNodes) {
            if(!node || !nxsuper::enemy(source->Owner,node->OriginalOwner))continue;
            auto* victim=node->Unit;
            if(!nxsuper::live(victim) || victim->Owner!=source->Owner || victim->MindControlledBy!=source)continue;
            if(first) {
                if(sep)out<<',';
                sep=true;first=false;
                out<<'['<<source->Owner->ArrayIndex<<','<<unsigned(source)<<','<<source->UniqueID<<','
                   <<manager->ControlNodes.Count<<','<<framesUntilRed(source)<<",[";
            } else out<<',';
            out<<'['<<unsigned(victim)<<','<<victim->UniqueID<<']';
        }
        if(!first)out<<"]]";
    }
}
}
