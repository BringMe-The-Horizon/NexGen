#pragma once

// Native, target-only moving fire. Included after the NexGen engine helpers.
// Player input is queued; simulation changes happen only at Event::Execute.
#include <CommandClass.h>
#include <IndexClass.h>

static bool nx_run_fire_hooks_ready();
namespace nxrunfire {
constexpr unsigned char TargetMission = 0x7e; // NexGen-only MegaMission payload
static bool playerEnabled = false;
struct Command { void** vtable; };
static Command command{};
static int savedBinding = 0;

// MSVC's CommandClass has ONE deleting-destructor slot. Do not derive it with
// MinGW (different destructor ABI), or grow the native vector with GCC methods.
static void* __thiscall destroy(Command* self, unsigned) { return self; }
static const char* __thiscall name(const Command*) { return "NexGenRunFireTarget"; }
static const wchar_t* __thiscall uiName(const Command*) { return L"跑打点杀"; }
static const wchar_t* __thiscall description(const Command*) {
    return L"按住此快捷键并左键点击敌方单位或建筑，让可移动攻击的单位保持原移动目的地，攻击指定目标。";
}
static bool __thiscall no(const Command*, int) { return false; }
static bool __thiscall onPress(const Command*, int key) { return !(key & 0x800); }
static void __thiscall execute(const Command*, int) {} // a held modifier, not a toggle
static void* commandVtable[]{
    reinterpret_cast<void*>(&destroy), reinterpret_cast<void*>(&name),
    reinterpret_cast<void*>(&uiName), reinterpret_cast<void*>(0x536CC0), // native Control category
    reinterpret_cast<void*>(&description), reinterpret_cast<void*>(&no),
    reinterpret_cast<void*>(&onPress), reinterpret_cast<void*>(&no), reinterpret_cast<void*>(&execute)
};

inline std::string playerSetting() {
    return nxini::lower(nxini::read("FinishingTouches", "EnablePlayerRunFireTargeting", "no"));
}

inline void registerCommand() {
    playerEnabled = playerSetting() == "yes";
    if (!playerEnabled || !nx_run_fire_hooks_ready()) return;
    savedBinding = std::strtol(nxini::read("Hotkey", "NexGenRunFireTarget", "0", ".\\keyboardmd.ini").c_str(), nullptr, 0);
    auto* array = CommandClass::Array.get();
    for (int i = 0; i < array->Count; ++i)
        if (array->Items[i] == reinterpret_cast<CommandClass*>(&command)) return;
    command.vtable = commandVtable;
    auto* entry = &command;
    using Add = bool (__thiscall*)(void*, Command**);
    reinterpret_cast<Add>(0x538780)(array, &entry);
}

inline void restoreReservedBinding() {
    // Vanilla overwrites Space/Escape/Delete AFTER loading KeyboardMD.ini.
    // Respect an explicit saved binding of our command on the next launch too.
    if (!playerEnabled || !command.vtable ||
        (savedBinding != VK_SPACE && savedBinding != VK_ESCAPE && savedBinding != VK_DELETE)) return;
    auto* hotkeys = reinterpret_cast<IndexClass<int, Command*>*>(0x87F680);
    for (int i = 0; i < hotkeys->IndexCount; ++i)
        if (hotkeys->IndexTable[i].ID == savedBinding) hotkeys->IndexTable[i].Data = &command;
}

inline bool held() {
    // Use the engine keyboard state and the LIVE native hotkey table. This
    // honors rebinding/unbinding and release immediately, without a sticky latch
    // or GetAsyncKeyState (which sees input from outside the game).
    if (!playerEnabled) return false;
    auto* hotkeys = reinterpret_cast<IndexClass<int, Command*>*>(0x87F680);
    using State = short (__fastcall*)(unsigned);
    const auto down = [](unsigned key) { return (reinterpret_cast<State>(0x53EC70)(key) & 0x8000) != 0; };
    const int modifiers = (down(VK_SHIFT) ? 0x100 : 0) |
                         (down(VK_CONTROL) ? 0x200 : 0) | (down(VK_MENU) ? 0x400 : 0);
    for (int i = 0; i < hotkeys->IndexCount; ++i) {
        const auto& binding = hotkeys->IndexTable[i];
        if (binding.Data == &command && (binding.ID & 0xff) &&
            (binding.ID & 0x700) == modifiers && down(static_cast<unsigned char>(binding.ID))) return true;
    }
    return false;
}

inline bool living(TechnoClass* t) {
    return t && t->IsAlive && t->Health > 0 && !t->InLimbo && t->IsOnMap &&
           t->Owner && !t->Owner->Defeated && !t->BeingWarpedOut;
}
inline bool permitted(HouseClass* h) {
    return h && (nx_player_tactical_active(h) ||
        (h->IsHumanPlayer || h == HouseClass::CurrentPlayer ? playerEnabled : nxsellctl::ai(h)));
}
inline bool capable(TechnoClass* t) {
    if (!living(t) || !permitted(t->Owner)) return false;
    const auto kind = nxprimary::kind(t);
    if (kind != AbstractType::Unit && kind != AbstractType::Infantry && kind != AbstractType::Aircraft) return false;
    using Type = TechnoTypeClass* (__thiscall*)(TechnoClass*);
    auto* type = nxsellctl::vt<Type>(t, 0x84)(t);
    return type && type->OpportunityFire;
}
inline bool moving(TechnoClass* t) {
    return capable(t) && t->CurrentMission == Mission::Move &&
           static_cast<FootClass*>(t)->Destination;
}
// AI recognition can reveal an enemy sub anywhere. That must not extend
// the local launch envelope of an individual destroyer. Keep human orders,
// the aircraft's own depth charges and other launchers on native rules.
inline bool outsideSonar(TechnoClass* unit, AbstractClass* target) {
    if(!g_ai_disabled || !target || !nxsellctl::ai(unit->Owner) ||
       nxprimary::kind(unit)!=AbstractType::Unit)return false;
    auto* type=static_cast<UnitClass*>(unit)->Type;
    if(!type || _stricmp(type->ID,"DEST") || !type->Spawns || _stricmp(type->Spawns->ID,"ASW"))return false;
    using Kind=AbstractType (__thiscall*)(AbstractClass*);
    const auto kind=reinterpret_cast<Kind>((*reinterpret_cast<void***>(target))[0x2C/4])(target);
    if(kind!=AbstractType::Unit)return false;
    auto* victim=static_cast<UnitClass*>(target);
    if(!victim->Type || !victim->Type->Underwater)return false;
    using Get=WeaponStruct* (__thiscall*)(TechnoClass*,int);
    const auto* launcher=nxsellctl::vt<Get>(unit,0x3F8)(unit,1);
    if(!launcher || !launcher->WeaponType || !launcher->WeaponType->Spawner)return false;
    const int range=launcher->WeaponType->Range;
    const auto sonar=static_cast<long long>(std::max(0,type->SensorsSight))*256;
    const auto limit=range<0 ? sonar : std::min<long long>(range,sonar);
    const long long dx=unit->Location.X-victim->Location.X,dy=unit->Location.Y-victim->Location.Y;
    return dx*dx+dy*dy>limit*limit;
}
inline bool weaponAllows(TechnoClass* unit, TechnoClass* target) {
    using Select = int (__thiscall*)(TechnoClass*, AbstractClass*);
    using GetWeapon = WeaponStruct* (__thiscall*)(TechnoClass*, int);
    using Error = FireError (__thiscall*)(TechnoClass*, AbstractClass*, int, bool);
    const int index = nxsellctl::vt<Select>(unit, 0x2E4)(unit, target);
    if (index < 0 || index >= TechnoTypeClass::MaxWeapons) return false;
    const auto* weapon = nxsellctl::vt<GetWeapon>(unit, 0x3F8)(unit, index);
    if (!weapon || !weapon->WeaponType) return false;
    if (index==1 && outsideSonar(unit,target)) return false;
    const auto error = nxsellctl::vt<Error>(unit, 0x3C0)(unit, target, index, true);
    return error != FireError::ILLEGAL && error != FireError::CANT;
}
inline void setTarget(TechnoClass* unit, AbstractClass* target) {
    using Set = void (__thiscall*)(TechnoClass*, AbstractClass*);
    nxsellctl::vt<Set>(unit, 0x3C8)(unit, target);
}
inline bool inRange(TechnoClass* unit, TechnoClass* target) {
    using Select = int (__thiscall*)(TechnoClass*, AbstractClass*);
    using Close = bool (__thiscall*)(TechnoClass*, AbstractClass*, int);
    const int index = nxsellctl::vt<Select>(unit, 0x2E4)(unit, target);
    // Native GetFireError's range branch calls this same virtual slot (0x3A8).
    return index >= 0 && index < TechnoTypeClass::MaxWeapons &&
           nxsellctl::vt<Close>(unit, 0x3A8)(unit, target, index);
}
inline bool automaticVisible(TechnoClass* unit,TechnoClass* target) {
    // Automatic fallback observes the existing recognition permissions. It
    // must not turn target-only firing into unconditional spy/cloak detection.
    auto* cell=MapClass::Instance->TryGetCellAt(CellStruct{short(target->Location.X/256),short(target->Location.Y/256)});
    const int house=unit->Owner->ArrayIndex;
    if(target->CloakState==CloakState::Cloaked && (!cell || !cell->Sensors_InclHouse(house)))return false;
    if(!target->Disguised || target->InfantryBlinkTimer.GetTimeLeft()>0 || target->DisguiseBlinkTimer.GetTimeLeft()>0 ||
       nxdisguise::recognizes(unit,target) || cell && cell->DisguiseSensors_InclHouse(house))return true;
    auto* all=TechnoClass::Array.get();
    using Type=TechnoTypeClass* (__thiscall*)(TechnoClass*);
    for(int i=0;i<all->Count;++i) {
        auto* detector=all->Items[i];
        if(!living(detector) || detector->Owner!=unit->Owner)continue;
        if(detector->Target==target)return true;
        auto* type=nxsellctl::vt<Type>(detector,0x84)(detector);
        if(type && type->DetectDisguise && std::hypot(double(detector->Location.X-target->Location.X),
                double(detector->Location.Y-target->Location.Y))<=type->DetectDisguiseRange*256.)return true;
    }
    return false;
}
struct Lock {
    TechnoClass* unit; TechnoClass* target; HouseClass* owner;
    DWORD unitID, targetID;
    bool ruleAim = false;
};
static std::map<DWORD, Lock> locks;
static int lastFrame = -1;

inline bool assign(TechnoClass* unit, TechnoClass* target, HouseClass* owner, bool ruleAim=false) {
    if (!nx_run_fire_hooks_ready() || !capable(unit) || unit->Owner!=owner || nx_gas_owned(unit)) return false;
    // The native Move event can already have installed a destination but
    // still be queued behind Attack for one tick. Bind the requested gun
    // target before the engine tries to acquire an unrelated enemy.
    const bool queued=ruleAim && unit->QueuedMission==Mission::Move;
    if ((!queued && unit->CurrentMission!=Mission::Move) ||
        (ruleAim && !queued && unit->QueuedMission!=Mission::None) ||
        !static_cast<FootClass*>(unit)->Destination || !nxprimary::enemy(target, owner) ||
        !weaponAllows(unit,target)) return false;
    locks[unit->UniqueID] = {unit, target, owner, unit->UniqueID, target->UniqueID,ruleAim};
    setTarget(unit, target); // never SetDestination, QueueMission or ForceMission
    if (ruleAim && unit->Target!=target) {
        locks.erase(unit->UniqueID);
        return false;
    }
    if (queued)
        nxlog("NXOWN queued-aim f=%d h=%d uid=%u target=%u old=%d",int(Unsorted::CurrentFrame),
              owner->ArrayIndex,unit->UniqueID,target->UniqueID,int(unit->CurrentMission));
    nxlog("NRUNFIRE target unit=%p id=%lu target=%p id=%lu dest=%p mission=%d", unit,
          unit->UniqueID, target, target->UniqueID, static_cast<FootClass*>(unit)->Destination, int(unit->CurrentMission));
    return true;
}
inline TechnoClass* resolve(const NxTargetClass& encoded) {
    if (encoded.m_RTTI != static_cast<unsigned char>(AbstractType::Abstract)) return nullptr;
    // Native target-index lookup, then membership validation before dereference.
    using Resolve = AbstractClass* (__thiscall*)(const NxTargetClass*);
    auto* object = reinterpret_cast<Resolve>(0x6E6E20)(&encoded);
    return nx_live_techno(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(object)));
}
inline bool event(NxEventClass* e) {
    if (e->Type == 4 && e->Data.Mega.Mission == TargetMission) {
        assign(resolve(e->Data.Mega.Whom), resolve(e->Data.Mega.Target), nx_resolve_house(e->HouseIndex));
        return true; // reserved payload must never reach native mission tables
    }
    // Explicit subsequent orders cancel the preference; ordinary orders still
    // execute untouched. Delayed/planned orders cancel only when executed.
    if ((e->Type == 4 && !e->Data.Mega.IsPlanningEvent) || e->Type == 5 ||
        e->Type == 6 || e->Type == 7 || e->Type == 9) {
        if (auto* unit = resolve(e->Data.Mega.Whom)) locks.erase(unit->UniqueID);
    }
    return false;
}
inline bool click(TechnoClass* target, unsigned action) {
    auto* player = HouseClass::CurrentPlayer.get();
    const bool mixedNoMove = action == static_cast<unsigned>(Action::NoMove);
    if ((action != static_cast<unsigned>(Action::Attack) && !mixedNoMove) || !held() ||
        !nx_run_fire_hooks_ready() || !nxprimary::enemy(target, player)) return false;
    bool consumed = false;
    auto& selected = ObjectClass::CurrentObjects.get();
    // Native DecideAction can return NoMove for tanks mixed with dogs, depending
    // on selection order. Let an actually eligible moving shooter authorize
    // this click; a dog-only or otherwise ineligible selection stays native.
    if (mixedNoMove) {
        bool eligible = false;
        for (int i = 0; i < selected.Count && !eligible; ++i) {
            auto* unit = nx_live_techno(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(selected.Items[i])));
            eligible = moving(unit) && unit->Owner == player && weaponAllows(unit, target);
        }
        if (!eligible) return false;
    }
    for (int i = 0; i < selected.Count; ++i) {
        auto* unit = nx_live_techno(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(selected.Items[i])));
        if (!living(unit) || unit->Owner != player) continue;
        consumed = true; // mixed selection: never stop/chase with ineligible units
        if (!moving(unit) || !weaponAllows(unit, target)) continue;
        NxEventClass e{};
        e.Type = 4;
        e.HouseIndex = static_cast<int8_t>(player->ArrayIndex);
        game_TargetCtor(&e.Data.Mega.Whom, unit);
        game_TargetCtor(&e.Data.Mega.Target, target);
        e.Data.Mega.Mission = TargetMission;
        e.Data.Mega.Follow.m_ID = e.Data.Mega.Whom.m_ID;
        EventClass::AddEvent(*reinterpret_cast<const EventClass*>(&e), static_cast<int>(timeGetTime()));
    }
    return consumed;
}
// Spawner targets can be assigned during OpportunityFire without an
// ordinary weapon fire event. Drop a distant contact before dispatch and
// clear the queued spawn target as well. Leave the ship's route untouched.
inline void limitAswLaunches() {
    if (!g_ai_disabled) return;
    auto* units=UnitClass::Array.get();
    if (!units || !units->Items) return;
    for (int i=0;i<units->Count;++i) {
        auto* ship=units->Items[i];
        if (!ship || !ship->SpawnManager || !living(ship)) continue;
        auto* manager=ship->SpawnManager;
        if (!manager->SpawnType || _stricmp(manager->SpawnType->ID,"ASW") ||
            !nxsellctl::ai(ship->Owner)) continue;
        if (outsideSonar(ship,ship->Target)) setTarget(ship,nullptr);
        if (outsideSonar(ship,manager->Target) || outsideSonar(ship,manager->NewTarget)) {
            // SpawnManagerClass::ResetTarget in the linked YRpp headers.
            using Reset=void (__thiscall*)(SpawnManagerClass*);
            reinterpret_cast<Reset>(0x6B7BB0)(manager);
        }
    }
}
inline void tick() {
    limitAswLaunches();
    const int now = static_cast<int>(Unsorted::CurrentFrame);
    if (now < lastFrame) locks.clear();
    lastFrame = now;
    if (locks.empty()) return;
    // One live-index pass per frame; never dereference retained dead pointers.
    std::map<TechnoClass*, DWORD> live;
    auto* array = TechnoClass::Array.get();
    for (int i = 0; i < array->Count; ++i) if (array->Items[i]) live[array->Items[i]] = array->Items[i]->UniqueID;
    for (auto it = locks.begin(); it != locks.end();) {
        const auto lock = it->second;
        const auto u = live.find(lock.unit), t = live.find(lock.target);
        const bool unitLive = u != live.end() && u->second == lock.unitID;
        if (unitLive && (nx_gas_owned(lock.unit) || nx_magnetic_motion(lock.unit))) {
            it = locks.erase(it);
            continue;
        }
        if (!unitLive || t == live.end() || t->second != lock.targetID ||
            lock.unit->Owner != lock.owner || !capable(lock.unit) || !nxprimary::enemy(lock.target, lock.owner) ||
            outsideSonar(lock.unit,lock.target)) {
            if (unitLive && lock.unit->Target == lock.target) setTarget(lock.unit, nullptr);
            it = locks.erase(it);
        } else {
            // Reaching the waypoint naturally is not a cancellation. Preserve
            // the chosen target through the engine's Move -> Guard transition;
            // subsequent explicit orders still cancel in event().
            if (!moving(lock.unit) && !inRange(lock.unit, lock.target)) {
                // Guard can start chasing a retained out-of-range target. Keep
                // the preference, but expose it again only within weapon range.
                if (lock.unit->Target == lock.target) setTarget(lock.unit, nullptr);
            } else if (lock.unit->Target != lock.target && weaponAllows(lock.unit, lock.target)) {
                setTarget(lock.unit, lock.target);
            }
            ++it;
        }
    }
}
}
