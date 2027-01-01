#pragma once

// Included inside nxminerctl after the miner lifecycle helpers. Ore-field
// selection is deliberately outside this controller: only return trips enter.

inline BuildingClass* returnRefinery(const Miner& m) {
    auto* all = BuildingClass::Array.get();
    for (int i = 0; all && i < all->Count; ++i) {
        BuildingClass* b = all->Items[i];
        if (b && b->UniqueID == m.refinery && b->Owner == m.owner && b->Type
            && b->Type->Refinery && b->IsAlive && b->Health > 0 && !b->InLimbo)
            return b;
    }
    return nullptr;
}

inline int refineryDoor(BuildingClass* b) {
    return cellIndex(b->Location.X / 256 + 3, b->Location.Y / 256 + 1);
}

inline bool linkedTo(UnitClass* u, BuildingClass* b) {
    for (int i = 0; u->RadioLinks.Items && i < u->RadioLinks.Capacity; ++i)
        if (u->RadioLinks.Items[i] == static_cast<TechnoClass*>(b)) return true;
    return false;
}

inline bool refineryLinkedTo(BuildingClass* b, UnitClass* u) {
    for (int i = 0; b->RadioLinks.Items && i < b->RadioLinks.Capacity; ++i)
        if (b->RadioLinks.Items[i] == static_cast<TechnoClass*>(u)) return true;
    return false;
}

inline bool occupiedRefinery(BuildingClass* b) {
    for (int i = 0; b->RadioLinks.Items && i < b->RadioLinks.Capacity; ++i)
        if (b->RadioLinks.Items[i]) return true;
    return false;
}

inline bool queueRefineryAllowed(UnitClass* u, BuildingClass* b) {
    if (!b || !b->Type || !b->Type->Refinery || b->Owner != u->Owner
        || !b->IsAlive || b->Health <= 0 || b->InLimbo || !b->HasPower) return false;
    const int mission = static_cast<int>(b->CurrentMission);
    if (mission == 18 || mission == 19 || b->BState == 0 || u->Type->BalloonHover) return false;
    if (static_cast<int>(u->Type->SpeedType) != 5 && u->Type->Naval != b->Type->Naval) return false;
    bool compatible = false;
    const auto& types = u->Type->Dock;
    for (int i = 0; types.Items && i < types.Count; ++i)
        if (types.Items[i] == b->Type) compatible = true;
    if (!compatible) return false;
    // QueryCanEnter still rejects an unloading refinery even with allowBusy=1,
    // and updates native radio history. Planning uses the independent native
    // eligibility checks above; the later grant performs the live query.
    return true;
}

inline bool committedReturn(UnitClass* u) {
    return !onMap(u) || u->Unloading || linked(u)
        || u->unknown_bool_418 || u->unknown_bool_419
        || dockingMission(static_cast<int>(u->CurrentMission));
}

// The native Harvest fallback may ask for a dock even after Guard restarted
// Harvest at a waiting cell. Both allowBusy variants must honor the same grant.
inline bool findDock(UnitClass* u, TypeList<BuildingTypeClass*>* types,
                     DWORD, DWORD allowBusy, BuildingClass** result) {
    if (!enabled(u)) return false;
    *result = nullptr;
    Miner& m = track(u);
    if (magneticTrip(u)) return true;
    if (m.phase == Phase::Manual) return false;
    if ((m.phase != Phase::Returning && m.transitFrame<0) || !m.dockGranted) return true;
    BuildingClass* b = returnRefinery(m);
    if (nxminerhooks::DockCandidateAllowed(u, b, types, allowBusy)) *result = b;
    return true;
}

template<class Distance>
inline std::pair<BuildingClass*,int> chooseReturnRefinery(UnitClass* unit,Distance distanceTo) {
    BuildingClass* best = nullptr;
    int nearest = nxminer::Unreachable;
    auto* all = BuildingClass::Array.get();
    for (int i = 0; all && i < all->Count; ++i) {
        BuildingClass* b = all->Items[i];
        if (!queueRefineryAllowed(unit, b)) continue;
        const int distance = distanceTo(b,nearest);
        if (distance < nearest || (distance == nearest && best && b->UniqueID < best->UniqueID)) {
            best = b; nearest = distance;
        }
    }
    return {best,nearest};
}

inline bool verifyReturnRoutes() {
    const char* verify=std::getenv("RA2AI_VERIFY_DOCK_ROUTES");
    return verify && verify[0]=='1';
}

