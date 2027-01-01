#pragma once
// Included inside nxsellctl, after the ordinary damage helpers.
static std::set<DWORD> loggedSpawns;
inline double salvoBuildingDamage(double raw,WarheadTypeClass* wh,BuildingClass* b,const CoordStruct& aim) {
    if(!wh || wh->CellSpread<=0)return targetDamage(raw,wh,b);
    // Native DamageArea adds one damage group per occupied foundation cell,
    // not one per building. Use the actual footprint and radial falloff.
    const auto* cells=game_GetFoundation(b->Type,false);
    if(!cells)return targetDamage(raw,wh,b);
    double damage=0;
    for(int i=0;i<256;++i) {
        int x=cells[i].X,y=cells[i].Y;
        if(x==0x7fff && y==0x7fff)break;
        if(std::abs(x)>256 || std::abs(y)>256)return targetDamage(raw,wh,b);
        int cx=b->Location.X/256+x,cy=b->Location.Y/256+y;
        double radius=std::hypot(cx*256+128.0-aim.X,cy*256+128.0-aim.Y);
        if(cx==aim.X/256 && cy==aim.Y/256)radius=0;
        if(radius<=wh->CellSpread*256.0)
            damage+=targetDamage(raw,wh,b,int(std::floor(radius+0.5)));
    }
    return damage;
}
inline bool salvoAllied(HouseClass* a,HouseClass* b) {
    using Fn=bool(__thiscall*)(HouseClass*,HouseClass*);
    return a && b && (a==b || reinterpret_cast<Fn>(0x4F9A50)(a,b));
}
inline bool salvoLive(TechnoClass* u) {
    return u && u->Owner && u->IsAlive && u->Health>0 && !u->InLimbo && u->IsOnMap;
}
inline TechnoTypeClass* salvoType(TechnoClass* u) {
    using Fn=TechnoTypeClass*(__thiscall*)(TechnoClass*);
    return vt<Fn>(u,0x84)(u);
}
inline WeaponTypeClass* salvoWeapon(TechnoClass* u,AbstractClass* target) {
    using Select=int(__thiscall*)(TechnoClass*,AbstractClass*);
    using Get=WeaponStruct*(__thiscall*)(TechnoClass*,int);
    int slot=vt<Select>(u,0x2E4)(u,target);
    if(slot<0 || slot>=TechnoTypeClass::MaxWeapons)return nullptr;
    auto* entry=vt<Get>(u,0x3F8)(u,slot);
    return entry ? entry->WeaponType : nullptr;
}
inline double salvoFirepower(TechnoClass* u,TechnoTypeClass* type) {
    double value=u->FirepowerMultiplier*u->Owner->FirepowerMultiplier;
    if(hasAbility(u,type,&AbilitiesStruct::FIREPOWER))value*=RulesClass::Instance->VeteranCombat;
    return value;
}
inline double childDamage(double raw,WarheadTypeClass* wh,AircraftClass* child) {
    if(!ordinary(wh) || raw<=0 || child->IronCurtainTimer.GetTimeLeft()>0)return 0;
    double armor=child->ArmorMultiplier*child->Owner->ArmorMultiplier*child->Owner->Type->ArmorAircraftMult;
    if(hasAbility(child,child->Type,&AbilitiesStruct::STRONGER))armor*=RulesClass::Instance->VeteranArmor;
    if(armor<=0 || !std::isfinite(armor))return 0;
    using Damage=int(__fastcall*)(int,const WarheadTypeClass*,Armor,int);
    return std::max(0,reinterpret_cast<Damage>(0x489180)(std::max(1,int(std::floor(raw/armor+0.5))),wh,child->Type->Armor,0));
}
inline void spawnedSalvos(std::vector<Target>& targets,const std::map<AbstractClass*,std::size_t>& byPointer) {
    static int previous=-1;
    if(frame()<previous)loggedSpawns.clear();
    previous=frame();
    struct Child {AircraftClass* unit; CoordStruct aim;};
    std::vector<Child> children; std::vector<nxsalvo::Threat> threats;
    auto* aircraft=AircraftClass::Array.get(); auto* rules=RulesClass::Instance.get();
    if(!aircraft || !aircraft->Items)return;
    for(int i=0;i<aircraft->Count;++i) {
        auto* u=aircraft->Items[i]; if(!salvoLive(u) || !u->Type || !u->Type->Spawned || u->Ammo==0)continue;
        AbstractClass* aim=u->Target;
        SpawnManagerClass* manager=u->SpawnOwner ? u->SpawnOwner->SpawnManager : nullptr;
        bool committed=false;
        if(manager)for(int n=0;n<manager->SpawnedNodes.Count;++n) {
            auto* node=manager->SpawnedNodes.Items[n]; if(!node || node->Unit!=u)continue;
            committed=node->Status==SpawnNodeStatus::TakeOff || node->Status==SpawnNodeStatus::Preparing
                || node->Status==SpawnNodeStatus::Attacking;
            if(!aim && committed)aim=manager->Target;
            break;
        }
        if(manager && !committed)continue; // Docked, returning and reloading are not a volley.
        auto found=byPointer.find(aim);
        RocketLocomotionClass* loco=nullptr; RocketStruct* rocket=nullptr; WarheadTypeClass* wh=nullptr;
        if(u->Type->MissileSpawn) {
            if(!u->Locomotor.get())continue;
            // Only stock rocket types: Ares custom missile data lives outside YRpp.
            if(u->Type==rules->DMisl.Type) {rocket=&rules->DMisl;wh=rules->DMislWarhead;}
            else if(u->Type==rules->V3Rocket.Type) {rocket=&rules->V3Rocket;wh=rules->V3Warhead;}
            else if(u->Type==rules->CMisl.Type) {rocket=&rules->CMisl;wh=rules->CMislWarhead;}
            else continue;
            loco=static_cast<RocketLocomotionClass*>(u->Locomotor.get());
            if(loco->SpawnerIsElite)wh=rocket==&rules->DMisl ? rules->DMislEliteWarhead
                : rocket==&rules->V3Rocket ? rules->V3EliteWarhead : rules->CMislEliteWarhead;
            // Rocket targets can be cleared after launch, or when their ship dies.
            if(found==byPointer.end() && loco->MissionState>0) {
                for(unsigned t=0;t<targets.size();++t) {
                    auto* b=targets[t].building; const auto& p=loco->MovingDestination;
                    if(p.X/256>=b->Location.X/256 && p.Y/256>=b->Location.Y/256
                       && p.X/256<b->Location.X/256+game_GetFW(b->Type)
                       && p.Y/256<b->Location.Y/256+game_GetFH(b->Type,false)) {found=byPointer.find(b);break;}
                }
            }
        }
        if(found==byPointer.end())continue;
        Target& target=targets[found->second]; auto* b=target.building;
        if(salvoAllied(u->Owner,b->Owner))continue;
        double raw=0,eta=0; CoordStruct destination=b->Location;
        if(rocket) {
            raw=loco->SpawnerIsElite ? rocket->EliteDamage : rocket->Damage;
            destination=loco->MovingDestination;
            // Optimistic interception budget includes launch/turn/acceleration.
            // Failure even with this extra flight time is a strong sell signal.
            double speed=std::max(1.0,std::max(double(u->Type->Speed),loco->CurrentSpeed));
            const bool launching=loco->CurrentSpeed<=0;
            eta=(distance(u->Location,destination)+(launching ? 2*std::max(0,rocket->Altitude) : 0))/speed
                +(launching ? std::max(0,loco->MissionTimer.GetTimeLeft())+std::max(0,rocket->TiltFrames) : 0)
                +std::max(0.0,speed-loco->CurrentSpeed)/std::max(0.1,double(rocket->Acceleration));
        } else {
            if(!committed || !u->Target)continue;
            auto* weapon=salvoWeapon(u,b);
            if(!weapon || !ordinary(weapon->Warhead) || weapon->Damage<=0 || weapon->Spawner)continue;
            wh=weapon->Warhead;
            // The next attack pass only; future reloads/return trips do not count.
            raw=weapon->Damage*std::max(1,weapon->Burst)*salvoFirepower(u,u->Type);
            eta=std::max(1.0,(distance(u->Location,destination)-weapon->Range)/std::max(1,u->Type->Speed))
                +std::max(0,u->DiskLaserTimer.GetTimeLeft());
        }
        double damage=salvoBuildingDamage(raw,wh,b,destination); if(damage<=0)continue;
        ++target.incoming;
        threats.push_back({double(u->Health),damage,std::max(1.0,eta),unsigned(found->second)});
        children.push_back({u,destination});
    }
    if(threats.empty())return;
    // Already fired AA continues to intercept while its launcher is reloading.
    // Count each live projectile once, with its actual remaining damage.
    auto* bullets=BulletClass::Array.get();
    if(bullets && bullets->Items)for(int i=0;i<bullets->Count;++i) {
        auto* bullet=bullets->Items[i];
        if(!bullet || !bullet->IsAlive || bullet->InLimbo || bullet->Health<=0 || !bullet->Type || !bullet->Type->AA)continue;
        for(unsigned t=0;t<threats.size();++t)if(bullet->Target==children[t].unit) {
            double speed=std::sqrt(bullet->Velocity.X*bullet->Velocity.X+bullet->Velocity.Y*bullet->Velocity.Y+bullet->Velocity.Z*bullet->Velocity.Z);
            if(speed>0 && distance(bullet->Location,children[t].unit->Location)/speed<threats[t].impact)
                threats[t].hp-=childDamage(double(bullet->Health)*bullet->DamageMultiplier/256.,bullet->WH,children[t].unit);
            break;
        }
    }
    std::vector<nxsalvo::Defense> defense;
    auto* units=TechnoClass::Array.get();
    if(units && units->Items)for(int i=0;i<units->Count;++i) {
        auto* u=units->Items[i];
        if(!salvoLive(u) || u->Deactivated || u->EMPLockRemaining || u->TemporalTargetingMe
           || u->BeingWarpedOut || u->WarpingOut || u->Transporter || u->Ammo==0)continue;
        auto* type=salvoType(u); if(!type)continue;
        using What=AbstractType(__thiscall*)(TechnoClass*);
        if(vt<What>(u,0x2C)(u)==AbstractType::Building) {
            auto* b=static_cast<BuildingClass*>(u);
            using Online=bool(__thiscall*)(TechnoClass*);
            // HasPower alone is the building's switch, not house-grid power.
            if(!vt<Online>(u,0x350)(u) || b->CurrentMission==Mission::Construction
                || b->CurrentMission==Mission::Selling || b->QueuedMission==Mission::Selling)continue;
        }
        nxsalvo::Defense gun; gun.ready=std::max(1,u->DiskLaserTimer.GetTimeLeft());
        gun.ammo=type->Ammo>=0 ? u->Ammo : -1; gun.lanes.resize(threats.size()); bool useful=false;
        for(unsigned t=0;t<threats.size();++t) {
            auto* child=children[t].unit; auto* b=targets[threats[t].target].building;
            if(!salvoAllied(u->Owner,b->Owner) || salvoAllied(u->Owner,child->Owner))continue;
            auto* weapon=salvoWeapon(u,child);
            if(!weapon || !weapon->Projectile || !weapon->Projectile->AA || !ordinary(weapon->Warhead)
               || weapon->Damage<=0 || weapon->ROF<=0 || weapon->Spawner)continue;
            // Shared AA may retarget optimistically, but never shoots two children
            // with one reload. Remote, disabled and out-of-ammo AA contribute zero.
            auto& lane=gun.lanes[t]; const auto& p=child->Location; const auto& end=children[t].aim;
            if(!nxsalvo::window(double(p.X)-u->Location.X,double(p.Y)-u->Location.Y,double(p.Z)-u->Location.Z,
                    double(end.X)-p.X,double(end.Y)-p.Y,double(end.Z)-p.Z,weapon->Range,
                    threats[t].impact,lane.enter,lane.leave))continue;
            lane.damage=childDamage(weapon->Damage*salvoFirepower(u,type),weapon->Warhead,child);
            if(!weapon->Projectile->Inviso && !weapon->IsLaser && !weapon->IsElectricBolt) {
                if(weapon->Speed<=0) {lane.damage=0;continue;}
                lane.flight=weapon->Range/double(weapon->Speed);
            }
            double period=weapon->ROF*u->Owner->ROFMultiplier;
            if(hasAbility(u,type,&AbilitiesStruct::ROF))period*=rules->VeteranROF;
            // Burst rounds share a reload. Using their average cadence gives AA
            // the benefit of the doubt rather than forcing a speculative sale.
            gun.period=std::max(gun.period,period/std::max(1,weapon->Burst));
            useful=useful || lane.damage>0;
        }
        if(useful)defense.push_back(gun);
    }
    auto hp=nxsalvo::survivors(threats,defense);
    for(unsigned t=0;t<threats.size();++t) {
        const auto& hit=threats[t];
        if(loggedSpawns.insert(children[t].unit->UniqueID).second)
            nxlog("NSALVO f=%d child=%lu type=%s building=%lu damage=%.1f eta=%.1f aa=%u intercepted=%d aim=(%d,%d,%d)",
                frame(),(unsigned long)children[t].unit->UniqueID,children[t].unit->Type->ID,
                (unsigned long)targets[hit.target].building->UniqueID,hit.damage,hit.impact,
                unsigned(defense.size()),hp[t]<=0,children[t].aim.X,children[t].aim.Y,children[t].aim.Z);
        if(hp[t]>0)targets[hit.target].prediction.spawnedShots.push_back({hit.impact,hit.damage,0});
    }
}
