#pragma once
// Time to kill = remaining HP / total damage per frame. Use the engine's
// armor table for both sides. Never sample randomized reload timers.
template<class Fn> inline Fn minerVirtual(TechnoClass* obj,int offset) {
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(obj))[offset/sizeof(void*)]);
}
inline double fireRate(WeaponTypeClass* w,UnitClass* u,double damage=1.,double period=1.) {
    if(!w || !w->Warhead || w->ROF<=0 || w->Damage<=0 || w->NeverUse || period<=0.)return 0.;
    using Total=int (__fastcall*)(int,const WarheadTypeClass*,Armor,int);
    const auto raw=std::max(1,int(std::floor(w->Damage*damage+.5)));
    int effective=reinterpret_cast<Total>(0x489180)(raw,w->Warhead,u->Type->Armor,0);
    return std::max(0,effective)*double(std::max(1,w->Burst))/(period*w->ROF);
}
inline double referenceRate(UnitClass* u) {
    const auto& name=chronoTruck(u)?chronoThreat:standardThreat;
    auto* all=UnitTypeClass::Array.get();
    for(int i=0;all && i<all->Count;++i) {
        auto* t=all->Items[i];
        if(!t || _stricmp(t->ID,name.c_str()))continue;
        return fireRate(t->Weapon[0].WeaponType,u);
    }
    return 0.;
}
struct MinerThreat {
    TechnoClass* enemy;
    double rate;
    int reach;
};
inline bool hostileTo(TechnoClass* v,Miner& m) {
    if(!v || !v->Owner || v->Owner==m.owner || !v->IsAlive || v->Health<=0 || v->InLimbo
       || !v->IsOnMap || v->Deactivated || v->TemporalTargetingMe || v->BeingWarpedOut
       || v->WarpingOut || v->EMPLockRemaining || v->Transporter)return false;
    using Ally=bool (__thiscall*)(HouseClass*,const HouseClass*);
    return !reinterpret_cast<Ally>(0x4F9A50)(m.owner,v->Owner);
}
inline double gapSquared(int index,TechnoClass* v) {
    double x=(index%Width+.5)-v->Location.X/256.;
    double y=(index/Width+.5)-v->Location.Y/256.;
    return x*x+y*y;
}
inline std::vector<MinerThreat> threatsFor(Miner& m,bool follow) {
    using Select=int (__thiscall*)(TechnoClass*,AbstractClass*);
    using Get=WeaponStruct* (__thiscall*)(TechnoClass*,int);
    using Close=bool (__thiscall*)(TechnoClass*,AbstractClass*,int);
    using Type=TechnoTypeClass* (__thiscall*)(TechnoClass*);
    auto* u=m.unit;
    std::vector<MinerThreat> found;
    auto* all=TechnoClass::Array.get();
    for(int i=0;all && i<all->Count;++i) {
        auto* v=all->Items[i];
        if(!v)continue;
        const bool aimed=v->Target==u;
        const bool remembered=follow && std::find(m.attackers.begin(),m.attackers.end(),v->UniqueID)!=m.attackers.end();
        if((!aimed && !remembered) || !hostileTo(v,m))continue;
        const int slot=minerVirtual<Select>(v,0x2E4)(v,u);
        if(slot<0 || slot>=TechnoTypeClass::MaxWeapons)continue;
        auto* entry=minerVirtual<Get>(v,0x3F8)(v,slot);
        auto* weapon=entry?entry->WeaponType:nullptr;
        if(!weapon || weapon->Damage<=0)continue;
        const int reach=std::max(2,weapon->Range/256+3);
        bool activeShot=aimed && v->Ammo!=0 && minerVirtual<Close>(v,0x3A8)(v,u,slot);
        if(!activeShot && (!remembered || gapSquared(position(u),v)>reach*reach))continue;
        auto* type=minerVirtual<Type>(v,0x84)(v);
        auto ability=[&](bool AbilitiesStruct::*flag) {
            return type && ((v->Veterancy.IsVeteran() && type->VeteranAbilities.*flag) ||
                (v->Veterancy.IsElite() && (type->VeteranAbilities.*flag || type->EliteAbilities.*flag)));
        };
        double damage=v->FirepowerMultiplier*v->Owner->FirepowerMultiplier;
        double rof=v->Owner->ROFMultiplier;
        if(ability(&AbilitiesStruct::FIREPOWER))damage*=RulesClass::Instance->VeteranCombat;
        if(ability(&AbilitiesStruct::ROF))rof*=RulesClass::Instance->VeteranROF;
        const double rate=fireRate(weapon,u,damage,rof);
        if(rate>0)found.push_back({v,rate,reach});
    }
    return found;
}
inline double closestThreat(int index,const std::vector<MinerThreat>& attackers) {
    double d=1.e12;
    for(auto& a:attackers)d=std::min(d,gapSquared(index,a.enemy));
    return d;
}
inline BuildingClass* safestRefinery(Miner& m,const std::vector<MinerThreat>& attackers) {
    double best=-1.;
    BuildingClass* selected=nullptr;
    nxminer::EnginePaths paths(m.unit);
    auto* all=BuildingClass::Array.get();
    for(int i=0;all && i<all->Count;++i) {
        auto* b=all->Items[i];
        if(!transitCandidate(m.unit,b))continue;
        double gap=closestThreat(refineryDoor(b),attackers);
        if((gap>best || (gap==best && b->UniqueID<selected->UniqueID))
           && !paths.dockEntries(b,refineryDoor(b)).empty()
           && paths.clearanceCell(refineryDoor(b))>=0
           && nxminerhooks::DockCandidateAllowed(m.unit,b,&m.unit->Type->Dock,0)) {
            selected=b;best=gap;
        }
    }
    return selected;
}
inline void pullAway(Miner& m,const std::vector<MinerThreat>& attackers) {
    auto* u=m.unit;
    nxminer::EnginePaths paths(u);
    if(!paths.valid())return;
    int start=paths.sourceNode();
    if(start<0)return;
    int best=-1;
    double score=closestThreat(start%Cells,attackers);
    // Only issue a leg whose every step is legal and increases separation.
    for(int d=0;d<8;++d) {
        int from=start;
        double last=closestThreat(from%Cells,attackers);
        for(int k=1;k<=7;++k) {
            int dest=-1;
            const int goal=cellIndex(from%Width+nxminer::StepX[d],(from%Cells)/Width+nxminer::StepY[d]);
            if(goal<0 || !paths.step(from,goal,d,dest))break;
            const double gap=closestThreat(goal,attackers);
            if(gap<=last)break;
            if(gap>score) {best=goal;score=gap;}
            from=dest;last=gap;
        }
    }
    if(best>=0 && (best!=m.escapeCell || int(u->CurrentMission)!=2)) {
        m.escapeCell=best;
        nxminerhooks::SetManagedHarvestMission(u,2,cell(best));
        if(tracePaths)nxlog("NMIN pull f=%d u=%lu from=(%d,%d) to=(%d,%d)",
           frame(),m.id,position(u)%Width,position(u)/Width,best%Width,best/Width);
    }
}
inline bool evade(Miner& m,bool hit) {
    auto* u=m.unit;
    const bool fleeing=m.phase==Phase::Evading;
    const bool enabledNow=chronoTruck(u)?chronoEscape:standardEscape;
    if(!fleeing && (!hit || !enabledNow || m.phase==Phase::Manual || !departReady(u)
        || insideFactory(u) || u->MindControlledBy))return false;
    if(fleeing && frame()<m.nextEscapeMove && !hit)return true;
    auto attackers=threatsFor(m,fleeing);
    if(!fleeing) {
        if(attackers.empty())return false;
        double rate=0.;
        for(auto& a:attackers)rate+=a.rate;
        const double ref=referenceRate(u);
        const bool danger=ref>0 && u->Health*ref<=u->Type->Strength*rate;
        if(tracePaths)nxlog("NMIN hit f=%d u=%lu hp=%d count=%zu ttk=%.1f ref=%s limit=%.1f escape=%d",
            frame(),m.id,u->Health,attackers.size(),u->Health/rate,
            (chronoTruck(u)?chronoThreat:standardThreat).c_str(),ref>0?u->Type->Strength/ref:0.,danger);
        if(!danger)return false;
        if(m.tacticalPaused || nx_deso_miner_order(u)) {nx_control_release(u);m.tacticalPaused=false;}
        m.bound.clear();m.target=-1;m.shortcutRoad=0;
        m.phase=Phase::Evading;m.waitingCell=false;m.dockGranted=false;m.refinery=0;
        m.escapeCell=-1;m.clearDoor=-1;m.safeAfter=frame()+24;
    }
    m.nextEscapeMove=frame()+10;
    if(attackers.empty() || !enabledNow) {
        if(enabledNow && frame()<m.safeAfter)return true;
        if(m.clearDoor>=0 && m.escapeCell>=0 && cellGap(position(u),m.clearDoor)<2
           && frame()-m.safeAfter<120 && int(u->CurrentMission)==2)return true;
        bool afterTransit=m.clearDoor>=0;
        m.clearDoor=-1;
        m.attackers.clear();m.escapeCell=-1;m.phase=Phase::New;m.reason="escape-clear";
        nxminerhooks::SetManagedHarvestMission(u,5);
        if(nxminerhooks::Cargo(u)>=u->Type->Storage-.01f)startReturning(m,"full-after-escape");
        else {
            assign(m,true);
            if(afterTransit)m.shortcutRoad=0; // never jump straight back into the attack
        }
        return true;
    }
    m.attackers.clear();
    for(auto& a:attackers)m.attackers.push_back(a.enemy->UniqueID);
    if(!fleeing && canTeleport(u) && beginTransit(m,safestRefinery(m,attackers)))return true;
    pullAway(m,attackers);
    return true;
}