// Ground routes always win. A laden chrono miner marooned after a sale
// may still use its normal Enter handshake at a valid dock on another island.
// Squared cell distance only orders candidates with no ground route.
inline int chronoDockGap(UnitClass* u, BuildingClass* b, nxminer::EnginePaths& paths) {
    if (!canTeleport(u) || humanMinerOwner(u->Owner) || nxminerhooks::Cargo(u) <= 0.001f
        || b->BeingWarpedOut || b->WarpingOut || b->TemporalTargetingMe
        || b->QueuedMission == Mission::Selling) return nxminer::Unreachable;
    const int from = position(u), door = refineryDoor(b);
    if (from < 0 || door < 0 || !cell(door) || paths.dockEntries(b, door).empty())
        return nxminer::Unreachable;
    const int dx = from % Width - door % Width, dy = from / Width - door / Width;
    return dx * dx + dy * dy;
}

inline bool bindReturnRefinery(Miner& m,nxminer::EnginePaths& paths,
                              nxminer::RouteSearch& search) {
    auto choice=chooseReturnRefinery(m.unit,[&](BuildingClass* b,int nearest) {
        // Only a route no longer than the current winner can change the
        // decision, including the original UniqueID tie break.
        return paths.distanceToDock(search,b,refineryDoor(b),nearest);
    });
    if(verifyReturnRoutes()) {
        const auto full=paths.distancesFromUnit();
        const auto expected=chooseReturnRefinery(m.unit,[&](BuildingClass* b,int) {
            return paths.distanceToDock(full,b,refineryDoor(b));
        });
        const bool same=choice==expected;
        nxlog("NREF parity f=%d u=%lu same=%d ref=%lu/%lu road=%d/%d",
            frame(),m.id,same,choice.first?choice.first->UniqueID:0,
            expected.first?expected.first->UniqueID:0,choice.second,expected.second);
        if(!same)choice=expected;
    }
    BuildingClass* best=choice.first;
    const int nearest=choice.second;
    if (!best && canTeleport(m.unit) && !humanMinerOwner(m.owner)) {
        const auto fallback = chooseReturnRefinery(m.unit, [&](BuildingClass* b, int) {
            return chronoDockGap(m.unit, b, paths);
        });
        best = fallback.first;
        if (best) nxlog("NDOCK chrono-return f=%d u=%lu ref=%lu gap2=%d",
                        frame(), m.id, best->UniqueID, fallback.second);
    }
    if (!best) return false;
    m.refinery = best->UniqueID;
    m.dockRoad = nearest; m.dockRoadSource = paths.sourceNode();
    m.dockRoadTopology = buildingHash;
    nxlog("NDOCK queue f=%d u=%lu ref=%lu road=%.3f cargo=%.2f reason=%s",
          frame(), m.id, m.refinery, nearest / 1000.0, nxminerhooks::Cargo(m.unit), m.reason);
    return true;
}

inline void approachRefinery(Miner& m, BuildingClass* b, nxminer::EnginePaths& paths,
                              nxminer::RouteSearch& search) {
    std::vector<int> reserved;
    for (const auto& entry : miners) {
        const Miner& other = entry.second;
        if (&other != &m && other.phase == Phase::Returning && !other.dockGranted
            && other.refinery == m.refinery && other.approachCell >= 0 && knownLive(other))
            reserved.push_back(other.approachCell);
    }
    auto candidates = paths.stagingCandidates(search, b, refineryDoor(b), reserved);
    if(verifyReturnRoutes()) {
        const auto full=paths.distancesFromUnit();
        const auto expected=paths.stagingCandidates(full,b,refineryDoor(b),reserved);
        bool same=candidates.size()==expected.size();
        for(size_t i=0;same && i<candidates.size();++i)
            same=candidates[i].cell==expected[i].cell &&
                candidates[i].distance==expected[i].distance &&
                candidates[i].doorDistance==expected[i].doorDistance;
        nxlog("NSTAGE parity f=%d u=%lu same=%d count=%zu/%zu cell=%d/%d",
            frame(),m.id,same,candidates.size(),expected.size(),
            candidates.empty()?-1:candidates.front().cell,expected.empty()?-1:expected.front().cell);
        if(!same)candidates=expected;
    }
    if (candidates.empty()) {
        m.stageRetryFrame = frame() + 60;
        nxlog("NDOCK no-waiting-cell f=%d u=%lu ref=%lu", frame(), m.id, m.refinery);
        return;
    }
    m.approachCell = candidates.front().cell;
    m.approachFrame = frame();
    nxminerhooks::SetManagedHarvestMission(m.unit, 2, cell(m.approachCell));
    nxlog("NDOCK approach f=%d u=%lu ref=%lu cell=(%d,%d) road=%.3f door-road=%.3f",
          frame(), m.id, m.refinery, m.approachCell % Width, m.approachCell / Width,
          candidates.front().distance / 1000.0, candidates.front().doorDistance / 1000.0);
}

