#pragma once

// Narrow native harvest hooks for Yuri's Revenge 1.001 (gamemd.exe).
// Verified against YURI/gamemd.exe and the local IDA disassembly on 2026-09-14.
// Keep the callbacks and their state in NexGen; this file only owns the ABI.
#include <windows.h>
#include <utility>
#include <CellClass.h>
#include <BuildingClass.h>
#include <UnitClass.h>
#include <cstdint>

namespace nxminerhooks {

// UnitClass main vtable is 0x7F5C70. This slot is the native ore query used
// both by MoveToTiberium and by Harvest's "remember ore for next trip" path.
// Native 0x4DD0A0: ECX=this; [ESP+4]=out; [ESP+8]=range;
// [ESP+0xC]=scanClose (DWORD, currently unused); EAX=out; RET 0xC.
// Entry bytes: 83 EC 38 A1 88 3D 8B 00 53 8B D9.
constexpr std::uintptr_t ScanSlotAddress = 0x7F5FA8;
constexpr std::uintptr_t NativeScanAddress = 0x4DD0A0;

// Mission_Unload slot +0x23C. Native 0x73D630: ECX=this, EAX=delay,
// RET (no arguments). Entry bytes: 83 EC 70 53 55 56 8B F1 33 DB 57.
// 0x73E457 removes cargo; 0x73E51C sets phase 4 when cargo is empty.
// After refinery animation finishes, 0x73E1F6 clears Unloading and
// 0x73E254 queues Harvest. Cargo becoming zero alone is too early.
constexpr std::uintptr_t UnloadSlotAddress = 0x7F5EAC;
constexpr std::uintptr_t NativeUnloadAddress = 0x73D630;

// Compatible-refinery query at virtual +0x528. ECX=this; stack: TypeList*,
// unused DWORD, allowBusy DWORD; EAX=BuildingClass*/null; RET 0xC.
// 0x4DF040 entry: 51 53 8B 5C 24 0C 55 56 8B 43 10 57.
// Harvest uses &Type->Dock with flags (0,0), then (0,1) for a busy fallback.
constexpr std::uintptr_t DockSlotAddress = 0x7F6198;
constexpr std::uintptr_t NativeDockAddress = 0x4DF040;

using NativeScan = CellStruct* (__thiscall *)(UnitClass*, CellStruct*, int, DWORD);
using NativeUnload = int (__thiscall *)(UnitClass*);
using NativeDock = BuildingClass* (__thiscall *)(UnitClass*, TypeList<BuildingTypeClass*>*, DWORD, DWORD);

// Return true after writing *out to override the native search. Return false
// for disabled houses, manual orders, or units outside the manager's scope.
using ScanHandler = bool (*)(UnitClass*, CellStruct* out, int range, DWORD scanClose);
// Called after the native unloading mission returns on its empty-cargo,
// Unloading true -> false edge. The callback must check house enablement.
// It may clear Focus here, before the next Harvest mission restores old ore.
using UnloadHandler = void (*)(UnitClass*);
using DockHandler = bool (*)(UnitClass*, TypeList<BuildingTypeClass*>*, DWORD unusedFlag,
                             DWORD allowBusy, BuildingClass** result);

static NativeScan originalScan = nullptr;
static NativeUnload originalUnload = nullptr;
static NativeDock originalDock = nullptr;
static ScanHandler scanHandler = nullptr;
static UnloadHandler unloadHandler = nullptr;
static DockHandler dockHandler = nullptr;
static bool installed = false;

inline CellStruct NoOreCell() {
  // 0x4D30F0 initializes the native sentinel at 0x8B3D88 to {0,0}.
  return CellStruct{0, 0};
}

inline float Cargo(const UnitClass* unit) {
  return unit->Tiberium.Tiberium1 + unit->Tiberium.Tiberium2
       + unit->Tiberium.Tiberium3 + unit->Tiberium.Tiberium4;
}

inline void ClearRememberedOre(UnitClass* unit) {
  // Modern YRpp calls this ArchiveTarget; this checkout calls it Focus.
  // +0x218 is restored into Destination at 0x73E72A, before the ore query.
  // Do not call this checkout's JMP_THIS stub with MinGW: its compiler
  // prologue is not the original function's stack frame. Use the verified ABI.
  using SetFocusFn = void (__thiscall *)(UnitClass*, AbstractClass*);
  reinterpret_cast<SetFocusFn>(0x70C610)(unit, nullptr);
}

inline void SetOreDestination(UnitClass* unit, CellClass* cell) {
  ClearRememberedOre(unit);
  // MinGW's ordinary C++ virtual call ABI is not MSVC's. Read the engine
  // vtable explicitly, then invoke its slot with a __thiscall function pointer.
  using SetDestinationFn = void (__thiscall *)(UnitClass*, AbstractClass*, bool);
  auto** vtable = *reinterpret_cast<void***>(unit);
  reinterpret_cast<SetDestinationFn>(vtable[0x480 / sizeof(void*)])(unit, cell, true);
}

inline void SetManagedHarvestMission(UnitClass* unit, int mission, CellClass* target = nullptr) {
  // Only used outside a native mission callback. A queued MegaMission can
  // leave an old Guard pending after Harvest resumes. ForceMission resets
  // Current/QueuedMission, MissionStatus and UpdateTimer in one native call.
  SetOreDestination(unit, nullptr);
  auto** vtable = *reinterpret_cast<void***>(unit);
  using SetTargetFn = void (__thiscall *)(UnitClass*, AbstractClass*);
  reinterpret_cast<SetTargetFn>(vtable[0x3C8 / sizeof(void*)])(unit, nullptr);
  using ForceMissionFn = void (__thiscall *)(UnitClass*, int);
  reinterpret_cast<ForceMissionFn>(0x5B2FD0)(unit, mission);
  unit->IsHarvesting = false;
  if (target) SetOreDestination(unit, target);
}

inline void BeginNativeReturn(UnitClass* unit) {
  // Reproduce the native "current field exhausted while not full" transition:
  // 0x73EAF2 clears Focus; 0x73EAF8 sets Harvest status 2. That status starts
  // at 0x73EB2C and performs the refinery radio handshake without a full-load
  // requirement. It queues Enter only after the refinery accepted the link.
  // Only call at a managed trip-end or a verified failed return, never during
  // Enter/Unload, limbo, or an active player command.
  SetManagedHarvestMission(unit, 10);
  unit->MissionStatus = 2;
}

inline CellStruct* DelegateScan(UnitClass* unit, CellStruct* out,
                               int range, DWORD scanClose) {
  if (originalScan) return originalScan(unit, out, range, scanClose);
  *out = NoOreCell();
  return out;
}

// The unused EDX parameter is deliberate: __fastcall gives the same ECX
// receiver and callee-popped stack arguments as the native __thiscall ABI.
static CellStruct* __fastcall ScanThunk(UnitClass* unit, void*, CellStruct* out,
                                       int range, DWORD scanClose) {
  if (unit && unit->Type && unit->Type->Harvester && scanHandler
      && scanHandler(unit, out, range, scanClose)) return out;
  return DelegateScan(unit, out, range, scanClose);
}

inline bool StillExists(UnitClass* unit, DWORD uniqueID) {
  auto* units = UnitClass::Array.get();
  for (int i = 0; units && i < units->Count; ++i) {
    if (units->Items[i] == unit) return unit->UniqueID == uniqueID;
  }
  return false;
}

inline bool DockCandidateAllowed(UnitClass* unit, BuildingClass* building,
                                 TypeList<BuildingTypeClass*>* types, DWORD allowBusy) {
  if (!building || !building->Type || building->Owner != unit->Owner
      || !building->IsAlive || building->Health <= 0 || building->InLimbo || !types)
    return false;
  bool compatible = false;
  for (int i = 0; types->Items && i < types->Count; ++i)
    if (types->Items[i] == building->Type) { compatible = true; break; }
  if (!compatible) return false;
  // Preserve native 0x4DEF02..0x4DEF13 free-link gating. Root's route
  // calculation must additionally prove the actual refinery dock reachable.
  using HasFreeLinkFn = bool (__thiscall *)(BuildingClass*, TechnoClass*);
  if (allowBusy != 1 && !reinterpret_cast<HasFreeLinkFn>(0x65ADF0)(building, unit))
    return false;
  // Preserve native 0x4DEFDF..0x4DEFEF QueryCanEnter, including mod logic.
  // This is a query, not RequestLink; the native Harvest mission links later.
  using RadioQueryFn = int (__thiscall *)(UnitClass*, int, TechnoClass*);
  auto** vtable = *reinterpret_cast<void***>(unit);
  return reinterpret_cast<RadioQueryFn>(vtable[0x278 / sizeof(void*)])(unit, 15, building) == 1;
}

inline BuildingClass* DelegateDock(UnitClass* unit, TypeList<BuildingTypeClass*>* types,
                                  DWORD unusedFlag, DWORD allowBusy) {
  return originalDock ? originalDock(unit, types, unusedFlag, allowBusy) : nullptr;
}

static BuildingClass* __fastcall DockThunk(UnitClass* unit, void*,
    TypeList<BuildingTypeClass*>* types, DWORD unusedFlag, DWORD allowBusy) {
  BuildingClass* result = nullptr;
  // Other users of +0x528 include repairs and other building-list queries.
  // Only intercept the verified harvester Dock-list call shapes.
  if (unit && unit->Type && unit->Type->Harvester && dockHandler
      && types == &unit->Type->Dock && unusedFlag == 0 && allowBusy <= 1
      && dockHandler(unit, types, unusedFlag, allowBusy, &result)) return result;
  return DelegateDock(unit, types, unusedFlag, allowBusy);
}

static int __fastcall UnloadThunk(UnitClass* unit, void*) {
  const bool watch = unit && unit->Type && unit->Type->Harvester
                  && unit->Unloading && unloadHandler;
  const DWORD uniqueID = watch ? unit->UniqueID : 0;
  const int delay = originalUnload(unit);
  // Native unload is also used by passenger transports. Restrict notification
  // to surviving harvesters, and ignore interruptions with cargo still aboard.
  if (watch && StillExists(unit, uniqueID) && !unit->Unloading
      && Cargo(unit) <= 0.001f) unloadHandler(unit);
  return delay;
}

struct InstallResult {
  bool ok;
  const char* detail;
  DWORD win32Error;
};

inline InstallResult Install(ScanHandler onScan, UnloadHandler onUnloaded,
                             DockHandler onDock = nullptr) {
  static_assert(sizeof(void*) == 4, "Miner hooks require the 32-bit game ABI");
  if (!onScan || !onUnloaded) return {false, "missing miner callback", 0};
  auto* scanSlot = reinterpret_cast<std::uintptr_t*>(ScanSlotAddress);
  auto* unloadSlot = reinterpret_cast<std::uintptr_t*>(UnloadSlotAddress);
  auto* dockSlot = reinterpret_cast<std::uintptr_t*>(DockSlotAddress);
  const auto scanThunk = reinterpret_cast<std::uintptr_t>(&ScanThunk);
  const auto unloadThunk = reinterpret_cast<std::uintptr_t>(&UnloadThunk);
  const auto dockThunk = reinterpret_cast<std::uintptr_t>(&DockThunk);
  if (installed) {
    if (*scanSlot != scanThunk || *unloadSlot != unloadThunk || *dockSlot != dockThunk)
      return {false, "miner vtable hooks were replaced", 0};
    scanHandler = onScan;
    unloadHandler = onUnloaded;
    dockHandler = onDock;
    return {true, "already installed", 0};
  }
  // Do not overwrite another extension's vtable overrides or call an unknown
  // implementation with the assumed ABI. No .text bytes are patched here.
  if (*scanSlot != NativeScanAddress)
    return {false, "unexpected Unit ScanForTiberium vtable target", 0};
  if (*unloadSlot != NativeUnloadAddress)
    return {false, "unexpected Unit Mission_Unload vtable target", 0};
  if (*dockSlot != NativeDockAddress)
    return {false, "unexpected Unit refinery finder vtable target", 0};

  // The naturally aligned slots span two adjacent pages of the game's .rdata
  // section (same protection). Change protection once before modifying any
  // slot, so a failed VirtualProtect cannot leave only some hooks active.
  constexpr SIZE_T span = DockSlotAddress - UnloadSlotAddress + sizeof(void*);
  DWORD oldProtect = 0;
  if (!VirtualProtect(unloadSlot, span, PAGE_READWRITE, &oldProtect))
    return {false, "miner vtable VirtualProtect failed", GetLastError()};

  originalScan = reinterpret_cast<NativeScan>(*scanSlot);
  originalUnload = reinterpret_cast<NativeUnload>(*unloadSlot);
  originalDock = reinterpret_cast<NativeDock>(*dockSlot);
  scanHandler = onScan;
  unloadHandler = onUnloaded;
  dockHandler = onDock;
  *scanSlot = scanThunk;
  *unloadSlot = unloadThunk;
  *dockSlot = dockThunk;
  installed = true;

  DWORD ignored = 0;
  if (!VirtualProtect(unloadSlot, span, oldProtect, &ignored))
    return {true, "installed; restoring vtable protection failed", GetLastError()};
  return {true, "installed", 0};
}

} // namespace nxminerhooks
