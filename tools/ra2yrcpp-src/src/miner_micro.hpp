#pragma once
// Included in nxminerctl. A transit owns the existing dock only until arrival.
// It never calls the unload routine or writes resources, credits or coordinates.
inline int cellGap(int a,int b) {
    return std::max(std::abs(a%Width-b%Width),std::abs(a/Width-b/Width));
}
inline bool transitCandidate(UnitClass* u,BuildingClass* b) {
    if(!queueRefineryAllowed(u,b) || occupiedRefinery(b) || b->BeingWarpedOut
       || b->WarpingOut || b->TemporalTargetingMe || b->QueuedMission==Mission::Selling)return false;
    const int door=refineryDoor(b);
    return door>=0 && cell(door) && cellGap(position(u),door)>1;
}
inline void leaveTransit(Miner& m,BuildingClass* b,bool arrived) {
    auto* u=m.unit;
    if(b && linkedTo(u,b)) {
        using Signal=int (__thiscall*)(UnitClass*,int,TechnoClass*);
        auto** vt=*reinterpret_cast<void***>(u);
        reinterpret_cast<Signal>(vt[0x278/sizeof(void*)])(u,3,b);
    }
    if(tracePaths)nxlog("NMIN transit-%s f=%d u=%lu ref=%lu pos=(%d,%d) before=%.2f cargo=%.2f linked=%d",
        arrived?"arrive":"cancel",frame(),m.id,m.refinery,position(u)%Width,position(u)/Width,
        m.transitCargo,nxminerhooks::Cargo(u),linked(u));
    m.clearDoor=arrived && m.phase==Phase::Evading ? m.transitDoor : -1;
    m.transitFrame=-1;m.transitDoor=-1;m.refinery=0;
    m.dockSent=false;m.dockGranted=false;m.returnPrepared=false;m.approachCell=-1;
    if(m.phase==Phase::Mining && m.target>=0 && resource(m.target)) {
        nxminerhooks::SetManagedHarvestMission(u,10,cell(m.target));
    } else {
        nxminerhooks::SetManagedHarvestMission(u,5);
        if(m.phase!=Phase::Evading) {m.phase=Phase::New;m.reason="retarget";}
        else if(arrived) {
            m.safeAfter=frame();m.nextEscapeMove=frame();
            nxminer::EnginePaths paths(u);
            int exit=paths.clearanceCell(m.clearDoor);
            // We are still on the serviced foundation. Only when the
            // ordinary exit leads into a sealed, barren pocket, check for
            // a way out along this refinery's own internal departure lane.
            if (exit >= 0 && b && b->Type && b->IsOnMap && b->IsAlive && !b->InLimbo &&
                b->Owner == m.owner && m.owner == u->Owner && !humanMinerOwner(m.owner) &&
                !m.owner->IsHumanPlayer && !m.owner->IsInPlayerControl && !u->OnBridge &&
                !u->Unloading && !linked(u) && !u->MindControlledBy && !u->ParasiteEatingMe &&
                !u->Berzerk && !u->BerzerkDurationLeft && !m.tacticalPaused && !nx_gas_owned(u) &&
                nx_can_restart_ore(u) && position(u) == m.clearDoor && refineryDoor(b) == m.clearDoor &&
                paths.enclosedExit(m.clearDoor, exit, resource) &&
                paths.departing(b,game_GetFoundation(b->Type,false))) {
                const int alternative = paths.clearanceCell(m.clearDoor);
                if (alternative >= 0 && alternative != exit && paths.openStagingCell(alternative) &&
                    !paths.enclosedExit(m.clearDoor, alternative, resource)) {
                    if (tracePaths) nxlog("NMIN escape-exit f=%d u=%lu ref=%lu old=%d exit=%d",
                        frame(),m.id,DWORD(b->UniqueID),exit,alternative);
                    exit=alternative;
                }
            }
            if(exit>=0) {
                m.escapeCell=exit;
                nxminerhooks::SetManagedHarvestMission(u,2,cell(exit));
                if(tracePaths)nxlog("NMIN clear-door f=%d u=%lu to=(%d,%d)",frame(),m.id,exit%Width,exit/Width);
            }
        }
    }
}
inline bool beginTransit(Miner& m,BuildingClass* b) {
    auto* u=m.unit;
    if(!b || !departReady(u) || !canTeleport(u) || !transitCandidate(u,b))return false;
    m.transitDoor=refineryDoor(b);m.transitFrame=frame();m.refinery=b->UniqueID;
    m.transitCargo=nxminerhooks::Cargo(u);
    m.dockRoad=0;m.dockRoadSource=-1;m.dockAttempts=0;
    if(tracePaths)nxlog("NMIN transit-%s f=%d u=%lu ref=%lu from=(%d,%d) door=(%d,%d) cargo=%.2f",
          m.phase==Phase::Evading?"escape":"shortcut",frame(),m.id,m.refinery,
          position(u)%Width,position(u)/Width,m.transitDoor%Width,m.transitDoor/Width,m.transitCargo);
    if(!clickGrantedDock(m,b)) {leaveTransit(m,b,false);return false;}
    return true;
}
// A chrono escape can be accepted at a different refinery. Once the
// engine is unloading there, ending the shortcut with Guard would replace
// Mission_Unload before its completion callback clears Unloading.
inline bool acceptTransitUnload(Miner& m) {
    auto* u=m.unit;
    if (m.phase!=Phase::Evading || m.transitCargo<=0.001f || m.transitFrame<0 ||
        !u->Unloading || int(u->CurrentMission)!=16 || !linked(u) ||
        m.owner!=u->Owner || humanMinerOwner(m.owner) || !chronoTypes.has(u->Type->ID) ||
        m.escapingDock || m.tacticalPaused || u->MindControlledBy || u->ParasiteEatingMe ||
        u->Berzerk || u->BerzerkDurationLeft || u->TubeIndex>=0 ||
        nx_gas_owned(u) || !nx_can_restart_ore(u) || nx_deso_miner_order(u)) return false;
    auto* all=BuildingClass::Array.get();
    for (int i=0; all && i<all->Count; ++i) {
        auto* b=all->Items[i];
        if (!b || !linkedTo(u,b) || !queueRefineryAllowed(u,b) ||
            refineryDoor(b)!=position(u)) continue;
        // During the refinery animation its reverse radio slot may have
        // cleared. Require the vehicle's own live link and exact door.
        const DWORD requested=m.refinery;
        startReturning(m,"transit-unload");
        m.transitFrame=m.transitDoor=m.clearDoor=m.escapeCell=-1;
        m.attackers.clear();
        m.refinery=b->UniqueID;
        m.hadCargo=m.sawUnload=m.dockGranted=m.dockSent=m.returnPrepared=true;
        nxlog("NDOCK transit-unload f=%d h=%d u=%lu requested=%lu ref=%lu cargo=%.2f reverse=%d",
              frame(),m.owner->ArrayIndex,m.id,requested,m.refinery,nxminerhooks::Cargo(u),
              int(refineryLinkedTo(b,u)));
        return true;
    }
    return false;
}
inline void finishTransit(Miner& m) {
    auto* b=returnRefinery(m);
    auto* u=m.unit;
    const int gap=cellGap(position(u),m.transitDoor);
    if(traceDock)nxlog("NMIN transit-step f=%d u=%lu pos=(%d,%d) gap=%d mission=%d status=%d linked=%d cargo=%.2f",
            frame(),m.id,position(u)%Width,position(u)/Width,gap,int(u->CurrentMission),
            u->MissionStatus,linked(u),nxminerhooks::Cargo(u));
    if(gap==0 || !b || !queueRefineryAllowed(u,b) || frame()-m.transitFrame>=96) {
        if (acceptTransitUnload(m)) return;
        leaveTransit(m,b,gap==0);
    }
}
// The house controller runs once per eight frames. A docking animation can
// begin within that window, so watch only active transits on simulation ticks.
inline void transitTick() {
    for(auto& item:miners) {
        auto& m=item.second;
        if(m.transitFrame>=0 && knownLive(m) && m.unit->Owner==m.owner && onMap(m.unit) && !magneticTrip(m.unit))
            finishTransit(m);
    }
}
inline void tryShortcut(Miner& m) {
    int best=m.shortcutRoad;m.shortcutRoad=0;
    auto* u=m.unit;
    if(!chronoShortcut || !canTeleport(u) || !departReady(u) || u->ParasiteEatingMe
       || nxminerhooks::Cargo(u)>0.001f || m.target<0 || !resource(m.target))return;
    BuildingClass* selected=nullptr;
    nxminer::EnginePaths paths(u);
    auto* all=BuildingClass::Array.get();
    for(int i=0;all && i<all->Count;++i) {
        auto* b=all->Items[i];
        if(!transitCandidate(u,b))continue;
        const int door=refineryDoor(b);
        const int via=paths.fromDoorToOre(door,m.target,best);
        if((via<best || (via==best && selected && b->UniqueID<selected->UniqueID))
           && !paths.dockEntries(b,door).empty()
           && nxminerhooks::DockCandidateAllowed(u,b,&u->Type->Dock,0)) {
            best=via;selected=b;
        }
    }
    if(selected)beginTransit(m,selected);
}
#include "miner_escape.hpp"