inline bool clickGrantedDock(Miner& m, BuildingClass* b) {
    UnitClass* u = m.unit;
    if (committedReturn(u) || occupiedRefinery(b)) return false;
    if (!nxminerhooks::DockCandidateAllowed(u, b, &u->Type->Dock, 0)) return false;
    // MegaMission Enter can unlink an old radio receiver. Start without one,
    // and establish the native request-link handshake AFTER the click. This
    // is also necessary for partial loads: Mission_Enter reads its radio link
    // (or Focus), never the AI click's Target field, to find the refinery.
    nxminerhooks::SetManagedHarvestMission(u, 5);
    m.dockGranted = true; // native callbacks during execution see this grant
    event(u, 7, refineryDoor(b), b);
    int reply = 1;
    if (!linkedTo(u, b)) {
        using RequestLink = int (__thiscall*)(UnitClass*, int, TechnoClass*);
        auto** vtable = *reinterpret_cast<void***>(u);
        reply = reinterpret_cast<RequestLink>(vtable[0x278 / sizeof(void*)])(u, 2, b);
    }
    const bool accepted = reply == 1 && linkedTo(u, b) && refineryLinkedTo(b, u);
    ++m.dockAttempts;
    m.dockFrame = frame();
    m.dockSent = accepted;
    nxlog("NDOCK click f=%d u=%lu ref=%lu road=%.3f cargo=%.2f accepted=%d reply=%d"
          " mission=%d queued=%d attempt=%d", frame(), m.id, m.refinery,
          m.dockRoad / 1000.0, nxminerhooks::Cargo(u), accepted, reply,
          static_cast<int>(u->CurrentMission), static_cast<int>(u->QueuedMission), m.dockAttempts);
    if (!accepted && !committedReturn(u)) {
        m.dockGranted = false;
        m.nextDockAttempt = frame() + 30;
        nxminerhooks::SetManagedHarvestMission(u, m.approachCell >= 0 ? 2 : 5,
                                               cell(m.approachCell));
    }
    return accepted;
}

// After yielding a building site the engine may restore Harvest,
// even though the loaded truck still belongs to the return queue.
// Treat only an idle, unlinked AI truck as having lost its approach.
inline bool lostHarvestApproach(const Miner& m) {
    auto* u = m.unit;
    if (int(u->CurrentMission) != 10 || u->Target || u->Destination ||
        int(u->QueuedMission) >= 0 || u->IsHarvesting || int(u->PathDirections[0]) != -1 ||
        !m.returnPrepared || m.escapingDock || m.tacticalPaused || m.transitFrame >= 0 ||
        !m.owner || m.owner != u->Owner || humanMinerOwner(m.owner) ||
        m.owner->IsHumanPlayer || m.owner->IsInPlayerControl ||
        !standardTypes.has(u->Type->ID) || u->MindControlledBy || u->ParasiteEatingMe ||
        u->Berzerk || u->BerzerkDurationLeft || u->Deactivated || u->EMPLockRemaining ||
        u->WarpingOut || u->BeingWarpedOut || u->TemporalTargetingMe ||
        nx_gas_owned(u) || !nx_can_restart_ore(u)) return false;
    auto* loco = static_cast<FootClass*>(u)->Locomotor.operator->();
    return loco && !loco->Is_Moving() && !loco->Is_Moving_Now();
}

// A refinery may have granted its radio slot but be unable to accept
// the car. Never cancel that handshake. A different unlinked, loaded
// chrono miner can use an unoccupied dock after a prolonged blockage.
inline bool quietReturn(const Miner& m, int now) {
    auto* u=m.unit;
    if (m.phase!=Phase::Returning || !m.returnPrepared || !m.hadCargo || m.sawUnload ||
        m.dockGranted || m.dockSent || m.dockFrame<0 || now-m.dockFrame<240 ||
        now<m.nextDockAttempt || m.tacticalPaused || m.escapingDock || m.transitFrame>=0 ||
        m.approachCell>=0 || !knownLive(m) || u->Owner!=m.owner || u->UniqueID!=m.id ||
        humanMinerOwner(m.owner) || !canTeleport(u) || !departReady(u) ||
        u->OnBridge || u->Destination || u->Target || u->IsHarvesting ||
        int(u->CurrentMission)!=5 || int(u->QueuedMission)>=0 || int(u->PathDirections[0])!=-1 ||
        u->MindControlledBy || u->ParasiteEatingMe || u->Berzerk || u->BerzerkDurationLeft ||
        u->TemporalTargetingMe || u->BeingWarpedOut || u->WarpingOut ||
        magneticTrip(u) || nx_gas_owned(u) || !nx_can_restart_ore(u) || nx_deso_miner_order(u) ||
        !(nxminerhooks::Cargo(u)>0.001f)) return false;
    auto* loco=u->Locomotor.operator->();
    return loco && !loco->Is_Moving() && !loco->Is_Moving_Now();
}
inline DWORD dockOccupant(int door,UnitClass* ignore) {
    auto* all=UnitClass::Array.get();
    for(int i=0;all && i<all->Count;++i){
        auto* u=all->Items[i];
        if(!u || u==ignore || !u->IsAlive || u->Health<=0 || !onMap(u) ||
           u->OnBridge || u->TubeIndex>=0 || position(u)!=door)continue;
        return u->UniqueID;
    }
    return 0;
}
inline bool sustainedDockBlock(Miner& head,BuildingClass* b,int now) {
    auto* u=head.unit;
    if (!head.dockSent || !head.dockGranted || head.dockFrame<0 || now-head.dockFrame<360 ||
        head.phase!=Phase::Returning || head.tacticalPaused || head.transitFrame>=0 ||
        !knownLive(head) || u->Owner!=head.owner || u->UniqueID!=head.id ||
        !queueRefineryAllowed(u,b) || head.refinery!=b->UniqueID || humanMinerOwner(head.owner) ||
        !canTeleport(u) || !onMap(u) || u->Unloading || u->OnBridge || u->TubeIndex>=0 ||
        u->MindControlledBy || u->ParasiteEatingMe || magneticTrip(u) || nx_gas_owned(u) ||
        int(u->CurrentMission)!=7 || int(u->QueuedMission)>=0 || !linkedTo(u,b) ||
        !refineryLinkedTo(b,u) || !(nxminerhooks::Cargo(u)>0.001f))return false;
    const int door=refineryDoor(b), at=position(u);
    if(door<0 || at<0 || std::abs(at%Width-door%Width)>3 || std::abs(at/Width-door/Width)>3)return false;
    const DWORD other=dockOccupant(door,u);
    if(!other)return false;
    if(head.doorOccupant!=other || head.doorBuilding!=b->UniqueID ||
       head.doorCheck<head.dockFrame || head.doorCheck>now || now-head.doorCheck>8){
        head.doorSince=now;head.doorRetry=now+240;
        head.doorOccupant=other;head.doorBuilding=b->UniqueID;
    }
    head.doorCheck=now;
    return now-head.doorSince>=240 && now>=head.doorRetry;
}
inline void overflowReturns(std::map<DWORD,std::vector<Miner*>>& queues) {
    const int now=frame();
    for(auto& entry:queues){
        auto& queue=entry.second;
        if(queue.size()<2)continue;
        Miner* head=nullptr;
        for(auto* m:queue)if(m->dockGranted){
            if(head){head=nullptr;break;}
            head=m;
        }
        if(!head)continue;
        auto* b=returnRefinery(*head);
        if(!b || !sustainedDockBlock(*head,b,now))continue;
        head->doorRetry=now+64;
        Miner* first=nullptr;
        for(auto* m:queue){
            if(m==head || m->refinery!=head->refinery || m->owner!=head->owner ||
               m->dockRoad>=nxminer::Unreachable || !quietReturn(*m,now))continue;
            if(!first || m->dockRoad<first->dockRoad ||
               (m->dockRoad==first->dockRoad && m->id<first->id))first=m;
        }
        if(!first)continue;
        auto* u=first->unit;
        nxminer::EnginePaths paths(u);
        nxminer::RouteSearch search(nxminer::EnginePaths::NodeCount,paths.sourceNode());
        auto target=chooseReturnRefinery(u,[&](BuildingClass* next,int last)->int {
            if(next==b || queues.count(next->UniqueID) || occupiedRefinery(next) ||
               next->QueuedMission==Mission::Selling || next->BeingWarpedOut ||
               next->WarpingOut || next->TemporalTargetingMe)return nxminer::Unreachable;
            const int door=refineryDoor(next);
            if(door<0 || dockOccupant(door,nullptr))return nxminer::Unreachable;
            return paths.distanceToDock(search,next,door,last);
        });
        if(!target.first || target.second>=nxminer::Unreachable)continue;
        // The normal nearest-first grant loop below will do the live query,
        // radio request and safety checks. This step only changes the queue.
        first->refinery=target.first->UniqueID;
        first->dockRoad=target.second;
        first->dockRoadSource=paths.sourceNode();first->dockRoadTopology=buildingHash;
        first->dockFrame=now;
        queue.erase(std::find(queue.begin(),queue.end(),first));
        queues[first->refinery].push_back(first);
        nxlog("NDOCK overflow f=%d u=%lu old=%lu ref=%lu head=%lu blocker=%lu since=%d cargo=%.2f",
              now,first->id,head->refinery,first->refinery,head->id,head->doorOccupant,head->doorSince,nxminerhooks::Cargo(u));
    }
}

inline void updateReturns() {
    nxprofile::MinerScope profile(4,frame());
    std::map<DWORD, std::vector<Miner*>> queues;
    for (auto& entry : miners) {
        Miner& m = entry.second;
        if (m.phase != Phase::Returning || !knownLive(m) || m.unit->ParasiteEatingMe
            || m.tacticalPaused || m.transitFrame >= 0 || magneticTrip(m.unit)) continue;
        UnitClass* u = m.unit;
        BuildingClass* b = returnRefinery(m);
        if (committedReturn(u)) {
            // Never interrupt an already established approach/unload, including
            // a limbo vehicle inside its refinery. The engine owns this phase.
            if (b) queues[m.refinery].push_back(&m);
            continue;
        }
        if (b && !queueRefineryAllowed(u, b)) {
            nxlog("NDOCK invalid-refinery f=%d u=%lu ref=%lu", frame(), m.id, m.refinery);
            b = nullptr; m.refinery = 0; m.approachCell = -1;
            m.dockGranted = false; m.dockSent = false; m.returnPrepared = false;
            m.nextDockAttempt = frame(); m.stageRetryFrame = frame();
        }
        if (u->TubeIndex >= 0 || nxminerhooks::Cargo(u) <= 0.001f) continue;
        if (!m.returnPrepared) {
            nxminerhooks::SetManagedHarvestMission(u, 5);
            m.returnPrepared = true;
        }
        if (!m.dockGranted && m.approachCell >= 0
            && static_cast<int>(u->QueuedMission) < 0 && !u->Destination
            && frame() - m.approachFrame >= 30
            && (static_cast<int>(u->CurrentMission) == 5 || lostHarvestApproach(m))) {
            const int here = position(u);
            if (std::abs(here % Width - m.approachCell % Width) > 1
                || std::abs(here / Width - m.approachCell / Width) > 1) {
                m.approachCell = -1;
                m.stageRetryFrame = frame() + 15;
                nxlog("NDOCK restage f=%d u=%lu ref=%lu", frame(), m.id, m.refinery);
            }
        }
        if (m.dockGranted) {
            const int mission = static_cast<int>(u->CurrentMission);
            // A move or a fresh Harvest can supersede Enter after the radio
            // link is gone. Neither mission owns a dock. Leaving the grant
            // set blocks every other loaded miner at this refinery forever.
            // committedReturn above protects linked, hidden and unloading units.
            const int queued = static_cast<int>(u->QueuedMission);
            if (!b || (!dockingMission(queued) && frame() - m.dockFrame >= 30)) {
                m.dockGranted = false; m.dockSent = false;
                m.nextDockAttempt = frame() + 30;
                m.approachCell = -1;
                m.stageRetryFrame = m.nextDockAttempt;
                nxlog("NDOCK retry f=%d u=%lu ref=%lu mission=%d queued=%d", frame(),
                      m.id, m.refinery, mission, queued);
                // A manual order always wins. Do not overwrite a new move
                // just to release a grant. Rejoin the normal queue on retry.
                if (mission == 5 || mission == 11)
                    nxminerhooks::SetManagedHarvestMission(u, 5);
            }
        }
        if (!b && frame() >= m.nextDockAttempt) {
            m.refinery = 0; m.approachCell = -1;
            nxminer::EnginePaths paths(u);
            nxminer::RouteSearch search(nxminer::EnginePaths::NodeCount,paths.sourceNode());
            if (!bindReturnRefinery(m, paths, search)) {
                m.nextDockAttempt = frame() + 30;
                continue;
            }
            b = returnRefinery(m);
            if (b && !canTeleport(u)) approachRefinery(m, b, paths, search);
        } else if (b && !canTeleport(u) && !m.dockGranted && m.approachCell < 0 && frame() >= m.stageRetryFrame) {
            nxminer::EnginePaths paths(u);
            nxminer::RouteSearch search(nxminer::EnginePaths::NodeCount,paths.sourceNode());
            approachRefinery(m, b, paths, search);
        }
        if (b) queues[m.refinery].push_back(&m);
    }

    overflowReturns(queues);
    for (auto& queue : queues) {
        auto& waiting = queue.second;
        BuildingClass* b = returnRefinery(*waiting.front());
        if (!b || occupiedRefinery(b)) continue;
        bool granted = false;
        for (const Miner* m : waiting) if (m->dockGranted || committedReturn(m->unit)) granted = true;
        if (granted) continue;
        const int door = refineryDoor(b);
        Miner* first = nullptr;
        Miner* remote = nullptr;
        int remoteGap = nxminer::Unreachable;
        int nearest = nxminer::Unreachable;
        for (Miner* m : waiting) {
            UnitClass* u = m->unit;
            if (!onMap(u) || u->TubeIndex >= 0 || frame() < m->nextDockAttempt) continue;
            const int here = position(u);
            // Cover the full 12-route-cell staging envelope, including a
            // side cell whose approach bends around a building. Apply the
            // same radius to the cheap lower-bound filter and exact paths.
            if (!canTeleport(u) && (std::abs(here % Width - door % Width) > 12
                || std::abs(here / Width - door / Width) > 12)) continue;
            nxminer::EnginePaths paths(u);
            const int source = paths.sourceNode();
            if (source != m->dockRoadSource || buildingHash != m->dockRoadTopology) {
                m->dockRoad = paths.distanceToDockFromUnit(b,door);
                const char* verify=std::getenv("RA2AI_VERIFY_DOCK_ROUTES");
                if(verify && verify[0]=='1') {
                    const auto full=paths.distancesFromUnit();
                    const int reference=paths.distanceToDock(full,b,door);
                    nxlog("NDOCK parity f=%d u=%lu new=%d old=%d same=%d",
                          frame(),m->id,m->dockRoad,reference,m->dockRoad==reference);
                    if(m->dockRoad!=reference)m->dockRoad=reference;
                }
                m->dockRoadSource = source; m->dockRoadTopology = buildingHash;
            }
            if (m->dockRoad == nxminer::Unreachable) {
                const int gap = chronoDockGap(u, b, paths);
                if (gap < remoteGap || (gap == remoteGap && remote && m->id < remote->id)) {
                    remote = m;
                    remoteGap = gap;
                }
                continue;
            }
            if (m->dockRoad > 12000 && !canTeleport(u)) continue;
            if (m->dockRoad < nearest || (m->dockRoad == nearest && first && m->id < first->id)) {
                first = m; nearest = m->dockRoad;
            }
        }
        // Keep comparing every potentially closer queued car, but commit the
        // winner only near the entrance. An unusual winding apron route may
        // exceed six cells even at its waiting spot; arriving there also
        // permits entry so such a queue cannot become permanently stuck.
        if (!first) first = remote;
        const int firstCell = first ? position(first->unit) : -1;
        const bool atWaitingSpot = first && first->approachCell >= 0
            && std::abs(firstCell % Width - first->approachCell % Width) <= 1
            && std::abs(firstCell / Width - first->approachCell / Width) <= 1;
        // A loaded chrono miner uses the same nearest-first queue, but can
        // enter immediately from the field. This is a normal unloading trip.
        const bool ready = first && (canTeleport(first->unit) || first->dockRoad <= 6000 || atWaitingSpot);
        if (ready) {
            if (traceDock) for (const Miner* m : waiting) {
                const int here = position(m->unit);
                const int lower = std::max(std::abs(here % Width - door % Width),
                                           std::abs(here / Width - door / Width));
                const char* state = !onMap(m->unit) || m->unit->TubeIndex >= 0 ? "unavailable"
                    : frame() < m->nextDockAttempt ? "retry-wait"
                    : lower > 12 ? "outside-window" : "measured";
                nxlog("NDOCK candidate f=%d u=%lu ref=%lu road=%.3f lower=%d state=%s chosen=%d",
                      frame(), m->id, m->refinery, m->dockRoad / 1000.0, lower, state, m == first);
            }
            clickGrantedDock(*first, b);
        }
    }
}
