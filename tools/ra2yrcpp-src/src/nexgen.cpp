// NexGen.dll v0.21 — External AI extension for Red Alert 2: Yuri's Revenge
//
// A standalone Syringe DLL (like Ares/Phobos). Provides:
//   1. AI disabling — intercepts AI update functions via ret-stub redirect
//   2. Command channel — shared memory IPC for house-targeted production,
//      building placement, and unit deployment
//
// This replaces ALL custom modifications previously made to libra2yrcpp.dll,
// allowing the bot to work with ANY mod's unmodified libra2yrcpp.
//
// Shared memory name: "NexGenCommands"
// Python client: bot/ai/nexgen_client.py

#include "hook.hpp"
#include "ra2/yrpp_export.hpp"

using hook::HookEntry;

#include <chrono>
#include <limits>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>
#include <mmsystem.h>
#include "ini_text.hpp"
#include "nexgen_profile.hpp"
#include "live_array_lookup.hpp"
#include <TerrainClass.h>
#include <TerrainTypeClass.h>
#include <FactoryClass.h>
#include <TeamClass.h>
#include <SessionClass.h>
#include <InfantryClass.h>
#include <InfantryTypeClass.h>
#include "player_tactical_lease.hpp"

// ═══════════════════════════════════════════════════════════════════════════
// Shared memory protocol
// ═══════════════════════════════════════════════════════════════════════════

#pragma pack(push, 1)

// Command types
enum NxCmd : uint8_t {
  NX_NOP     = 0,
  NX_CANCEL  = 8,   // Cancel the identified current product for recovery mode.
  NX_SPECIAL = 9,   // Iron-task readiness or a targeted recon/paradrop super.
  NX_PLAYER_TACTICAL = 10, // Explicit, expiring WATCH takeover of this local player.
  NX_PRODUCE = 1,   // start production
  NX_PLACE   = 2,   // place building
  NX_DEPLOY  = 3,   // deploy/unpack unit (e.g. MCV)
  NX_DELIVER = 4,   // roll a completed UNITTYPE factory unit onto the map (vehicles)
  NX_SELL    = 5,   // sell a building (ClickEvent + EventType::Sell 0x16) — bot 一.0 卖楼
  NX_REPAIR  = 6,   // 维修建筑: 直接 BuildingClass::SetRepairState(building, control); control 走 rtti_id (1=开/0=关/-1=切换)
  NX_MISSION = 7,   // 命令单位任务: object_ptr=单位, rtti_id=Mission(Move2/Enter7/Harvest10), type_ptr=目标对象, coord_x/y=目标格(leptons)
};

// Status codes written by NexGen after processing
enum NxStatus : uint8_t {
  NX_PENDING = 0,
  NX_OK      = 1,
  NX_ERROR   = 2,
};

// Single command slot (64 bytes)
struct NxCmdSlot {
  uint8_t  cmd;          // NxCmd
  uint8_t  status;       // NxStatus (written by NexGen)
  uint16_t _pad0;
  int32_t  house_index;  // target house array_index (0 = current_player)
  int32_t  rtti_id;      // AbstractType for PRODUCE/PLACE
  int32_t  heap_id;      // type array index for PRODUCE/PLACE
  int32_t  is_naval;     // for PRODUCE/PLACE
  int32_t  coord_x;      // leptons for PLACE
  int32_t  coord_y;
  int32_t  coord_z;
  uint32_t object_ptr;   // pointer_self for DEPLOY
  int32_t  result;       // 0=ok, <0 = error code
  uint32_t type_ptr;     // TechnoTypeClass*/BuildingTypeClass* (bot 传 tc.pointer_self): 喂给 CanBuild/CanPlaceHere
  uint8_t  _reserved[20];
};

static_assert(sizeof(NxCmdSlot) == 64, "NxCmdSlot must be 64 bytes");

// Shared memory header (64 bytes) + 62 command slots = 4032 bytes
static constexpr uint32_t NX_PROTOCOL_VERSION = 1;
static constexpr int NX_MAX_SLOTS = 62;

struct NxSharedMem {
  char     magic[4];       // "NX01"
  uint32_t version;        // NX_PROTOCOL_VERSION
  uint32_t nexgen_ready;   // 1 when game is running and NexGen is active
  uint32_t target_house;   // default target house index (set by Python)
  uint32_t write_pos;      // Python increments after writing a command
  uint32_t read_pos;       // NexGen increments after processing
  uint32_t capabilities;    // offset 24: bit 0 miners, bit 1 repairs; bit 2 retired
  uint32_t recognize_spies;   // offset 28: enabled AI house bitmask
  uint32_t recognize_mirages; // offset 32
  uint32_t recognize_cloaks;  // offset 36; capability bit 3 validates all masks
  uint32_t all_tech;          // offset 40, bit per registered AI house
  uint8_t  _reserved[20];
  NxCmdSlot slots[NX_MAX_SLOTS];
};

static_assert(sizeof(NxSharedMem) == 64 + 62 * 64, "NxSharedMem layout");

// Read-only telemetry follows the unchanged v1 command area. Never put
// local ammunition observations or pointers into synchronized game events.
struct NxFlightTable {
  volatile LONG sequence;
  uint32_t frame, count;
  struct Row { uint32_t ptr, uid, owner; int32_t ammo; } rows[256];
};
static_assert(sizeof(NxFlightTable)==12+256*16, "fighter telemetry layout");
struct NxCoordRow {
  int32_t house;
  uint32_t id;
  int32_t x,y;
  uint32_t uid;
};
struct NxCoordTable {
  volatile LONG sequence;
  uint32_t frame,count;
  NxCoordRow rows[16];
};
static_assert(sizeof(NxCoordTable)==12+16*20, "coordination telemetry layout");
// Sparse list of non-empty native overlays, written by the existing
// 30-frame miner scan. One word per resource, never one query per AI.
// Layout after the previous tables leaves all protocol-v1 offsets unchanged.
struct NxOreTable {
  volatile LONG sequence;
  uint32_t frame, count, minimum;
  uint32_t cells[512*512];  // y*512+x; bit 18 = gem
};
static_assert(sizeof(NxOreTable)==16+512*512*4, "ore telemetry layout");
constexpr size_t NX_MAPPED_BYTES=sizeof(NxSharedMem)+sizeof(NxFlightTable)+sizeof(NxCoordTable)+sizeof(NxOreTable);

#pragma pack(pop)

// ═══════════════════════════════════════════════════════════════════════════
// Globals
// ═══════════════════════════════════════════════════════════════════════════

static FILE*        g_logfile     = nullptr;
static bool         g_init_done   = false;
static bool         g_ai_disabled = false;
static unsigned     g_initial_miner_blocks = 0;
// Only an explicit command for this actor can opt into roaming Hunt.
static uintptr_t nx_requested_hunt=0;
static nxplayer::Lease g_player_tactical;
static bool nx_tactical_managed(HouseClass* house);
static uint8_t*     g_ret_stub    = nullptr;
// [diag] no-surrender 跳板命中诊断: 命中那刻把 [esi+0x2F0](建筑数)写 g_ares_bc + 命中计数 g_ares_hit++。
static volatile long g_ares_bc  = -999;   // 最近一次投降判定时该家建筑数 [esi+0x2F0]
static volatile long g_ares_hit = 0;      // 0x255E7 闸被命中次数
static long          g_ares_hit_logged = 0;
static HANDLE       g_hMap        = nullptr;
static NxSharedMem* g_shm         = nullptr;
namespace nxnet { static bool multiplayer=false; }
static void handle_special(NxCmdSlot* slot);

// InitialSettlement owns the starting MCV from the first AI update. Letting
// native base AI run even briefly can deploy it before the ore/site decision.
static constexpr int AI_GRACE_FRAMES = 0;

// BuildingClass::SetRepairState(int control) @0x446FF0 (BuildingClass vtable slot +0x19C, __thiscall)。
// control: 1=开维修(幂等, 已开则空操作) / 0=关 / -1=切换。只置 [building+0x6E8]=IsBeingRepaired 标志;
// 实际回血+扣钱在 BuildingClass::Update 维修tick里(用建筑【自己 house】的钱), 满血时引擎自动清标志。
// ★为什么直接调它而不发 ClickEvent: SELL 的 ClickEvent(0x16) 事件队列路径在 AI 位上实测崩游戏
//   (见 rules_config SELL_ENABLE 注释); SetRepairState 是引擎自己也对 AI house 建筑调用的函数
//   (反汇编实测: 玩家相关音效/EVA 被 owner 校验 gate 掉, 对 AI house 安全), 且 control=1 幂等 =>
//   Python 侧无需"开关去重", 比 toggle(ClickEvent 0x15)干净。MinGW: 显式 __thiscall fn-ptr, 不用 JMP_THIS。
typedef void (__thiscall *SetRepairStateFn)(void* building, int control);
static const SetRepairStateFn game_SetRepairState =
    reinterpret_cast<SetRepairStateFn>(0x446FF0);

// Game functions the PRODUCE/PLACE event handlers ultimately call, with this=the house
// (disasm: EventClass::Execute 0x4C6CB0 -> PRODUCE branch `mov ecx,edi; call 0x4FA350`,
//  PLACE branch `call 0x4FB0E0`; edi = HouseClass::Array.Items[event.HouseIndex]).
// We call them DIRECTLY (synchronously) on the target house instead of queuing an event,
// because the standard spawner re-stamps queued events' HouseIndex to current_player
// (libra2yrcpp's negative-frame "spoof" needs a patched spawner we don't run). Thiscall.
// 0x4C711B (normal Produce) pushes a zero fourth stack argument. Only the
// factory's StartProduction path passes one when consuming a queued type.
// 0x4FA350 returns with ret 0x10. An omitted argument also makes a busy
// factory branch on a peer-local byte instead of the synchronized order.
typedef void (__thiscall *HouseProduceFn)(void* house, int rtti, int heap, int is_naval, int from_queue);
typedef void (__thiscall *HousePlaceFn)(void* house, int rtti, int heap, int is_naval,
                                        CellStruct* cell);
static const HouseProduceFn game_HouseProduce = reinterpret_cast<HouseProduceFn>(0x4FA350);
static const HousePlaceFn   game_HousePlace   = reinterpret_cast<HousePlaceFn>(0x4FB0E0);

// ── 让 bot 像真人一样守规则: 在 produce/place 前用引擎自己的校验函数卡一道, 非法就拒绝 ──
// CanBuild(0x4F7870): HouseClass 方法, 查科技树/前置 (返回 CanBuildResult:
//   -1=TemporarilyUnbuildable, 0=Unbuildable, 1=Buildable)。CanPlaceHere(0x464AC0): BuildingTypeClass 方法, 查 Adjacent+地形+占用
//   (= 真人放置那一刻的合法性, 与引擎完全一致)。
// 都是 __thiscall fn-ptr (不是 YRpp 的 JMP_THIS, 那个在 MinGW 会崩)。
// CanBuild/CanPlaceHere 只读不改状态, 不会 OOS。
typedef int  (__thiscall *CanBuildFn)(void* house, void* techno_type, bool build_limit_only, bool allow_if_in_production);
typedef bool (__thiscall *CanPlaceHereFn)(void* building_type, CellStruct* cell, void* owner_house);
static const CanBuildFn     game_CanBuild     = reinterpret_cast<CanBuildFn>(0x4F7870);
static const CanPlaceHereFn game_CanPlaceHere = reinterpret_cast<CanPlaceHereFn>(0x464AC0);

// 第0原则用: 建筑脚印宽/高 (BuildingTypeClass 方法, __thiscall fn-ptr, 不用 JMP_THIS)。
typedef short (__thiscall *GetFWFn)(void* btype);
typedef short (__thiscall *GetFHFn)(void* btype, bool include_bib);
static const GetFWFn game_GetFW = reinterpret_cast<GetFWFn>(0x45EC90);  // GetFoundationWidth()
static const GetFHFn game_GetFH = reinterpret_cast<GetFHFn>(0x45ECA0);  // GetFoundationHeight(bIncludeBib)
typedef CellStruct* (__thiscall *GetFoundationFn)(void* btype, bool include_bib);
static const GetFoundationFn game_GetFoundation = reinterpret_cast<GetFoundationFn>(0x45EC20);

// ── NX_MISSION: 命令 AI 家单位移动/采矿/进厂 (whom=单位, mission, target=对象, dest=格) ──
// 为什么不用 ra2yrcpp 的命令 / ClickMission / ClickEvent: 它们要么排队 OutList 事件(被 CnCNet
// spawner 把 HouseIndex 盖回 current_player -> 命令不动别家单位), 要么走 current_player 上下文。
// ★正解: 手工造一个 MegaMission EventClass(HouseIndex=AI家) 然后【直接调 EventClass::Execute】——
// Execute 是事件【执行端】(引擎处理已联网事件处), 内部直接 SetTarget/SetDestination/ForceMission,
// 不再排队、不经 spawner。与 handle_produce 直接调 HouseProduce 同思路。同步执行=单机对/真MP需再对称化。
// EventClass 布局: YRpp EventClass.h 实测 sizeof==111, #pragma pack(1)。手工镜像让编译器算偏移(最稳)。
#pragma pack(push, 1)
struct NxTargetClass { int32_t m_ID; uint8_t m_RTTI; };   // Cell: m_ID=X+1000*Y, m_RTTI=11(AbstractType::Cell)
struct NxMegaMission {
  NxTargetClass Whom;
  uint8_t       Mission;      // Move=2 / Enter=7 / Harvest=10
  char          gap_;
  NxTargetClass Target;       // ENTER 时=矿厂对象
  NxTargetClass Destination;  // MOVE/HARVEST 时=目标格
  NxTargetClass Follow;
  bool          IsPlanningEvent;
};
struct NxArchive { NxTargetClass Whom; NxTargetClass Target; };
struct NxProduction { int32_t RTTI_ID, Heap_ID, IsNaval; };
struct NxEventClass {
  uint8_t  Type;              // EventType (1 byte); MegaMission = 4
  uint8_t  IsExecuted;
  int8_t   HouseIndex;        // -1 = 无效
  uint32_t Frame;
  union { char SpaceGap[104]; NxMegaMission Mega; NxArchive Archive; NxProduction Production; } Data;
};
#pragma pack(pop)
static_assert(sizeof(NxEventClass) == 111, "EventClass layout mismatch");

// TargetClass::TargetClass(AbstractClass*) @0x6E6AB0: 把对象指针编码成 TargetClass (对象=Fetch_ID; 格=cell编码)。
typedef void (__thiscall *TargetCtorFn)(void* self, void* item);
static const TargetCtorFn game_TargetCtor = reinterpret_cast<TargetCtorFn>(0x6E6AB0);
// EventClass::Execute() @0x4C6CB0: 直接应用一个事件 (this=EventClass*)。
typedef void (__thiscall *EventExecFn)(void* event);
static const EventExecFn game_EventExecute = reinterpret_cast<EventExecFn>(0x4C6CB0);
// Native vtable +0x314. This vendored YRpp declares this member at +0x32C,
// so a C++ virtual call would invoke a different function; use verified ABI.
typedef bool (__thiscall *CanDeployUnitFn)(TechnoClass* unit);
static const CanDeployUnitFn game_CanDeployUnit =
    reinterpret_cast<CanDeployUnitFn>(0x700D50);

// Automatic selection and AI reactivation are handled separately. Never
// cancel a factory to suppress an AI choice: it may hold a paid NexGen job.

// Resolve a house ArrayIndex to its HouseClass* (same loop as handle_deploy).
static HouseClass* nx_resolve_house(int hi) {
  auto* arr = HouseClass::Array.get();
  if (!arr) return nullptr;
  for (int i = 0; i < arr->Count; i++) {
    if (arr->Items[i] && arr->Items[i]->ArrayIndex == hi) return arr->Items[i];
  }
  return nullptr;
}

// Python 的状态快照比游戏当前帧旧；任何跨 IPC 传入的对象地址都必须重新在引擎活体表中解析，
// 不能直接解引用。对象析构时会从对应 Array 摘除，因此“仍在表中”是调用虚函数前的安全门。
static void nxlog(const char* fmt, ...);
template<class T> static T* nx_lookup_live(T* const* items,int count,uint32_t ptr,const char* kind) {
  static nxlive::ArrayLookup<T> lookup;
  auto* result=lookup.find(items,count,ptr);
  static const bool verify=[] {
    const char* flag=std::getenv("RA2AI_VERIFY_LIVE_LOOKUP");
    return flag && flag[0]=='1';
  }();
  if(verify) {
    auto* expected=nxlive::ArrayLookup<T>::linear(items,count,ptr);
    static unsigned long long decisions=0,mismatches=0;
    static int nextLog=0;
    ++decisions;
    if(result!=expected) {
      ++mismatches;
      nxlog("NLIVE mismatch kind=%s frame=%d pointer=%u result=%p expected=%p",
            kind,int(Unsorted::CurrentFrame),ptr,static_cast<void*>(result),static_cast<void*>(expected));
    }
    if(int(Unsorted::CurrentFrame)>=nextLog) {
      nxlog("NLIVE parity kind=%s decisions=%llu mismatches=%llu",kind,decisions,mismatches);
      decisions=mismatches=0;nextLog=int(Unsorted::CurrentFrame)+300;
    }
    return expected;
  }
  return result;
}
static TechnoClass* nx_live_techno(uint32_t ptr) {
  if (!ptr) return nullptr;
  auto* arr = TechnoClass::Array.get();
  if (!arr) return nullptr;
  return nx_lookup_live(arr->Items,arr->Count,ptr,"techno");
}

static BuildingClass* nx_live_building(uint32_t ptr) {
  if (!ptr) return nullptr;
  auto* arr = BuildingClass::Array.get();
  if (!arr) return nullptr;
  return nx_lookup_live(arr->Items,arr->Count,ptr,"building");
}

// Only an explicitly requested live construction yard may take the human-only
// undeploy branch of Mission_Selling. Pointer + instance ID + owner + type stop
// stale IPC pointers or allocator reuse from turning an unrelated sale into MCV.
struct NxConyardPack {
  uint32_t ptr;
  DWORD unique_id;
  HouseClass* owner;
  BuildingTypeClass* type;
  AbstractClass* focus;
  int requested_frame;
};
static void nxlog(const char* fmt, ...);
static std::vector<NxConyardPack> g_conyard_packs;
static int g_conyard_pack_frame = -1;
static int g_conyard_pack_diag_until = -1;
static int g_conyard_pack_gate_logs = 0;
static bool nx_conyard_pack_hooks_ready();

static void nx_prune_conyard_packs() {
  const int frame = static_cast<int>(Unsorted::CurrentFrame);
  if (frame < g_conyard_pack_frame) g_conyard_packs.clear();
  g_conyard_pack_frame = frame;
  for (auto it = g_conyard_packs.begin(); it != g_conyard_packs.end();) {
    auto* b = nx_live_building(it->ptr);
    const char* reason = !b ? "removed"
        : b->UniqueID != it->unique_id ? "instance-reused"
        : b->Owner != it->owner ? "owner-changed"
        : b->Type != it->type ? "type-changed"
        // Native Selling clears IsAlive before the final CY -> MCV step.
        // Array membership + instance identity + health distinguish death.
        : b->Health <= 0 ? "dead"
        : (frame > it->requested_frame
           && b->CurrentMission != Mission::Selling
           && b->QueuedMission != Mission::Selling) ? "selling-cancelled" : nullptr;
    if (reason) {
      nxlog("PACK tag clear f=%d ptr=%08X reason=%s uid=%lu/%lu focus=%p/%p mission=%d queued=%d alive=%d health=%d",
            frame, it->ptr, reason, b ? b->UniqueID : 0UL, it->unique_id,
            b ? b->Focus : nullptr, it->focus, b ? int(b->CurrentMission) : -99,
            b ? int(b->QueuedMission) : -99, b ? int(b->IsAlive) : 0, b ? b->Health : 0);
      it = g_conyard_packs.erase(it);
    } else {
      // Once accepted, clearing a rally/target must not turn relocation into
      // a cash sale. A cancelled Selling mission clears the tag above first.
      if (b->Focus != it->focus) {
        nxlog("PACK restore focus f=%d ptr=%08X focus=%p/%p", frame,
              it->ptr, b->Focus, it->focus);
        b->Focus = it->focus;
      }
      ++it;
    }
  }
}

static bool nx_is_packing_conyard(uint32_t ptr) {
  nx_prune_conyard_packs();
  for (const auto& pack : g_conyard_packs) {
    if (pack.ptr == ptr) {
      auto* b = nx_live_building(ptr);
      return b && b->Type->ConstructionYard && b->Type->UndeploysInto
          && b->Focus == pack.focus && pack.focus;
    }
  }
  return false;
}

// ★第0原则核心: NexGen 自带的 Adjacent 硬扫描 (不依赖引擎)。
// 为什么不用引擎: BuildingTypeClass::CanPlaceHere 只查地形/占用; 贴近度是 DisplayClass::PassesProximityCheck,
// 而它对【AI house】不生效 —— place_query 实测会把离基地 10 格的格也判合法(真人绝不会), 于是 bot 会把楼放飞。
// 这里直接用本 house 的建筑算引擎那条规则。坐标【实测标定】: ObjectClass::Location/256 = 该楼【左上格】中心
// (探针: 放在 cell(48,100) 的电厂 Location=(12416,25728)=(48.5,100.5)), 故整数除 256 = 左上格。NexGen 收到的
// coord_x/256 也是左上格。于是直接用两个【左上格脚印矩形】做精确整数判定: 边缘切比雪夫间隙 <= Adjacent+1
// (默认 Adjacent=1 => <= 2 格; 引擎规则 box=脚印外扩 Adjacent+1)。返回 true=可放; 本 house 无 BaseNormal 楼 -> 放行。
static bool nx_adjacency_ok(HouseClass* target, void* btc_v, CellStruct cell) {
  auto* btc = reinterpret_cast<BuildingTypeClass*>(btc_v);
  int adj = btc->Adjacent;
  if (adj < 0) adj = 1;
  int cW = game_GetFW(btc);        if (cW <= 0) cW = 1;
  int cH = game_GetFH(btc, false); if (cH <= 0) cH = 1;
  int cx0 = cell.X,         cy0 = cell.Y;            // 候选脚印 左上
  int cx1 = cx0 + cW - 1,   cy1 = cy0 + cH - 1;      // 候选脚印 右下
  int reach = adj + 1;                               // 引擎: 边缘切比雪夫间隙 <= Adjacent+1
  bool any_base = false;
  for (int i = 0; i < target->Buildings.Count; i++) {
    BuildingClass* b = target->Buildings.Items[i];
    if (!b || !b->Type) continue;
    BuildingTypeClass* bt = b->Type;
    if (!bt->BaseNormal) continue;      // 墙/防御/附属(BaseNormal=no)不作锚点
    any_base = true;
    int bW = game_GetFW(bt);        if (bW <= 0) bW = 1;
    int bH = game_GetFH(bt, false); if (bH <= 0) bH = 1;
    int bx0 = b->Location.X / 256, by0 = b->Location.Y / 256;   // 该楼脚印 左上格
    int bx1 = bx0 + bW - 1,        by1 = by0 + bH - 1;
    int gx = 0;                                       // 两矩形 x 边缘间隙(>0 才有缝)
    if (bx0 > cx1)      gx = bx0 - cx1;
    else if (cx0 > bx1) gx = cx0 - bx1;
    int gy = 0;
    if (by0 > cy1)      gy = by0 - cy1;
    else if (cy0 > by1) gy = cy0 - by1;
    int gap = (gx > gy) ? gx : gy;                    // 切比雪夫间隙
    if (gap <= reach) return true;
  }
  return !any_base;   // 有楼但都贴不上 -> 拦(false); 一栋 BaseNormal 楼都没有 -> 放行
}

// ═══════════════════════════════════════════════════════════════════════════
// Logging
// ═══════════════════════════════════════════════════════════════════════════

static void nxlog(const char* fmt, ...) {
  if (!g_logfile) return;
  fprintf(g_logfile, "[NexGen] ");
  va_list args;
  va_start(args, fmt);
  vfprintf(g_logfile, fmt, args);
  va_end(args);
  fprintf(g_logfile, "\n");
  fflush(g_logfile);
}

// ═══════════════════════════════════════════════════════════════════════════
// Frame calculation for network events
// ═══════════════════════════════════════════════════════════════════════════

static uint32_t calc_event_frame() {
  int fsr = Game::Network::FrameSendRate;
  int cf  = static_cast<int>(Unsorted::CurrentFrame);
  int ma  = Game::Network::MaxAhead;
  if (fsr <= 0) fsr = 1;
  return static_cast<uint32_t>(((fsr + cf - 1 + ma) / fsr) * fsr);
}

// ═══════════════════════════════════════════════════════════════════════════
// Command handlers
// ═══════════════════════════════════════════════════════════════════════════

namespace nxprimary { void productionBoundary(HouseClass*, int, bool); }
namespace nxdisguise { void registerHouse(HouseClass*, int); }
namespace nxtoy {
  const char* maneuverFile(HouseClass*);
  void registerHouse(HouseClass*, int);
  bool deliver(HouseClass*, int, int, bool, CellStruct*);
}

static TechnoTypeClass* nx_production_type(const NxCmdSlot* slot) {
  const int index = slot->heap_id;
  if (index < 0) return nullptr;
  TechnoTypeClass* type = nullptr;
  switch (static_cast<AbstractType>(slot->rtti_id)) {
    case AbstractType::BuildingType:
      if (index < BuildingTypeClass::Array->Count) type = BuildingTypeClass::Array->Items[index];
      break;
    case AbstractType::UnitType:
      if (index < UnitTypeClass::Array->Count) type = UnitTypeClass::Array->Items[index];
      break;
    case AbstractType::InfantryType:
      if (index < InfantryTypeClass::Array->Count) type = InfantryTypeClass::Array->Items[index];
      break;
    case AbstractType::AircraftType:
      if (index < AircraftTypeClass::Array->Count) type = AircraftTypeClass::Array->Items[index];
      break;
    default: break;
  }
  // Validate the exact type that HouseProduce will resolve. Missing legacy
  // pointers use the same registry lookup; they never skip the tech gate.
  if (!type || (slot->type_ptr && slot->type_ptr != reinterpret_cast<uint32_t>(type))) return nullptr;
  if (slot->rtti_id == static_cast<int>(AbstractType::UnitType) && bool(slot->is_naval) != type->Naval) return nullptr;
  return type;
}


// Only the house registered from the original lobby tier can use this.
// No global rules edits. The native cost, power, placement and limit checks stay.
static uint32_t nx_all_tech=0;
static uint32_t nx_free_orders=0;
// An AI order can still receive a nonzero price from DemandProduction
// when CostMultiplier is zero. Fix the new invoice before the first debit.
// Duration, placement, delivery and the shared type's base price are untouched.
static void nx_zero_order_price(HouseClass* h, TechnoTypeClass* type) {
  if(!h || !type || h->IsHumanPlayer || h->IsInPlayerControl || h->Defeated ||
     h->IsGameOver || h->ArrayIndex<0 || h->ArrayIndex>=24 ||
     !(nx_free_orders & (1u << h->ArrayIndex))) return;
  auto* factories=FactoryClass::Array.get();
  for(int i=0;factories && i<factories->Count;++i) {
    auto* f=factories->Items[i];
    if(!f || f->Owner!=h || !f->Object || f->Production.Value!=0)continue;
    auto* product=f->Object;
    using TypeFn=TechnoTypeClass* (__thiscall*)(TechnoClass*);
    if(reinterpret_cast<TypeFn>((*reinterpret_cast<void***>(product))[0x84/4])(product)!=type)continue;
    const int due=f->Balance;
    const int total=product->Value;
    if(due<0 || total<0 || (total>0 && due!=total))continue;
    f->Balance=0;
    f->OriginalBalance=0;
    product->Value=0;
    nxlog("NPRICE f=%d h=%d type=%s uid=%u multiplier=%.3f due=%d total=%d price=0",
          int(Unsorted::CurrentFrame),h->ArrayIndex,type->ID,unsigned(product->UniqueID),
          h->CostMultiplier,due,total);
  }
}
static bool nx_allows_tech(HouseClass* h) {
  return h && !h->IsHumanPlayer && !h->IsInPlayerControl && !h->Defeated &&
      !h->IsGameOver && h->ArrayIndex>=0 && h->ArrayIndex<24 &&
      (nx_all_tech & (1u<<h->ArrayIndex));
}
static bool nx_has_factory(HouseClass* h, TechnoTypeClass* t, int kind) {
  if(!t || t->TechLevel<0 || t->TechLevel>int(Game::TechLevel) || t->BuildLimit==0) return false;
  auto* a=BuildingClass::Array.get();
  for(int i=0;a && i<a->Count;++i) {
    auto* b=a->Items[i];
    if(!b || b->Owner!=h || !b->Type || !b->IsAlive || !b->IsOnMap || b->InLimbo ||
       b->Health<=0 || b->Type->Cloning || int(b->Type->Factory)!=kind ||
       b->CurrentMission==Mission::Selling || b->QueuedMission==Mission::Selling ||
       b->CurrentMission==Mission::Construction || b->QueuedMission==Mission::Construction ||
       b->BState==int(BStateType::Construction))continue;
    if(kind==int(AbstractType::UnitType) && b->Type->Naval!=t->Naval)continue;
    return true;
  }
  return false;
}
// The producer and the exit code also compare the product's country masks.
// Broaden them for this single synchronous AI order and restore on every exit.
struct NxFactoryAccess {
  TechnoTypeClass* p;
  DWORD owners=0,required=0,forbidden=0;
  NxFactoryAccess(HouseClass* h,TechnoTypeClass* t):p(nx_allows_tech(h)?t:nullptr) {
    if(!p)return;
    owners=p->OwnerFlags;required=p->RequiredHouses;forbidden=p->ForbiddenHouses;
    p->OwnerFlags=~DWORD(0);p->RequiredHouses=~DWORD(0);p->ForbiddenHouses=0;
  }
  ~NxFactoryAccess() {
    if(p){p->OwnerFlags=owners;p->RequiredHouses=required;p->ForbiddenHouses=forbidden;}
  }
};

static int nx_human_can_build(HouseClass* house, TechnoTypeClass* type, bool limitsOnly=false) {
  // Ares skips prerequisites/build limits and permits TechLevel=-1 for AI.
  // Run only this synchronous, read-only availability query through its human
  // branch, against this house's own tech/factories. Restore before any order.
  // Never swap CurrentPlayer or change ownership/sidebar/normal AI control.
  struct HumanQuery {
    HouseClass* house;
    bool original;
    explicit HumanQuery(HouseClass* h) : house(h), original(h->IsHumanPlayer) { house->IsHumanPlayer = true; }
    ~HumanQuery() { house->IsHumanPlayer = original; }
  } scope(house);
  return game_CanBuild(house, type, limitsOnly, !limitsOnly);
}

static void handle_cancel(NxCmdSlot* slot) {
  auto* house = nx_resolve_house(slot->house_index);
  auto* type = nx_production_type(slot);
  slot->result = -2;
  if (!house || house->IsHumanPlayer || house->Defeated || !type) {
    nxlog("CANCEL invalid house=%p human=%d defeated=%d type=%p",house,house ? int(house->IsHumanPlayer) : -1,house ? int(house->Defeated) : -1,type);
    slot->status=NX_ERROR;
    return;
  }
  // Validate the exact in-production instance, including allocator reuse.
  bool found = false;
  for (int i=0; i<FactoryClass::Array->Count; ++i) {
    auto* f=FactoryClass::Array->Items[i];
    auto* obj=f ? f->Object : nullptr;
    // Native GetTechnoType is +0x84; the vendored virtual declaration differs.
    using TypeFn=TechnoTypeClass* (__thiscall*)(TechnoClass*);
    if (f && f->Owner==house && obj && unsigned(obj)==slot->object_ptr &&
        obj->UniqueID==unsigned(slot->coord_x) &&
        reinterpret_cast<TypeFn>((*reinterpret_cast<void***>(obj))[0x84/4])(obj)==type) { found=true; break; }
  }
  if (!found) {
    slot->result=-3;slot->status=NX_ERROR;
    nxlog("CANCEL stale product ptr=%08X uid=%u type=%p factories=%d",slot->object_ptr,unsigned(slot->coord_x),type,FactoryClass::Array->Count);
    return;
  }
  NxEventClass e{};
  e.Type=0x10; // EventType::Abandon, normal queue cancellation and refund.
  e.HouseIndex=static_cast<int8_t>(slot->house_index);
  e.Data.Production={slot->rtti_id,slot->heap_id,slot->is_naval};
  game_EventExecute(&e);
  slot->result=0; slot->status=NX_OK;
  nxlog("CANCEL accepted house=%d heap=%d object=%08X",slot->house_index,slot->heap_id,slot->object_ptr);
}

static void handle_produce(NxCmdSlot* slot) {
  int hi = slot->house_index;
  if (hi <= 0) hi = HouseClass::CurrentPlayer->ArrayIndex;

  HouseClass* target = nx_resolve_house(hi);
  if (!target) {
    slot->result = -2;
    slot->status = NX_ERROR;
    nxlog("PRODUCE failed: house %d not found", hi);
    return;
  }

  // SYNCHRONOUS produce for the target house: call the game's own PRODUCE-execute routine
  // (0x4FA350) directly with this=target, instead of queuing an EventClass on OutList (the
  // standard CnCNet spawner re-stamps queued events' HouseIndex to current_player, mis-routing
  // them to the human). *** NO CurrentPlayer swap *** — now consistent with PLACE/DEPLOY.
  // KEEPING the swap here was the bug behind "AI uses the player's build queue, player can't
  // build": the bot produces for each AI house ~every 30 frames, and every swap momentarily
  // flips the GLOBAL CurrentPlayer off the human and back. While a HUMAN is actively playing
  // their own slot, those rapid flips corrupt the human's sidebar / build queue. Ownership and
  // the factory come from this=target (verified: PLACE already runs with no swap and each AI
  // builds its OWN base correctly), so the swap is unnecessary. With no swap anywhere,
  // CurrentPlayer stays the human the whole match; each AI produces through its own house without
  // ever touching the human's sidebar. In multiplayer nxnet delivers the
  // synchronized order first and each peer calls this routine locally.

  auto* type = nx_production_type(slot);
  const bool open=nx_allows_tech(target);
  NxFactoryAccess access(target,type);
  const int cb = type && (!open || nx_has_factory(target,type,slot->rtti_id))
      ? nx_human_can_build(target, type, open) : 0;
  if(open)nxlog("NTECH produce h=%d type=%s result=%d",hi,type?type->ID:"?",cb);
  if (cb != static_cast<int>(CanBuildResult::Buildable)) {
    slot->result = -5;
    slot->status = NX_ERROR;
    nxlog("PRODUCE rejected by human tech gate: house=%d rtti=%d heap=%d type=%s result=%d",
          hi, slot->rtti_id, slot->heap_id, type ? type->ID : "invalid", cb);
    return;
  }

  nxprimary::productionBoundary(target, slot->rtti_id, slot->is_naval != 0);
  game_HouseProduce(target, slot->rtti_id, slot->heap_id, slot->is_naval, 0);
  nx_zero_order_price(target,type);

  slot->result = 0;
  slot->status = NX_OK;
  nxlog("PRODUCE ok (sync): house=%d rtti=%d heap=%d", hi, slot->rtti_id, slot->heap_id);
}

static void handle_place(NxCmdSlot* slot) {
  int hi = slot->house_index;
  if (hi <= 0) hi = HouseClass::CurrentPlayer->ArrayIndex;

  HouseClass* target = nx_resolve_house(hi);
  if (!target) {
    slot->result = -2;
    slot->status = NX_ERROR;
    nxlog("PLACE failed: house %d not found", hi);
    return;
  }

  CellStruct cell;
  cell.X = static_cast<short>(slot->coord_x / 256);
  cell.Y = static_cast<short>(slot->coord_y / 256);

  // SYNCHRONOUS place for the target house: call the game's PLACE-execute routine (0x4FB0E0)
  // directly with this=target. *** NO CurrentPlayer swap *** — the swap was the VISION LEAK:
  // BuildingClass::Place/Unlimbo calls MapClass::RevealArea keyed on HouseClass::CurrentPlayer,
  // and RA2/YR keeps a SINGLE per-PC displayed shroud (= CurrentPlayer's = the human's). Swapping
  // to the AI during place cleared the HUMAN's shroud at the AI base — and with FogOfWar=No it
  // never re-fogs, so the human permanently saw the AI base. Ownership flows from this=target
  // (the building's owner is set from the `this` house, NOT from CurrentPlayer), so dropping the
  // swap keeps correct AI ownership while the reveal now keys off the real human and leaves the
  // AI base shrouded. (Synchronous = no network event = OOS in true MP; correct single-machine.)

  // ★★ 第0原则 (用户规范, 硬写死、无条件、优先级高于一切): 任何摆放都必须服从 Adjacent, 绝不越界。
  // 关键教训: 引擎 CanPlaceHere(0x464AC0) 只查【地形/占用/出口】, 不查 Adjacent(贴近度); 真正的 Adjacent 是
  // DisplayClass::PassesProximityCheck —— 但它对【AI house】不生效(place_query 实测会把离基地 10 格的格也判合法,
  // 真人绝不会)。所以 Adjacent 不能靠引擎函数, 必须 NexGen 自己拿本 house 的建筑硬算 -> nx_adjacency_ok。
  // 先解析 BuildingTypeClass*: 优先 Python 传的 type_ptr; 没传则从 heap_id 查 Array 兜底; 都拿不到 -> 拒(fail-closed)。
  void* btc = reinterpret_cast<void*>(slot->type_ptr);
  if (!btc) {
    auto* btarr = BuildingTypeClass::Array.get();
    if (btarr && slot->heap_id >= 0 && slot->heap_id < btarr->Count
        && btarr->Items[slot->heap_id]) {
      btc = btarr->Items[slot->heap_id];
    }
  }
  if (!btc) {
    slot->result = -6;
    slot->status = NX_ERROR;
    nxlog("PLACE rejected: 无法解析 BuildingTypeClass (heap=%d, type_ptr=0) -> fail-closed", slot->heap_id);
    return;
  }
  // (1) Adjacent 硬扫描 (第0原则, NexGen 自带, 不依赖引擎): 离任何己方 BaseNormal 楼都超范围 -> 拒。
  if (!nx_adjacency_ok(target, btc, cell)) {
    slot->result = -8;
    slot->status = NX_ERROR;
    nxlog("PLACE rejected: 违反 Adjacent(离任何己方 BaseNormal 楼都超出范围) house=%d heap=%d cell=(%d,%d)",
          hi, slot->heap_id, cell.X, cell.Y);
    return;
  }
  // (2) 地形/占用/出口 (引擎 CanPlaceHere): 这块 CanPlaceHere 是对的, 保留。
  if (!game_CanPlaceHere(btc, &cell, target)) {
    slot->result = -4;
    slot->status = NX_ERROR;
    nxlog("PLACE rejected by CanPlaceHere (地形/占用/出口): house=%d heap=%d cell=(%d,%d)",
          hi, slot->heap_id, cell.X, cell.Y);
    return;
  }

  NxFactoryAccess access(target,nx_production_type(slot));
  game_HousePlace(target, slot->rtti_id, slot->heap_id, slot->is_naval, &cell);

  slot->result = 0;
  slot->status = NX_OK;
  nxlog("PLACE ok (sync): house=%d heap=%d cell=(%d,%d)", hi, slot->heap_id, cell.X, cell.Y);
}

// 车辆交付: AI house 的 bot 排产车辆完工后卡在 FactoryClass->Object/IsSuspended, 永不出场, 重工永远 busy ->
// 再也下不了单 (日志: 全场就 1 次 "造兵决策: rhino" 然后 坦克=0)。修法 = 调用【玩家自己也用的同一条路径】:
// game_HousePlace(0x4FB0E0) 接 PLACE 事件: RTTIType=UnitType(40), Location={-1,-1}(0xFFFF=自然推出格),
// 它会找到 house 的主车辆工厂, 取 Factory->Object, unlimbo 到地图上。不依赖被压成 0 的 AI 标志。
static void handle_deliver(NxCmdSlot* slot) {
  int hi = slot->house_index;
  if (hi <= 0) hi = HouseClass::CurrentPlayer->ArrayIndex;
  HouseClass* target = nx_resolve_house(hi);
  if (!target) {
    slot->result = -2;
    slot->status = NX_ERROR;
    nxlog("DELIVER failed: house %d not found", hi);
    return;
  }
  // {-1,-1} = 自然推出: 让游戏自己找工厂边上的合法格 (与玩家右键交车同路径)。
  CellStruct cell;
  cell.X = -1;
  cell.Y = -1;
  NxFactoryAccess access(target,nx_production_type(slot));
  const bool accepted = nxtoy::deliver(target, slot->rtti_id, slot->heap_id, slot->is_naval != 0, &cell);
  nxprimary::productionBoundary(target, slot->rtti_id, slot->is_naval != 0);
  // HousePlace acceptance is not proof of a completed exit. Report its real
  // return value; NDELIVER records the paid object's identity and live state.
  slot->result = accepted ? 0 : -5;
  slot->status = accepted ? NX_OK : NX_ERROR;
}

// Request the ordinary per-building sell mission, including the original buildup
// animation, damage processing, crew and refund. This does not invoke a house's
// FireSale/surrender logic, grant money, or remove the building directly.
// Verified against gamemd-spawn.exe: vtable +0x1A0 -> 0x447110, ECX=this,
// one control argument, RET 4; control=1 requests Selling without toggling it.
// 0x4494C0 is the native sellability check (also retains Ares' raid hook).
// Call explicit thiscall pointers: the YRpp JMP_THIS thunks are not MinGW-safe.
typedef bool (__thiscall *CanSellBuildingFn)(BuildingClass* building);
typedef void (__thiscall *RequestSellBuildingFn)(BuildingClass* building, int control);
static const CanSellBuildingFn game_CanSellBuilding =
    reinterpret_cast<CanSellBuildingFn>(0x4494C0);
static const RequestSellBuildingFn game_RequestSellBuilding =
    reinterpret_cast<RequestSellBuildingFn>(0x447110);

// Count the owner's other completed land factories at the point of sale.
// A job queued earlier may have lost its keeper, including to another sale
// in this same tick. This gate belongs only to NexGen's own sell requests.
static bool nx_land_vehicle_factory(const BuildingClass* b) {
  return b && b->Type && b->Type->Factory == AbstractType::UnitType
      && !b->Type->Naval && !b->Type->Cloning;
}
static bool nx_last_vehicle_factory(const BuildingClass* sale) {
  if (!nx_land_vehicle_factory(sale)) return false;
  auto* all = BuildingClass::Array.get();
  if (!all || !all->Items || !sale->Owner) return true;
  for (int i = 0; i < all->Count; ++i) {
    auto* b = all->Items[i];
    if (!b || b == sale || b->Owner != sale->Owner || b->UniqueID == sale->UniqueID
        || !nx_land_vehicle_factory(b) || !b->IsAlive || !b->IsOnMap || !b->ActuallyPlacedOnMap || b->InLimbo
        || b->Health <= 0 || b->MindControlledBy || b->BeingWarpedOut
        || b->WarpingOut || b->TemporalTargetingMe
        || b->CurrentMission == Mission::Selling || b->QueuedMission == Mission::Selling
        || b->CurrentMission == Mission::Construction || b->QueuedMission == Mission::Construction
        || b->BState == int(BStateType::Construction)) continue;
    return false;
  }
  return true;
}

static bool nx_request_sell(BuildingClass* building) {
  const uint32_t ptr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(building));
  // An active relocation owns this CY until its transform finishes or is
  // cancelled. Do not turn that in-flight pack request into a cash sale.
  // Ordinary untagged building sales retain their existing native behavior.
  if (nx_is_packing_conyard(ptr)) return false;
  building = nx_live_building(ptr);
  if (!building || !building->IsAlive || building->InLimbo
      || !building->IsOnMap || building->Health <= 0 || !building->Type
      || !building->Owner || building->Owner->IsHumanPlayer
      || building->Owner->Defeated) {
    return false;
  }
  // Repeated IPC/controller decisions must not restart an accepted sell mission.
  if (building->CurrentMission == Mission::Selling
      || building->QueuedMission == Mission::Selling) {
    return true;
  }
  if (building->CurrentMission == Mission::Construction
      || building->QueuedMission == Mission::Construction
      || building->Type->Unsellable || nx_last_vehicle_factory(building)
      || !game_CanSellBuilding(building)) {
    return false;
  }
  game_RequestSellBuilding(building, 1);
  // Buildings without a buildup may disappear inside the native call. Resolve
  // membership again before reading state; true means accepted, not refunded.
  building = nx_live_building(ptr);
  return !building || building->CurrentMission == Mission::Selling
      || building->QueuedMission == Mission::Selling;
}

static bool nx_request_conyard_pack(BuildingClass* building, int house_index) {
  const uint32_t ptr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(building));
  if (nx_is_packing_conyard(ptr)) return true;
  // Do not enter Selling unless all four independent interception sites and
  // their ordinary fall-through paths are installed exactly as validated.
  if (!nx_conyard_pack_hooks_ready()) return false;
  // These are the native CY redeploy prerequisites checked by Mission_Selling.
  // Refuse before assigning Selling: a rejected redeploy must never become a
  // cash refund. 0xA8B238 is SessionClass::GameMode (zero is a campaign).
  if (!building->IsAlive || building->InLimbo || !building->IsOnMap
      || building->Health <= 0 || !building->Type || !building->Owner
      || building->Owner->IsHumanPlayer || building->Owner->Defeated
      || !building->Type->ConstructionYard || !building->Type->UndeploysInto
      || !*reinterpret_cast<const int*>(0xA8B238)
      || !static_cast<byte>(Unsorted::MCVRedeploy)
      || building->MindControlledBy || building->BeingWarpedOut
      || building->CurrentMission == Mission::Construction
      || building->QueuedMission == Mission::Construction
      || building->CurrentMission == Mission::Selling
      || building->QueuedMission == Mission::Selling
      || building->Type->Unsellable || !game_CanSellBuilding(building)) {
    return false;
  }
  AbstractClass* previous_focus = building->Focus;
  NxEventClass event{};
  event.Type = 30;  // Archive: native rally/deploy target, not a sell event.
  event.HouseIndex = static_cast<int8_t>(house_index);
  game_TargetCtor(&event.Data.Archive.Whom, building);
  event.Data.Archive.Target.m_ID = building->Location.X / 256
      + 1000 * (building->Location.Y / 256);
  event.Data.Archive.Target.m_RTTI = 11;  // Cell at the existing CY.
  game_EventExecute(&event);
  if (!building->Focus) return false;
  g_conyard_packs.push_back({ptr, building->UniqueID, building->Owner,
                            building->Type, building->Focus,
                            static_cast<int>(Unsorted::CurrentFrame)});
  g_conyard_pack_diag_until = static_cast<int>(Unsorted::CurrentFrame) + 900;
  g_conyard_pack_gate_logs = 0;
  nxlog("PACK tag add f=%ld ptr=%08X uid=%lu owner=%p type=%p into=%p focus=%p previous=%p",
        (long)Unsorted::CurrentFrame, ptr, building->UniqueID, building->Owner,
        building->Type, building->Type->UndeploysInto, building->Focus, previous_focus);
  // The ordinary selling animation performs the CY -> its UndeploysInto
  // conversion, retaining health and ownership. The four tagged-only hooks
  // below select that branch for a bot-owned CY without changing house flags.
  game_RequestSellBuilding(building, 1);
  building = nx_live_building(ptr);
  const bool accepted = !building || building->CurrentMission == Mission::Selling
      || building->QueuedMission == Mission::Selling;
  if (!accepted) {
    g_conyard_packs.pop_back();
    building->Focus = previous_focus;
  }
  return accepted;
}

// Ownership is checked before entering the ordinary native sell path. We never
// swap CurrentPlayer or enqueue ClickEvent through the spawner. Like the other
// synchronous AI commands this still requires symmetry before true MP support.
static bool nx_redundant_pair(BuildingClass*,HouseClass*,const NxCmdSlot*);
static bool nx_idle_sale(BuildingClass*,HouseClass*,const NxCmdSlot*);
static void handle_sell(NxCmdSlot* slot) {
  int hi = slot->house_index;
  if (hi <= 0) {
    HouseClass* current = HouseClass::CurrentPlayer.get();
    if (!current) {
      slot->result = -2; slot->status = NX_ERROR;
      nxlog("SELL failed: current player not available");
      return;
    }
    hi = current->ArrayIndex;
  }
  HouseClass* target = nx_resolve_house(hi);
  if (!target) {
    slot->result = -2; slot->status = NX_ERROR;
    nxlog("SELL failed: house %d not found", hi);
    return;
  }
  BuildingClass* building = nx_live_building(slot->object_ptr);
  if (!building) {
    slot->result = -8; slot->status = NX_ERROR;
    nxlog("SELL skip: building 0x%08X is dead/stale (not in BuildingClass::Array)",
          slot->object_ptr);
    return;
  }
  if (building->Owner != target) {
    slot->result = -9; slot->status = NX_ERROR;
    nxlog("SELL skip: building 0x%08X owner mismatch (target house=%d)",
          slot->object_ptr, hi);
    return;
  }
  // A captured building can be sold or destroyed and its storage immediately
  // reused by a different building belonging to the same house. The optional
  // generation travels in X, which also survives the multiplayer event path.
  if (slot->rtti_id==0 && slot->coord_x &&
      unsigned(slot->coord_x)!=building->UniqueID) {
    slot->result=-11; slot->status=NX_ERROR;
    nxlog("SELL skip: changed identity ptr=%08X expected=%u actual=%u",
          slot->object_ptr,unsigned(slot->coord_x),building->UniqueID);
    return;
  }
  // Both identities survive MP transit. A keeper sold, destroyed or captured
  // while the command was in flight cannot authorize the second sale.
  if ((slot->rtti_id==1 && !nx_redundant_pair(building,target,slot)) ||
      (slot->rtti_id==2 && !nx_idle_sale(building,target,slot))) {
    slot->result=1; slot->status=NX_OK;
    return; // stale plan, re-evaluate on the next snapshot
  }
  if (!nx_request_sell(building)) {
    slot->result = -3;
    slot->status = NX_ERROR;
    nxlog("SELL rejected: not an eligible AI building (ptr=0x%08X)", slot->object_ptr);
    return;
  }
  slot->result = 0;
  slot->status = NX_OK;
  nxlog("SELL accepted: ptr=0x%08X house=%d", slot->object_ptr, hi);
}

// 维修 (建筑自动维修, NexGen.ini [RepairMechanism] 驱动): 直接调 BuildingClass::SetRepairState(0x446FF0),
// NOT ClickEvent —— SELL 的 ClickEvent(0x16) 路径在 AI 位实测崩游戏(rules_config SELL_ENABLE 注释),
// SetRepairState 是引擎自己也对 AI house 建筑调的函数, 只置维修标志(回血/扣钱在 Update tick 用建筑自家 house 的钱),
// control=1 幂等(已在修则空操作) => Python 侧无需"开关去重"。同步执行 = 单机正确 / 真 MP OOS (同 PLACE/DEPLOY/SELL)。
// 引擎 SetRepairState 不校验 owner -> 这里【自己校验】object_ptr 确实是该 house 当前的一栋建筑 (防野指针 + 只修自己的楼)。
static void handle_repair(NxCmdSlot* slot) {
  int hi = slot->house_index;
  if (hi <= 0) hi = HouseClass::CurrentPlayer->ArrayIndex;
  if (slot->object_ptr == 0) {
    slot->result = -7;
    slot->status = NX_ERROR;
    nxlog("REPAIR failed: null object_ptr");
    return;
  }
  HouseClass* target = nx_resolve_house(hi);
  if (!target) {
    slot->result = -2;
    slot->status = NX_ERROR;
    nxlog("REPAIR failed: house %d not found", hi);
    return;
  }
  // 校验 object_ptr 确实是该 house 当前拥有的一栋建筑 (防野指针 + 引擎不校验 owner -> 只修自己的楼)
  BuildingClass* bld = nullptr;
  for (int i = 0; i < target->Buildings.Count; i++) {
    if (target->Buildings.Items[i] &&
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(target->Buildings.Items[i])) == slot->object_ptr) {
      bld = target->Buildings.Items[i];
      break;
    }
  }
  if (!bld) {
    slot->result = -9;
    slot->status = NX_ERROR;
    nxlog("REPAIR rejected: ptr 0x%08X 不属于 house %d (野指针/非该house建筑)", slot->object_ptr, hi);
    return;
  }
  // A Python snapshot may predate a native emergency sale in this very frame.
  // Do not restart repairs after the sell mission has already been accepted.
  if (slot->rtti_id != 0 && (bld->CurrentMission == Mission::Selling
      || bld->QueuedMission == Mission::Selling)) {
    slot->result = 0; slot->status = NX_OK;
    return;
  }
  int control = slot->rtti_id;   // 复用 rtti_id 当 control: 1=开(默认) / 0=关 / -1=切换
  game_SetRepairState(bld, control);
  slot->result = 0;
  slot->status = NX_OK;
  nxlog("REPAIR ok: ptr=0x%08X house=%d control=%d", slot->object_ptr, hi, control);
}

static void nx_prepare_walk_deployment(TechnoClass*);
static bool nx_wait_for_walk(TechnoClass*,NxCmdSlot*);
static void nx_cancel_walk_wait(unsigned);
static bool nx_resolve_posture(TechnoClass*,NxCmdSlot*);
static bool nx_gas_owned(TechnoClass* unit);
static bool nx_defer_to_gas(TechnoClass* unit,NxCmdSlot* slot) {
  if (!nx_gas_owned(unit)) return false;
  slot->result=-12; slot->status=NX_ERROR;
  nxlog("GAS deferred frame=%d h=%d uid=%u cmd=%u mission=%d left=%d",
        int(Unsorted::CurrentFrame),slot->house_index,unit->UniqueID,unsigned(slot->cmd),
        slot->rtti_id,int(unit->BerzerkDurationLeft));
  return true;
}
static void handle_deploy(NxCmdSlot* slot) {
  int hi = slot->house_index;
  if (hi <= 0) {
    HouseClass* current = HouseClass::CurrentPlayer.get();
    if (!current) {
      slot->result = -2; slot->status = NX_ERROR;
      nxlog("DEPLOY failed: current player not available");
      return;
    }
    hi = current->ArrayIndex;
  }
  HouseClass* target = nx_resolve_house(hi);
  if (!target) {
    slot->result = -2; slot->status = NX_ERROR;
    nxlog("DEPLOY failed: house %d not found", hi);
    return;
  }

  // 快照中的 MCV/CY 可能已死亡或地址已复用，所以先从 TechnoArray
  // 重新解析活体，再严格校验 owner；失败时宁可让 Python 重试，也不能把裸指针交给引擎。
  TechnoClass* techno = nx_live_techno(slot->object_ptr);
  if (!techno) {
    slot->result = -8; slot->status = NX_ERROR;
    nxlog("DEPLOY skip: techno 0x%08X is dead/stale (not in TechnoClass::Array)",
          slot->object_ptr);
    return;
  }
  if (techno->Owner != target) {
    slot->result = -9; slot->status = NX_ERROR;
    nxlog("DEPLOY skip: techno 0x%08X owner mismatch (target house=%d)",
          slot->object_ptr, hi);
    return;
  }

  // The actor can die between the decision and this game tick. A live
  // replacement at the same address can even belong to the same house.
  if (slot->heap_id && unsigned(slot->heap_id)!=techno->UniqueID) {
    slot->result=-11; slot->status=NX_ERROR;
    nxlog("DEPLOY stale identity house=%d expected=%u actual=%u",
          hi,unsigned(slot->heap_id),techno->UniqueID);
    return;
  }
  if (!techno->IsAlive || techno->InLimbo || !techno->IsOnMap
      || techno->Health <= 0) {
    slot->result = -8; slot->status = NX_ERROR;
    return;
  }
  if (nx_defer_to_gas(techno,slot))return;
  if(slot->rtti_id!=1) nx_cancel_walk_wait(techno->UniqueID);
  if (slot->rtti_id && nx_resolve_posture(techno,slot))return;
  if (auto* building = nx_live_building(slot->object_ptr)) {
    if (!nx_request_conyard_pack(building, hi)) {
      slot->result = -3; slot->status = NX_ERROR;
      nxlog("PACK rejected: CY cannot redeploy (ptr=0x%08X house=%d)",
            slot->object_ptr, hi);
      return;
    }
    slot->result = 0; slot->status = NX_OK;
    nxlog("PACK accepted: existing CY -> MCV ptr=0x%08X house=%d",
          slot->object_ptr, hi);
    return;
  }
  // Event 9 is the native unit deploy/unload request. It queues Mission_Unload;
  // completion is asynchronous and must be observed in subsequent snapshots.
  // 0x6FFE00 is a thiscall event-enqueue helper using CurrentPlayer, so it must
  // not be used here (nor called through the old incorrect cdecl signature).
  if (!game_CanDeployUnit(techno)) {
    slot->result = -3;
    slot->status = NX_ERROR;
    nxlog("DEPLOY rejected: native deployment check (ptr=0x%08X)", slot->object_ptr);
    return;
  }
  if(slot->rtti_id==1 && nx_wait_for_walk(techno,slot))return;
  if(slot->heap_id) nx_prepare_walk_deployment(techno);
  NxEventClass event{};
  event.Type = 9;
  event.HouseIndex = static_cast<int8_t>(hi);
  game_TargetCtor(&event.Data.Mega.Whom, techno);
  game_EventExecute(&event);
  slot->result = 0;
  slot->status = NX_OK;
  nxlog("DEPLOY accepted: ptr=0x%08X house=%d", slot->object_ptr, hi);
}

// NX_MISSION: 命令一台单位(object_ptr, 属 house_index)执行一个任务(rtti_id=Mission),
// 可带目标对象(type_ptr, 如 ENTER 矿厂)或目标格(coord_x/y leptons, 如 MOVE/HARVEST)。
// 造 MegaMission EventClass(HouseIndex=该家) 后【直接调 Execute】= 直接派活, 绕开 OutList/spawner。
static bool nx_maneuver_rad_command(TechnoClass*, NxCmdSlot*);
static void nx_maneuver_cancel(TechnoClass*);
static bool nx_focus_attack(TechnoClass*, ObjectClass*);
static void nx_focus_release(TechnoClass*);
static bool nx_sentry_command(TechnoClass*, NxCmdSlot*);
static void nx_sentry_release(TechnoClass*);
static bool nx_control_command(TechnoClass*, NxCmdSlot*);
static bool nx_end_ore_escape(TechnoClass*,const NxCmdSlot*);
static constexpr int NxEndOreEscape=0x7f;
static bool nx_ore_token(unsigned value) { return (value>>30)==1; }
static bool nx_rule_aim(TechnoClass*,TechnoClass*,HouseClass*);
static void nx_control_release(TechnoClass*);
namespace nxmagnet { inline bool holding(const TechnoClass* unit); inline bool armed(TechnoClass* unit); }
namespace nxcaptive {
inline bool is(TechnoClass*,const char*);
inline bool sell(TechnoClass*,NxCmdSlot*);
inline bool beginAdmission(TechnoClass*,BuildingClass*);
}
// MagneticBeam installs its own locomotor and sets the victim's destination.
// Yield both the initial pickup and the native drop before resuming AI orders.
// Explicitly tagged clearance request. The yard identity is separate
// from the actor UID. It must still cover the actor at execution time.
static constexpr int NxYardExit=0x45584954;
static bool nx_resume_factory_drive(TechnoClass*,const NxCmdSlot*);
static bool nx_validate_yard_exit(TechnoClass*,const NxCmdSlot*);
static bool nx_magnetic_motion(const TechnoClass* unit) {
  return unit->LocomotorSource || unit->IsBeingManipulated ||
         (unit->IsFallingDown && unit->BeingManipulatedBy);
}
namespace nxsuper { inline bool enemy(HouseClass*,HouseClass*); }
namespace nxsurrender { inline bool managed(HouseClass*); }
// An identity-bound Enter has no safe cell-only fallback. Validate both
// ends before relinquishing a sentry, pressure move or target lease.
static bool nx_entry_receiver(NxCmdSlot* slot,HouseClass* house,TechnoClass* actor,TechnoClass*& checked) {
  if (slot->rtti_id!=7 || !slot->heap_id || !slot->is_naval || !nxsurrender::managed(house))return true;
  if (actor->Owner!=house) {
    slot->result=-9;slot->status=NX_ERROR;return false;
  }
  auto* receiver=nx_live_techno(slot->type_ptr);
  if (!receiver || receiver->UniqueID!=unsigned(slot->is_naval) ||
      !receiver->IsAlive || !receiver->IsOnMap || receiver->InLimbo || receiver->Health<=0) {
    slot->result=-10;slot->status=NX_ERROR;
    nxlog("ENTER stale actor=%u receiver=%u",actor->UniqueID,unsigned(slot->is_naval));
    return false;
  }
  checked=receiver;
  return true;
}
static void handle_mission(NxCmdSlot* slot) {
  const bool focused = slot->rtti_id == 0x7b;
  if (focused) slot->rtti_id = 1;
  int hi = slot->house_index;
  if (slot->object_ptr == 0) {
    slot->result = -7; slot->status = NX_ERROR;
    nxlog("MISSION failed: null object_ptr"); return;
  }
  if (hi <= 0) hi = HouseClass::CurrentPlayer->ArrayIndex;
  HouseClass* target = nx_resolve_house(hi);
  if (!target) {
    slot->result = -2; slot->status = NX_ERROR;
    nxlog("MISSION failed: house %d not found", hi); return;
  }
  // ★活体校验(防 use-after-free 崩溃, 见 nx_live_techno 注释): Whom 必须仍在册, 否则跳过整条命令。
  TechnoClass* whom = nx_live_techno(slot->object_ptr);
  if (!whom) {
    slot->result = -8; slot->status = NX_ERROR;
    nxlog("MISSION skip: 单位 0x%08X 已阵亡/过期指针(不在 TechnoArray)", slot->object_ptr);
    return;
  }
  if (whom->Owner && whom->Owner->ArrayIndex != hi) {   // 指针已被复用成别家单位 -> 别命令错人
    slot->result = -9; slot->status = NX_ERROR;
    nxlog("MISSION skip: 单位 0x%08X 属 house %d != 目标 %d(指针复用)",
          slot->object_ptr, whom->Owner->ArrayIndex, hi);
    return;
  }
  // 目标对象若给了也必须仍在册: 攻击(mission=1)一个已死目标无意义且必崩 -> 整条作废;
  // 未绑定身份的旧任务仍兼容保留格子移动。接管电脑显式绑定的入驻必须两端身份一致。
  if (slot->heap_id && unsigned(slot->heap_id) != whom->UniqueID) {
    slot->result = -11; slot->status = NX_ERROR; return;
  }
  if (nx_defer_to_gas(whom,slot))return;
  if (nx_magnetic_motion(whom) || nxmagnet::holding(whom)) {
    slot->result = -12; slot->status = NX_ERROR; return;
  }
  // This notification never issues a MegaMission or cancels any other
  // owner. The simulation thread still checks actor, owner and generation.
  if (slot->rtti_id==NxEndOreEscape) {
    const bool ok=nx_end_ore_escape(whom,slot);
    slot->result=ok ? 0 : -12; slot->status=ok ? NX_OK : NX_ERROR; return;
  }
  nx_cancel_walk_wait(whom->UniqueID);
  TechnoClass* entryReceiver=nullptr;
  if (!nx_entry_receiver(slot,target,whom,entryReceiver))return;
  if (slot->rtti_id==0x77 && slot->coord_z==NxYardExit) {
    if (nx_resume_factory_drive(whom,slot)) {slot->result=0; slot->status=NX_OK; return;}
    const bool ok=nx_validate_yard_exit(whom,slot);
    nxlog("NEXIT yard f=%d h=%d uid=%u facility=%u goal=%d,%d verified=%d",
          int(Unsorted::CurrentFrame),hi,whom->UniqueID,unsigned(slot->is_naval),
          slot->coord_x/256,slot->coord_y/256,int(ok));
    if (!ok) {slot->result=-12; slot->status=NX_ERROR; return;}
    slot->is_naval=0;
    slot->coord_z=0;
  }
  if (slot->rtti_id == 0x71) {
    // A single idle slew. Preserve native turn rate, target acquisition and firing.
    auto* b = nx_live_building(slot->object_ptr);
    const bool ok = b && b == whom && b->Owner == target && slot->heap_id &&
        nx_tactical_managed(b->Owner) && b->IsAlive && b->Health > 0 && b->IsOnMap &&
        !b->InLimbo && !b->BeingWarpedOut && !b->MindControlledBy && b->Type &&
        !strcmp(b->Type->ID,"GTGCAN") && !b->Target && !slot->type_ptr &&
        b->CurrentMission != Mission::Construction && b->CurrentMission != Mission::Selling &&
        b->CurrentMission != Mission::Attack && b->QueuedMission != Mission::Attack &&
        b->QueuedMission != Mission::Selling && unsigned(slot->coord_x) < 65536u;
    if(ok) {
      // Fixed buildings rotate the turret on PrimaryFacing. SecondaryFacing
      // is the mobile turret channel and has zero ROT on a Grand Cannon.
      b->PrimaryFacing.SetDesired(DirStruct(int(slot->coord_x)));
      nxlog("CANNON idle slew uid=%u from=%u to=%d", b->UniqueID,
            unsigned(b->PrimaryFacing.Current().Raw), int(slot->coord_x));
    }
    slot->result = ok ? 0 : -12; slot->status = ok ? NX_OK : NX_ERROR; return;
  }
  if (slot->rtti_id == 0x72 || slot->rtti_id == 0x73) {
    const bool selling=slot->rtti_id==0x72;
    auto* station=selling ? nullptr : nx_live_building(slot->type_ptr);
    const bool ok=nx_tactical_managed(whom->Owner) && (selling ? nxcaptive::sell(whom,slot) :
        station && station->UniqueID==unsigned(slot->is_naval) && station->Owner==whom->Owner &&
        station->Type->Grinding && nxcaptive::beginAdmission(whom,station));
    if(selling || !ok) {slot->result=ok ? 0 : -12;slot->status=ok ? NX_OK : NX_ERROR;return;}
    slot->rtti_id=7; // Continue through the regular grinder admission.
  }
  if (slot->rtti_id==1 && nx_tactical_managed(whom->Owner) && nxmagnet::armed(whom))
    slot->rtti_id=0x78;
  if (slot->rtti_id >= 0x74 && slot->rtti_id <= 0x78) {
    const bool ok=nx_control_command(whom,slot);
    if(!ok && slot->rtti_id==0x75)nxlog("PARASITE rejected uid=%u target=%u",whom->UniqueID,unsigned(slot->is_naval));
    slot->result=ok ? 0 : -12; slot->status=ok ? NX_OK : NX_ERROR; return;
  }
  if (slot->rtti_id == 0x7c) {
    // Retired speed-pacing service. Reject stale clients without passing this
    // non-engine opcode into MegaMission. No unit speed writes remain.
    slot->result = -12; slot->status = NX_ERROR; return;
  }
  if (slot->rtti_id == 0x7d) {
    nx_control_release(whom);
    nx_sentry_release(whom);
    const bool ok = nx_maneuver_rad_command(whom, slot);
    slot->result = ok ? 0 : -12; slot->status = ok ? NX_OK : NX_ERROR; return;
  }
  if (slot->rtti_id == 0x79 || slot->rtti_id == 0x7a) {
    nx_control_release(whom);
    const bool ok=nx_sentry_command(whom,slot);
    slot->result=ok ? 0 : -12; slot->status=ok ? NX_OK : NX_ERROR; return;
  }
  nx_sentry_release(whom);
  if (slot->rtti_id != 0x7e) nx_maneuver_cancel(whom);
  uint32_t tgt_ptr = 0;
  if (slot->type_ptr) {
    ObjectClass* liveTarget = entryReceiver ? entryReceiver : nx_live_techno(slot->type_ptr);
    if (!liveTarget && slot->rtti_id == 1) {
      for (int i = 0; i < TerrainClass::Array->Count; ++i) {
        auto* tree = TerrainClass::Array->Items[i];
        if (unsigned(tree) == slot->type_ptr && tree && tree->IsAlive &&
            tree->IsOnMap && !tree->InLimbo && tree->Health > 0 && tree->Type && !tree->Type->Immune) {
          liveTarget = tree; break;
        }
      }
    }
    if (liveTarget && (!slot->is_naval || unsigned(slot->is_naval) == liveTarget->UniqueID)) {
      tgt_ptr = slot->type_ptr;
    } else if (slot->rtti_id == 1) {                    // MISSION_ATTACK
      slot->result = -10; slot->status = NX_ERROR;
      nxlog("MISSION skip: 攻击目标 0x%08X 已阵亡(过期指针)", slot->type_ptr);
      return;
    } else {
      nxlog("MISSION: 目标 0x%08X 已阵亡, 丢弃目标(mission=%d 保留格子)",
            slot->type_ptr, (int)slot->rtti_id);
    }
  }
  // The AI slot is already being executed on the simulation thread (on
  // both peers for network play). Return the actual target-only result.
  // Player key bindings continue to use their native MegaMission event.
  if (slot->rtti_id==0x7e && g_ai_disabled && !target->IsHumanPlayer) {
    const bool ok=tgt_ptr && nx_rule_aim(whom,reinterpret_cast<TechnoClass*>(tgt_ptr),target);
    slot->result=ok ? 0 : (tgt_ptr ? -12 : -10);
    slot->status=ok ? NX_OK : NX_ERROR;
    return;
  }
  if (slot->rtti_id != 0x7e) nx_control_release(whom);
  if (focused) {
    if (!tgt_ptr || !nx_focus_attack(whom, reinterpret_cast<ObjectClass*>(tgt_ptr))) {
      slot->result=-12; slot->status=NX_ERROR; return;
    }
    // Lease renewal must not reset a healthy native flight / bombing mission.
    if (whom->Target == reinterpret_cast<AbstractClass*>(tgt_ptr) && whom->CurrentMission == Mission::Attack) {
      slot->result=0; slot->status=NX_OK; return;
    }
  } else if (slot->rtti_id != 0x7e) nx_focus_release(whom);
  NxEventClass E;
  memset(&E, 0, sizeof(E));
  E.Type = 4;                              // EventType::MegaMission
  E.IsExecuted = 0;
  E.HouseIndex = static_cast<int8_t>(hi);
  E.Frame = 0;
  game_TargetCtor(&E.Data.Mega.Whom, reinterpret_cast<void*>(slot->object_ptr));  // whom = 单位
  E.Data.Mega.Mission = static_cast<uint8_t>(slot->rtti_id);
  // ★2026-07-02 定论: 原生 Enter 用 Destination=矿厂对象(r52), 但那依赖 AI 寻路栈把"对象目的地"翻成
  //   移动 —— NexGen 把 AI 家锁死后这段不跑 -> 牛拿到 Enter 却不动/过载。所以【不照抄对象编码】,
  //   改用低层直驱: Destination = 目标【格】(r11) 能不经 AI 门驱动移动。ENTER 时 Python 传"靠泊格"
  //   (矿厂+(3,1)=牛真实卸矿的黄格, 实测所有 NAREFN 一致), 可达不撞 -> 不攻击(修问题2)、直进黄格(修问题1)。
  //   Target=矿厂对象(告诉引擎"进哪个厂", v7 实测此组合能靠泊)。type_ptr 与 coord 各占一字段, 互不排斥。
  if (tgt_ptr) {                           // 目标对象(已活体校验): Attack=敌单位 / ENTER=矿厂
    game_TargetCtor(&E.Data.Mega.Target, reinterpret_cast<void*>(tgt_ptr));
  }
  if (slot->coord_x || slot->coord_y) {    // Destination = 目标格(r11): ENTER=靠泊格(黄格); MOVE/HARVEST=目标格
    int cx = slot->coord_x / 256, cy = slot->coord_y / 256;
    E.Data.Mega.Destination.m_ID   = cx + 1000 * cy;
    E.Data.Mega.Destination.m_RTTI = 11;   // AbstractType::Cell
  }
  // Infantry enter an object (transport, garrison, capture or bioreactor).
  // The vehicle docking cell workaround above turns infantry Enter into an
  // attack/approach and never establishes the passenger/garrison handshake.
  using NxObjectKind = AbstractType (__thiscall*)(ObjectClass*);
  const auto objectKind = reinterpret_cast<NxObjectKind>((*reinterpret_cast<void***>(whom))[0x2C/4]);
  auto* admission = slot->rtti_id == 7 && tgt_ptr ? nx_live_building(tgt_ptr) : nullptr;
  if (admission && admission->Type->Grinding && admission->Owner == whom->Owner &&
      (objectKind(whom) == AbstractType::Unit || objectKind(whom) == AbstractType::Infantry)) {
    // The game's grinder click uses Eaten with the building as Destination.
    // The engine owns the approach, removal, sound and actual refund.
    E.Data.Mega.Mission = static_cast<uint8_t>(Mission::Eaten);
    E.Data.Mega.Target = {};
    game_TargetCtor(&E.Data.Mega.Destination, admission);
  } else if (slot->rtti_id == 7 && tgt_ptr && objectKind(whom) == AbstractType::Infantry) {
    auto* infantry=static_cast<InfantryClass*>(whom);
    auto* target=reinterpret_cast<TechnoClass*>(tgt_ptr);
    const auto targetKind=reinterpret_cast<NxObjectKind>((*reinterpret_cast<void***>(target))[0x2C/4]);
    Mission entryMission=Mission::Enter;
    if(targetKind(target)==AbstractType::Building) {
      auto* b=static_cast<BuildingClass*>(target);
      const bool opposing=nxsuper::enemy(whom->Owner,b->Owner);
      const bool spy=opposing && infantry->Type->Infiltrate && b->Type->Spyable;
      const bool special=opposing && infantry->Type->C4 && b->Type->CanC4;
      const bool permitted=spy || special || (infantry->Type->Engineer ? b->Type->Capturable :
          b->Type->InfantryAbsorb || (infantry->Type->Occupier && b->Type->CanBeOccupied &&
          b->Occupants.Count<b->Type->MaxNumberOccupants));
      if(!permitted) {
        slot->result=-13;slot->status=NX_ERROR;
        nxlog("ENTER rejected uid=%u building=%u reason=not-enterable",whom->UniqueID,b->UniqueID);
        return;
      }
      // Capture handles engineering/garrison admission. Absorbing structures
      // use the passenger boarding handshake, just like a transport.
      entryMission=special ? Mission::Sabotage : spy ? Mission::Capture :
          (b->Type->InfantryAbsorb ? Mission::Enter : Mission::Capture);
      if(spy || special)nxlog("ALLIED entry f=%d unit=%s target=%s mission=%d",
          int(Unsorted::CurrentFrame),infantry->Type->ID,b->Type->ID,int(entryMission));
      E.Data.Mega.Mission=static_cast<unsigned char>(entryMission);
    }
    if(whom->CurrentMission==entryMission && infantry->Destination==target) {
      slot->result=0;slot->status=NX_OK;return;
    }
    // Building Capture needs the building as its mission target; boarding a
    // transport only needs Destination. Interrupt the old mission before the
    // target is assigned so a conscript cannot fire a transitional shot.
    if(entryMission==Mission::Enter)E.Data.Mega.Target={};
    using Set=void(__thiscall*)(TechnoClass*,AbstractClass*);
    using Force=void(__thiscall*)(MissionClass*,Mission);
    reinterpret_cast<Set>((*reinterpret_cast<void***>(whom))[0x3C8/4])(whom,nullptr);
    reinterpret_cast<Force>((*reinterpret_cast<void***>(whom))[0x1F0/4])(whom,entryMission);
    game_TargetCtor(&E.Data.Mega.Destination, reinterpret_cast<void*>(tgt_ptr));
  }
  if (slot->rtti_id == 7 && tgt_ptr && objectKind(whom) == AbstractType::Unit) {
    auto* target=reinterpret_cast<TechnoClass*>(tgt_ptr);
    const auto targetKind=reinterpret_cast<NxObjectKind>((*reinterpret_cast<void***>(target))[0x2C/4]);
    if(targetKind(target)==AbstractType::Building && static_cast<BuildingClass*>(target)->Type->UnitRepair) {
      // A service depot requires its object/radio docking handshake. The
      // refinery cell workaround only drives around the outside of this pad.
      game_TargetCtor(&E.Data.Mega.Destination,target);
    }
  }
  // ★嗅探实测(真人点击 ground truth): 原生 MegaMission 永远带 Follow=(whom的Fetch_ID, rtti=0)。
  // 缺它 Move/Harvest 碰巧能用, 但 ENTER(进厂卸矿)不生效 —— 照抄原生编码。
  E.Data.Mega.Follow.m_ID   = E.Data.Mega.Whom.m_ID;
  E.Data.Mega.Follow.m_RTTI = 0;
  const auto priorHunt=nx_requested_hunt;
  nx_requested_hunt=E.Data.Mega.Mission==static_cast<unsigned char>(Mission::Hunt)
      ? reinterpret_cast<uintptr_t>(whom) : 0;
  game_EventExecute(&E);
  nx_requested_hunt=priorHunt;
  slot->result = 0; slot->status = NX_OK;
  nxlog("MISSION ok: unit=0x%08X house=%d mission=%d tgt=0x%08X cell=(%d,%d)",
        slot->object_ptr, hi, (int)E.Data.Mega.Mission, tgt_ptr,
        slot->coord_x / 256, slot->coord_y / 256);
}

// ═══════════════════════════════════════════════════════════════════════════
// 自动手点 (C++ 终局版, 2026-07-03): 桶真满的瞬间, 若卸矿口真空闲, 以该家名义"点矿厂"
// ═══════════════════════════════════════════════════════════════════════════
// 为什么从 Python 搬进来 (v7-v13 十三轮血泪): Python 隔30帧的旧照片猜引擎状态 ——
//   值猜桶数(宝石20桶=值1050被误判满载)、卸矿limbo盲区(占用误判->Enter被拒->Guard呆立statue)、
//   慢一拍(等一等再点=点进引擎返厂半路打断握手->被拒暴涨)。
// C++ 同帧真数据, 四道保险:
//   ① 桶数精确: Tiberium总量 vs Type->Storage(桶容量), 宝石混装通吃;
//   ② 占用精确: 矿厂 RadioLinks(含在途已挂链的), 无盲区; 忙->本趟放弃交引擎原生排队(绝不追点);
//   ③ 只碰 CurrentMission==Harvest(10): 玩家手令(Move/Stop/手点)绝不覆盖;
//   ④ 每趟一次: wasFull 闩锁, 掉下半满才解锁。
// 开关: NexGen.ini [HarvesterMicro] AiMinerOptimize(非玩家家)/PlayerMinerOptimize(玩家家)。
static uint8_t g_adc_wasfull[512];   // unit指针hash -> 本趟已处理 (冲突无害=最多少点一次)
static bool g_adc_ai = true, g_adc_player = false, g_adc_read = false;
static long g_adc_clicks = 0;

static bool nx_deso_miner_order(TechnoClass*);
static bool nx_can_restart_ore(UnitClass*);
#include "miner_controller.hpp"
#include "maneuver_radiation.hpp"

static void nx_auto_dock_click() {
  if (!g_adc_read) {
    g_adc_read = true;
    char b1[16] = {0}, b2[16] = {0};
    GetPrivateProfileStringA("HarvesterMicro", "AiMinerOptimize", "yes", b1, sizeof(b1), ".\\NexGen.ini");
    GetPrivateProfileStringA("HarvesterMicro", "PlayerMinerOptimize", "no", b2, sizeof(b2), ".\\NexGen.ini");
    g_adc_ai = (b1[0] == 'y' || b1[0] == 'Y' || b1[0] == '1' || b1[0] == 't' || b1[0] == 'T');
    g_adc_player = (b2[0] == 'y' || b2[0] == 'Y' || b2[0] == '1' || b2[0] == 't' || b2[0] == 'T');
    nxlog("auto-dock-click: ai=%d player=%d (C++同帧真数据版)", (int)g_adc_ai, (int)g_adc_player);
  }
  auto* arr = UnitClass::Array.get();
  if (!arr) return;
  for (int i = 0; i < arr->Count; i++) {
    UnitClass* u = arr->Items[i];
    if (!u || !u->Type || !u->Type->Harvester) continue;
    bool is_player = (u->Owner == HouseClass::CurrentPlayer);
    if (is_player ? !g_adc_player : !g_adc_ai) continue;
    int cap = u->Type->Storage;
    if (cap <= 0) continue;
    float total = u->Tiberium.Tiberium1 + u->Tiberium.Tiberium2
                + u->Tiberium.Tiberium3 + u->Tiberium.Tiberium4;
    // 状态: 0=待满, 1=本趟已点/已交引擎, 2=挂起(满桶时口忙, 返厂途中盯着, 口一空补点)
    // ★"口忙挂起"而非"放弃" (2026-07-03 用户"感觉AI不会手牛了"): 放弃版只覆盖~一半趟
    //   (满桶瞬间口常被上一台占着), 其余趟全原生走位。挂起=牛照常自己返厂, 途中口空立刻补点
    //   (=run-C 实测最好的"点在返厂途中"形态); 引擎先接管靠泊(任务7/16)就作罢, 每趟仍最多一点。
    uint32_t hh = (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(u)) >> 4) & 511;
    if (total < cap - 0.01f) {
      if (total < cap * 0.5f) g_adc_wasfull[hh] = 0;   // 掉下半满(卸掉了) -> 解锁下一趟
      continue;
    }
    if (g_adc_wasfull[hh] == 1) continue;               // 本趟已点/已作罢
    int mis = static_cast<int>(u->CurrentMission);
    if (mis == 7 || mis == 16 || mis == 12) {           // 引擎已在靠泊/卸货 -> 本趟作罢
      g_adc_wasfull[hh] = 1;
      continue;
    }
    if (mis != 10) {                                    // 非自动采矿态(玩家手操 Move/Stop 等) -> 不碰
      if (g_adc_wasfull[hh] == 0) g_adc_wasfull[hh] = 1;   // 满桶时正被手操 -> 本趟不碰
      continue;
    }
    g_adc_wasfull[hh] = 2;                              // 挂起态: 找不到空口就下帧再看
    // 找最近的己方【空闲】矿厂 (RadioLinks 有活链接=忙; 排除 u 自己的链接)。
    // ★分流距离上限(2026-07-03 用户: "前面牛要倒矿时, 后面的跑老远去另一个矿厂"): 空闲厂比
    //   最近厂远超过 2 倍 -> 不分流(留在近厂让引擎排队, 排一会儿比横跨地图快)。
    BuildingClass* best = nullptr;
    long bestd = 0x7FFFFFFF, nearest_any = 0x7FFFFFFF;
    auto* barr = BuildingClass::Array.get();
    for (int j = 0; barr && j < barr->Count; j++) {
      BuildingClass* b = barr->Items[j];
      if (!b || b->Owner != u->Owner || !b->Type || !b->Type->Refinery) continue;
      long dx = (b->Location.X - u->Location.X) / 256;
      long dy = (b->Location.Y - u->Location.Y) / 256;
      long d = dx * dx + dy * dy;
      if (d < nearest_any) nearest_any = d;
      bool busy = false;
      auto& RL = b->RadioLinks;
      for (int k = 0; k < RL.Capacity && RL.Items; k++) {
        if (RL.Items[k] && RL.Items[k] != reinterpret_cast<TechnoClass*>(u)) { busy = true; break; }
      }
      if (busy) continue;
      if (d < bestd) { bestd = d; best = b; }
    }
    if (!best) continue;                                // 全忙/没矿厂 -> 保持挂起, 下帧再看
    if (nearest_any < 0x7FFFFFFF && bestd > nearest_any * 4) continue;   // 空闲厂太远(>2倍距离) -> 挂起等近厂
    // 发"点矿厂"(★按家分编码, 2026-07-03 用户"玩家牛攻击矿厂"后定):
    //   玩家家(引擎活的) -> 【原生人手点击编码】(嗅探铁证): Target=空 + Destination=矿厂【对象】(r52)。
    //     跟真点击一字不差; Target 留空 = 武装矿车永远不会残留"攻击目标=自家矿厂"(被拒降级时开火的病根)。
    //   AI家(被锁死) -> Target=矿厂 + Dest=黄格(格子r11低层直驱; 对象目的地在锁死家不驱动移动, 实测牛不动)。
    NxEventClass E;
    memset(&E, 0, sizeof(E));
    E.Type = 4;                                         // EventType::MegaMission
    E.HouseIndex = static_cast<int8_t>(u->Owner->ArrayIndex);
    game_TargetCtor(&E.Data.Mega.Whom, u);
    E.Data.Mega.Mission = 7;                            // Enter
    int cx = best->Location.X / 256 + 3, cy = best->Location.Y / 256 + 1;   // 黄格=矿厂+(3,1)
    if (is_player) {
      game_TargetCtor(&E.Data.Mega.Destination, best);  // 原生: Dest=矿厂对象, Target 空
    } else {
      game_TargetCtor(&E.Data.Mega.Target, best);
      E.Data.Mega.Destination.m_ID = cx + 1000 * cy;
      E.Data.Mega.Destination.m_RTTI = 11;              // AbstractType::Cell
    }
    E.Data.Mega.Follow.m_ID = E.Data.Mega.Whom.m_ID;
    E.Data.Mega.Follow.m_RTTI = 0;
    game_EventExecute(&E);
    g_adc_wasfull[hh] = 1;                              // 点了 -> 本趟完结(挂起态终止)
    g_adc_clicks++;
    nxlog("ADC f=%ld: 点厂卸 u=%05X h=%d cap=%d -> ref(%d,%d)%s", (long)Unsorted::CurrentFrame,
          (unsigned)(reinterpret_cast<uintptr_t>(u) & 0xFFFFF), (int)u->Owner->ArrayIndex,
          cap, cx - 3, cy - 1, is_player ? " [native]" : "");
  }
}

// ═══════════════════════════════════════════════════════════════════════════
// Per-frame command processing
// ═══════════════════════════════════════════════════════════════════════════

static bool nx_player_tactical_active(HouseClass* house) {
  return g_ai_disabled && house && house==HouseClass::CurrentPlayer &&
      house!=HouseClass::Observer && house->IsHumanPlayer && house->Type &&
      !house->Type->MultiplayPassive && !house->Defeated && !house->IsGameOver &&
      g_player_tactical.active(reinterpret_cast<std::uintptr_t>(house),
          int(Unsorted::CurrentFrame),GetTickCount());
}

static void handle_player_tactical(NxCmdSlot* slot) {
  auto* house=HouseClass::CurrentPlayer.get();
  const bool identity=house && house->ArrayIndex==slot->house_index &&
      unsigned(house)==slot->object_ptr;
  if(!identity || (slot->rtti_id!=0 && slot->rtti_id!=1)) {
    slot->result=-20;slot->status=NX_ERROR;return;
  }
  if(!slot->rtti_id) {
    g_player_tactical.clear();
    nxlog("PLAYER_TACTICAL released house=%d",house->ArrayIndex);
  } else {
    if(!g_ai_disabled || !house->IsHumanPlayer || house==HouseClass::Observer ||
        !house->Type || house->Type->MultiplayPassive || house->Defeated || house->IsGameOver) {
      slot->result=-20;slot->status=NX_ERROR;return;
    }
    const bool wasActive=nx_player_tactical_active(house);
    g_player_tactical.grant(reinterpret_cast<std::uintptr_t>(house),
        int(Unsorted::CurrentFrame),GetTickCount());
    if(!wasActive)nxlog("PLAYER_TACTICAL acquired house=%d expiry_ms=%u",house->ArrayIndex,
        unsigned(nxplayer::Lease::LifetimeMs));
  }
  slot->result=0;slot->status=NX_OK;
}

// These three missions change an existing native movement/sentry controller.
 // Other commands keep their house-update execution point, including queue
 // entries behind a production, deployment, player-ownership or attack command.
static bool between_frame_mission(const NxCmdSlot& slot) {
  return slot.cmd==NX_MISSION && (slot.rtti_id==0x77 || slot.rtti_id==0x79 || slot.rtti_id==0x7a);
}
static void nx_dispatch(NxCmdSlot* slot) {
    switch (slot->cmd) {
      case NX_PRODUCE: handle_produce(slot); break;
      case NX_CANCEL:  handle_cancel(slot); break;
      case NX_PLACE:   handle_place(slot);   break;
      case NX_DEPLOY:  handle_deploy(slot);  break;
      case NX_DELIVER: handle_deliver(slot); break;
      case NX_SELL:    handle_sell(slot);    break;
      case NX_REPAIR:  handle_repair(slot);  break;
      case NX_MISSION: handle_mission(slot); break;
      case NX_SPECIAL: handle_special(slot); break;
      case NX_PLAYER_TACTICAL: handle_player_tactical(slot); break;
      default:
        // 未知 cmd: fail-loud (旧版默认写 NX_OK 会让 Python 误判"成功" -> 静默坑)。
        // 例: Python 发 NX_REPAIR 但 DLL 没重编 -> 这里报错, 不假装成功。
        slot->status = NX_ERROR;
        slot->result = -1;
        nxlog("unknown cmd %d (DLL 版本过旧? 重编 NexGen.dll)", slot->cmd);
        break;
    }
}
static void nx_dispatch_keeping_aim(NxCmdSlot*,uint32_t);
#include "network_commands.hpp"

static void process_commands(bool intermediate=false) {
  if (nxnet::multiplayer || !g_shm) return;
  struct Completed {unsigned long long accepted=0,rejected=0;};
  static Completed completed[8][11];
  static int nextReport=0,lastFrame=-1;
  const int frame=int(Unsorted::CurrentFrame);
  if(frame<lastFrame) {std::memset(completed,0,sizeof(completed));nextReport=0;}
  lastFrame=frame;
  bool released=false;

  uint32_t wp = g_shm->write_pos;
  uint32_t rp = g_shm->read_pos;
  uint32_t pending = wp - rp;  // unsigned arithmetic intentionally handles uint32 wraparound
  if (pending == 0) return;
  if (pending > static_cast<uint32_t>(NX_MAX_SLOTS)) {
    if (intermediate) return; // The ordinary drain owns corrupt-counter recovery.
    // More unread entries than physical slots means the counters were corrupted or another writer
    // overwrote the ring. The overwritten commands cannot be reconstructed safely (they may contain
    // stale game pointers), so fail closed and resynchronise instead of spinning/executing garbage.
    nxlog("command queue desync: write=%u read=%u pending=%u > capacity=%d; dropping backlog",
          wp, rp, pending, NX_MAX_SLOTS);
    g_shm->read_pos = wp;
    return;
  }

  // wp is a snapshot. Process at most one physical ring worth this frame; newly written commands
  // remain for the next frame, so a damaged counter can never trap the game thread in an infinite loop.
  if (intermediate && !between_frame_mission(g_shm->slots[rp % NX_MAX_SLOTS])) return;
  const uint32_t limit=intermediate && pending>16u ? 16u : pending;
  using Clock=std::chrono::steady_clock;
  const auto deadline=intermediate ? Clock::now()+std::chrono::microseconds(500) : Clock::time_point{};
  for (uint32_t processed = 0; processed < limit; processed++) {
    uint32_t idx = rp % NX_MAX_SLOTS;
    NxCmdSlot* slot = &g_shm->slots[idx];

    if (intermediate && (!between_frame_mission(*slot) ||
        (processed && Clock::now()>=deadline))) break;
    // Some handlers initialize their working status to NX_ERROR, then
    // replace it on success. Publish only the final result, as nxnet does.
    NxCmdSlot completedSlot = *slot;
    nx_dispatch(&completedSlot);
    slot->result = completedSlot.result;
    MemoryBarrier();
    slot->status = completedSlot.status;
    MemoryBarrier();
    slot = &completedSlot;

    // Publication is not execution. Record every completed native outcome,
    // including asynchronous tactical requests whose sender does not wait.
    if(slot->status!=NX_OK)nxlog("NACK rejected frame=%d house=%d cmd=%u mission=%d unit=%u uid=%d result=%d",
        int(Unsorted::CurrentFrame),slot->house_index,unsigned(slot->cmd),slot->rtti_id,
        slot->object_ptr,slot->heap_id,slot->result);
    if(slot->house_index>=0 && slot->house_index<8 && slot->cmd<=10) {
      auto& row=completed[slot->house_index][slot->cmd];
      if(slot->status==NX_OK)++row.accepted;else ++row.rejected;
    }
    released|=slot->cmd==NX_PLAYER_TACTICAL && slot->rtti_id==0 && slot->status==NX_OK;
    rp++;
    g_shm->read_pos = rp;
  }
  if(frame>=nextReport || released) {
    for(int h=0;h<8;++h)for(int cmd=0;cmd<=10;++cmd) {
      const auto& row=completed[h][cmd];
      if(row.accepted || row.rejected)nxlog("NACK totals frame=%d house=%d cmd=%d accepted=%llu rejected=%llu",
          frame,h,cmd,row.accepted,row.rejected);
    }
    nextReport=frame+300;
  }
}

// 一次性 dump 各建筑【精确脚印 W×H】到 YURI/nx_footprints.txt, 供 Python 读 -> 精确的 adjacent 重叠判定/摆位散开
// (Python 取不到 mix 里 artmd.ini 的 Foundation; 这里用引擎运行时 GetFoundationWidth/Height(0x45EC90/0x45ECA0))。
static void nx_dump_footprints_once() {
  static bool dumped = false;
  if (dumped) return;
  auto* arr = BuildingTypeClass::Array.get();
  if (!arr || arr->Count <= 0) return;        // 规则/美术还没加载好 -> 下一帧再试
  FILE* f = fopen("nx_footprints.txt", "w");
  if (!f) { dumped = true; return; }
  for (int i = 0; i < arr->Count; i++) {
    BuildingTypeClass* bt = arr->Items[i];
    if (!bt) continue;
    fprintf(f, "%d %d %d\n", i, (int)game_GetFW(bt), (int)game_GetFH(bt, false));
  }
  fclose(f);
  dumped = true;
  nxlog("dumped %d building footprints -> nx_footprints.txt", arr->Count);
}

// Runtime metadata for the Python planner. Keep the legacy three-column dump
// unchanged. Width/height and Adjacent/BaseNormal are the exact inputs already
// used by nx_adjacency_ok; foundations additionally retain non-rectangular cells.
// A malformed/unsupported foundation is explicitly unknown ("-"), not a guessed
// rectangle. Foundation lists use the engine's (0x7fff,0x7fff) sentinel.
static std::string nx_foundation_offsets(BuildingTypeClass* bt, bool include_bib) {
  const CellStruct* cells = game_GetFoundation(bt, include_bib);
  if (!cells) return "-";
  std::string out;
  for (int i = 0; i < 256; ++i) {
    int x = cells[i].X, y = cells[i].Y;
    if (x == 0x7fff && y == 0x7fff) return out.empty() ? "-" : out;
    if (x < -256 || x > 256 || y < -256 || y > 256) return "-";
    if (!out.empty()) out += ';';
    out += std::to_string(x) + ',' + std::to_string(y);
  }
  return "-";
}

static std::string nx_metadata_text(const char* value, size_t limit) {
  std::string out;
  for (size_t i = 0; i < limit && value[i]; ++i) {
    char c = value[i];
    out += (c == '\t' || c == '\r' || c == '\n') ? ' ' : c;
  }
  return out;
}

static void nx_dump_building_specs() {
  static int last_frame = -1;
  static int next_check = 0;
  static std::string previous;
  const int frame = static_cast<int>(Unsorted::CurrentFrame);
  // A second match in the same process must not reuse the previous match's
  // dump. Recheck metadata periodically as maps/mods may override type rules.
  if (frame < last_frame) { previous.clear(); next_check = 0; }
  last_frame = frame;
  if (frame < next_check) return;
  next_check = frame + 150;
  auto* arr = BuildingTypeClass::Array.get();
  if (!arr || arr->Count <= 0) return;

  std::string rows;
  for (int i = 0; i < arr->Count; ++i) {
    BuildingTypeClass* bt = arr->Items[i];
    if (!bt) continue;
    int w = game_GetFW(bt), h = game_GetFH(bt, false);
    if (w <= 0 || h <= 0) continue;
    char row[320];
    const std::string id = nx_metadata_text(bt->ID, sizeof(bt->ID));
    const std::string name = nx_metadata_text(bt->Name, sizeof(bt->Name));
    snprintf(row, sizeof(row), "B\t%u\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%s\t%s\t",
             static_cast<unsigned>(reinterpret_cast<uintptr_t>(bt)),
             bt->ArrayIndex, w, h, bt->Adjacent, bt->BaseNormal ? 1 : 0,
             bt->Naval ? 1 : 0, bt->Refinery ? 1 : 0,
             bt->ExitCoord.X, bt->ExitCoord.Y, bt->ExitCoord.Z,
             id.c_str(), name.c_str());
    rows += row;
    rows += nx_foundation_offsets(bt, false);
    rows += '\t';
    rows += nx_foundation_offsets(bt, true);
    rows += '\n';
  }
  if (rows.empty() || rows == previous) return;

  char tmp_path[96];
  snprintf(tmp_path, sizeof(tmp_path), "nx_building_specs.%lu.tmp", GetCurrentProcessId());
  FILE* file = fopen(tmp_path, "wb");
  if (!file) return;
  bool ok = fprintf(file, "NX_BUILDING_SPECS\t1\t%lu\t%d\n", GetCurrentProcessId(), frame) > 0;
  ok = fwrite(rows.data(), 1, rows.size(), file) == rows.size() && ok;
  ok = fclose(file) == 0 && ok;
  if (ok && MoveFileExA(tmp_path, "nx_building_specs.txt",
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    previous = rows;
    nxlog("dumped runtime building specs -> nx_building_specs.txt");
  } else {
    DeleteFileA(tmp_path);
  }
}

// ═══════════════════════════════════════════════════════════════════════════
// Initialization
// ═══════════════════════════════════════════════════════════════════════════

// ── 把败北条件从"没生产建筑"改成"没任何建筑" (2026-06-26 用户) ─────────────────────
// 二进制扫描(scratchpad/scan_surrender.py + scan2.py)确认:
//  - 投降走 HouseClass::AcceptDefeat(0x4FC0B0)(置 [house+0x1F5]=1) + 自爆走 DestroyAll(0x4FC6D0)。
//  - gamemd 唯一调用点 0x4F8F82(投降)/0x4F8F7B(自爆) 在投降块 0x4F8F79, 条件=该家"生产建筑数"==0;
//    但 NOP 它后仍投降 => Ares.dll 也从自己代码直接调这俩(用自己的条件), 光改 gamemd 没用。
//  - 该家建筑数 = [house+0x2F0](★实测 probe_house_struct.py 读活体进程内存: 各家 [+0x2F0] 精确==其建筑数;
//    注意不是 [+0x2F0]+[+0x2E8] —— [+0x2E8] 是别的计数(195), 早期错加它导致和永远>0、跳板永远跳过=没效果)。
// ★给 AcceptDefeat + DestroyAll 装【条件跳板】(下面 nx_build_cond_stub): 进门先看建筑数,
//   >0(还有楼=丢了生产建筑但没全丢=过早) -> ret 跳过; ==0(真没楼) -> 放行 -> 正常投降/输。
//   不管 gamemd 还是 Ares 谁调, 都过这道闸 => 全局败北条件 = "没任何建筑"(保住快速游戏"0楼就输")。
//   (nx_apply_patch 是早期版本用的通用单点补丁器, 现在用 cond stub, 保留以备他用。)
static bool nx_apply_patch(uintptr_t addr, const uint8_t* expect, const uint8_t* patch,
                           int chk_len, int patch_len, const char* what) {
  uint8_t* p = reinterpret_cast<uint8_t*>(addr);
  if (memcmp(p, expect, chk_len) != 0) {             // 原字节不符(exe版本不对/被别的DLL hook) -> 不打, 防崩
    char got[80] = {0}, exp[80] = {0};
    int n = chk_len < 16 ? chk_len : 16;
    for (int i = 0; i < n; i++) {
      snprintf(got + i * 3, 4, "%02X ", p[i]);
      snprintf(exp + i * 3, 4, "%02X ", expect[i]);
    }
    nxlog("%s SKIPPED: byte mismatch @0x%08X got[%s] expect[%s]",
          what, static_cast<unsigned>(addr), got, exp);
    return false;
  }
  DWORD old = 0;
  if (!VirtualProtect(p, patch_len, PAGE_EXECUTE_READWRITE, &old)) {
    nxlog("%s FAILED: VirtualProtect err=%lu", what, GetLastError());
    return false;
  }
  memcpy(p, patch, patch_len);
  VirtualProtect(p, patch_len, old, &old);
  FlushInstructionCache(GetCurrentProcess(), p, patch_len);
  nxlog("%s applied @0x%08X", what, static_cast<unsigned>(addr));
  return true;
}

// Preserve native elimination at zero buildings; the separate bot controller
// handles voluntary surrender while other assets remain. ESI is the house;
// preserve the caller's registers/flags.
static void __cdecl nx_ares_defeat(HouseClass* house);
static void nx_patch_ares_no_surrender() {
  HMODULE ares = GetModuleHandleA("Ares.dll");
  if (!ares) return;
  const uintptr_t base = reinterpret_cast<uintptr_t>(ares), hit = base + 0x255E7;
  static const uint8_t expect[14] = {
      0x8B, 0xCE, 0xE8, 0x12, 0xF2, 0xFF, 0xFF,
      0x8B, 0xCE, 0xE8, 0xEB, 0xF1, 0xFF, 0xFF};
  auto* hp = reinterpret_cast<uint8_t*>(hit);
  if (memcmp(hp, expect, sizeof(expect)) != 0) {
    nxlog("ares-surrender SKIPPED: byte mismatch @0x%08X", unsigned(hit));
    return;
  }
  auto* cave = reinterpret_cast<uint8_t*>(VirtualAlloc(nullptr, 64,
      MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
  if (!cave) { nxlog("ares-surrender allocation failed"); return; }
  auto* c = cave;
  *c++ = 0x9C; *c++ = 0x60; *c++ = 0x56; // pushfd; pushad; push esi (house)
  *c++ = 0xB8;
  { uint32_t address = reinterpret_cast<uint32_t>(&nx_ares_defeat); memcpy(c, &address, 4); c += 4; }
  *c++ = 0xFF; *c++ = 0xD0; // call eax
  *c++ = 0x83; *c++ = 0xC4; *c++ = 4; // cdecl argument cleanup
  *c++ = 0x61; *c++ = 0x9D; // popad; popfd
  *c++ = 0x68;
  { uint32_t safe = base + 0x255F5; memcpy(c, &safe, 4); c += 4; }
  *c++ = 0xC3; // return through the original Ares epilogue
  DWORD old = 0;
  if (!VirtualProtect(hp, 14, PAGE_EXECUTE_READWRITE, &old)) {
    VirtualFree(cave, 0, MEM_RELEASE); nxlog("ares-surrender protection failed"); return;
  }
  hp[0] = 0xE9;
  int32_t relative = reinterpret_cast<uintptr_t>(cave) - (hit + 5);
  memcpy(hp + 1, &relative, 4);
  memset(hp + 5, 0x90, 9);
  VirtualProtect(hp, 14, old, &old);
  FlushInstructionCache(GetCurrentProcess(), cave, c - cave);
  FlushInstructionCache(GetCurrentProcess(), hp, 14);
  nxlog("ares-surrender applied @0x%08X cave=%p (native elimination preserved; separate bot surrender)", unsigned(hit), cave);
}

// Ares.dll 加载时机不定 -> 每帧试一次, 就位后打一次(byte mismatch 也算"试过", 不重试防刷屏)。
static void nx_ensure_ares_patch() {
  static bool done = false;
  if (done) return;
  if (!GetModuleHandleA("Ares.dll")) return;   // 还没加载, 下帧再试
  done = true;
  nx_patch_ares_no_surrender();
}

// 禁 AI 绝望"火力甩卖 + 全军出击"(2026-06-26 用户: 生产建筑被打爆后不卖家/不强制冲锋, 行为不变)。
// gamemd HouseClass AI(0x4FD500) 状态机: [house+0x250]==4=绝望态 -> 卖光全部建筑(Fire_Sale 0x5013A0)
// + 全军强制Hunt(All_To_Hunt 0x501400)。三处守卫 `cmp 状态,4; jne 跳过`(state!=4 不甩卖)的 jne 改成 jmp,
// 让 state==4 也无条件跳过 -> 走原生 state!=4 路径(目标 0x4FD7C5/0x4FD907/0x4FDCFE 已字节验证为干净指令边界),
// 不卖楼不冲锋; 状态机其余逻辑/正常卖楼/正常单位/地图触发的 Fire_Sale 全不受影响。各改1字节(0x75->0xEB)。
// (多智能体调查 + 字节实测; Phobos 同址 hook 且原生支持 rules AIFireSale=no/AIAllToHunt=no, 三重印证。)
// gamemd 无 ASLR, 绝对 VA; nx_apply_patch 带原字节校验(不符 SKIP 不崩)。
static void nx_patch_no_firesale() {
  static const uint8_t e1[2] = {0x75, 0x15}; static const uint8_t p1[2] = {0xEB, 0x15};  // S1 主判 0x4FD7AE -> jmp 0x4FD7C5
  static const uint8_t e2[2] = {0x75, 0x10}; static const uint8_t p2[2] = {0xEB, 0x10};  // S2 迁移 0x4FD8F5 -> jmp 0x4FD907
  static const uint8_t e3[2] = {0x75, 0x17}; static const uint8_t p3[2] = {0xEB, 0x17};  // S3 状态处理 0x4FDCE5 -> jmp 0x4FDCFE
  nx_apply_patch(0x004FD7AE, e1, p1, 2, 2, "no-firesale-S1(mainjudge)");
  nx_apply_patch(0x004FD8F5, e2, p2, 2, 2, "no-firesale-S2(migrate)");
  nx_apply_patch(0x004FDCE5, e3, p3, 2, 2, "no-firesale-S3(statehandler)");
}

// ★★矿车靠泊"取消多余调头"补丁 —— 补丁点在 Ares.dll, 不是 gamemd (2026-07-02 反汇编坐实全链路):
// gamemd 原逻辑(case22)是"强制转正东(0x4000)才卸", 但 Ares(3.0p1)在 0x737430 挂 Syringe hook 把整段接管了:
//   Ares handler(Ares.dll+0x14F60): call Ares+0x45780 算出【动态朝向】(朝矿厂的正确方向, 非写死正东);
//     cmp 当前朝向==算出朝向 -> je +0x14F99 -> 返回 0x73771B(gamemd卸矿路径, 不转);
//     否则 Do_Turn(算出朝向) + 返回 0x73770C(继续等/转)。转弯就在这, 所以打在 gamemd 的补丁全是死代码。
// ★正解: 把 Ares handler 里那条 `je +0x14F99`(Ares+0x14F7E = 74 19)改成 `jmp`(EB 19)
//   -> Ares 永远走"跳过转弯"路径 -> 返回 0x73771B 直接卸 -> 矿车到位不再调头。卸矿不看朝向(0x73D450)矿照卸。
// Ares.dll 也在内存里(运行时重定位, 用 GetModuleHandle 取基址)、两机同版3.0p1、确定性 = MP安全。
// memcmp 校验 {74 19} 防 Ares 版本不符(不符=fail-safe不打, 回退原生)。★风险=卸矿动画朝向可能不对, 坏了INI设no回退。
static void nx_patch_dock_no_turn() {
  char buf[16] = {0};
  GetPrivateProfileStringA("HarvesterMicro", "EngineDockNoTurn", "no", buf, sizeof(buf), ".\\NexGen.ini");
  bool on = (buf[0] == 'y' || buf[0] == 'Y' || buf[0] == '1' || buf[0] == 't' || buf[0] == 'T');
  if (!on) { nxlog("dock-no-turn: INI EngineDockNoTurn!=yes -> 不打(用Ares原生动态朝向倒车)"); return; }
  HMODULE ares = GetModuleHandleA("Ares.dll");
  if (!ares) { nxlog("dock-no-turn: Ares.dll 未加载 -> 跳过"); return; }
  // ★同一个"转正东"有【两道闸】(DKT+SDT 追踪实锤): 只杀一道, 另一道每5帧重发 -> 看不出变化。
  //   闸1 @Ares+0x14F60 (hook 命令22"倒车进厂"): je +0x14F99 在 +0x14F7E {74 19}。
  //   闸2 @Ares+0x14F00 (hook gamemd 0x73DFxx = Mission_Unload 卸矿任务): 结构双胞胎——
  //        call Ares+0x45780 算朝向 -> cmp 当前朝向 -> je +0x14F42(对齐->返回0x73DFBD开卸)
  //        否则 call [ecx+4C] Do_Turn(朝向) 返回0x73DFB0 继续等(=卸矿翻转真凶, SDT ret2=+0x14F3A)。
  //   两道都 je->jmp = 永远"视为已对齐" -> 到位直接卸, 一次都不转。
  uintptr_t je1 = reinterpret_cast<uintptr_t>(ares) + 0x14F7E;
  static const uint8_t e1[2] = {0x74, 0x19};
  static const uint8_t p1[2] = {0xEB, 0x19};
  nx_apply_patch(je1, e1, p1, 2, 2, "dock-no-turn-1(cmd22 je->jmp @Ares+0x14F7E)");
  uintptr_t je2 = reinterpret_cast<uintptr_t>(ares) + 0x14F1E;
  static const uint8_t e2[2] = {0x74, 0x22};
  static const uint8_t p2[2] = {0xEB, 0x22};
  nx_apply_patch(je2, e2, p2, 2, 2, "dock-no-turn-2(unload je->jmp @Ares+0x14F1E)");
}

static void nexgen_init_once() {
  if (g_init_done) return;
  g_init_done = true;

  g_logfile = fopen("NexGen.log", "w");
  nxnet::init();
  nxlog("NexGen.dll v0.21 loaded (salvo-aware AI sale prediction + route-priority refinery queues)");
  // no-surrender 补丁打在 Ares.dll(可能尚未加载) -> 延迟到每帧 hook 里 nx_ensure_ares_patch() 就位才打。
  nx_patch_no_firesale();   // 禁 AI 绝望卖家+全军冲锋(gamemd, 已加载, 立刻打)
  nx_patch_dock_no_turn();  // 矿车靠泊取消多余调头(gamemd, INI EngineDockNoTurn 开关; 坏了设no回退)

  g_ret_stub = reinterpret_cast<uint8_t*>(
      VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE,
                   PAGE_EXECUTE_READWRITE));
  if (g_ret_stub) {
    g_ret_stub[0] = 0xC3;
    nxlog("ret stub at 0x%08X", (unsigned)(uintptr_t)g_ret_stub);
  } else {
    nxlog("FATAL: VirtualAlloc failed (err=%lu)", GetLastError());
  }

  g_hMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                              0, NX_MAPPED_BYTES, nxnet::multiplayer && !nxnet::host ? nullptr : "NexGenCommands");
  if (g_hMap) {
    g_shm = reinterpret_cast<NxSharedMem*>(
        MapViewOfFile(g_hMap, FILE_MAP_ALL_ACCESS, 0, 0, NX_MAPPED_BYTES));
  }
  if (g_shm) {
    memset(g_shm, 0, NX_MAPPED_BYTES);
    memcpy(g_shm->magic, "NX01", 4);
    g_shm->version = NX_PROTOCOL_VERSION;
    if (nxminerctl::initialize()) g_shm->capabilities |= 1 | (1u<<12); // miner escape handoff
    g_shm->capabilities |= 1u<<4; // explicit local-player tactical lease
    g_shm->capabilities |= 1u<<5; // controlled holds use the unit's current native cell
    g_shm->capabilities |= 1u<<13; // task Chronosphere carrier identity
    g_shm->capabilities |= 1u<<11; // checked escape from an occupied construction yard
    g_shm->capabilities |= 1u<<6; // GTGCAN pre-aim
    g_shm->capabilities |= 1u<<7; // aircraft ammunition
    g_shm->capabilities |= 1u<<8; // allied coordination
    nxlog("shared memory created (%zu bytes)", NX_MAPPED_BYTES);
  } else {
    nxlog("WARNING: shared memory creation failed (err=%lu)", GetLastError());
  }

  auto* arr = HouseClass::Array.get();
  if (arr) {
    nxlog("frame=%d houses=%d", static_cast<int>(Unsorted::CurrentFrame),
          arr->Count);
  }
}

// ═══════════════════════════════════════════════════════════════════════════
// 难度取自大厅原值。接管时替换原生难度的全家攻防倍率，不碰单位上的 AE。
// 收入只补 HarvestedCredits 增量。其他倍率在接管时一次写入。
struct NxDiff { double init_money, income, build_speed, discount, body_strength; };
static NxDiff g_diff[3];            // 索引 = AIDifficulty 枚举值 (0冷酷 1中等 2简单)
static bool   g_diff_loaded = false;
// The YR damage path divides by Techno armor (including AE) and country
// category armor, but skips HouseClass::ArmorMultiplier. Keep the house
// field for predictors. Only active seats need one extra multiply at impact.
static double g_incoming_scale[24] = {};
static bool g_body_defense = false;
static int    g_last_harvest[64] = {0};   // 索引=ArrayIndex: 上次见的累计采矿额(收入倍率补差用)
static double g_income_mult[64]  = {0};   // 索引=ArrayIndex: 该家收入倍率(disable时登记; 0=未登记跳过)

// ★HouseClass::GiveMoney(int) @0x4F9950 —— 【不能用 YRpp 的 hc->GiveMoney】(内部 JMP_THIS 是 MSVC 专用,
//   MinGW 下必崩; CLAUDE.md 铁律)。走显式 __thiscall 函数指针, 同 game_TargetCtor/game_EventExecute 思路。
typedef void (__thiscall *GiveMoneyFn)(void* house, int amount);
static const GiveMoneyFn game_GiveMoney = reinterpret_cast<GiveMoneyFn>(0x004F9950);

static void nx_diff_load() {
  if (g_diff_loaded) return;
  g_diff_loaded = true;
  std::ifstream file(".\\NexGen.ini", std::ios::binary);
  const auto ini = nxini::decode(std::string(std::istreambuf_iterator<char>(file), {}));
  const char* tiers[] = {"Hard", "Normal", "Easy"};
  for (int i = 0; i < 3; ++i) {
    const std::string prefix = std::string(tiers[i]) + "_";
    auto multiplier = [&](const char* field) {
      const auto text = nxini::value(ini, "Difficulty", (prefix + field).c_str(), "1");
      char* end = nullptr;
      const double n = std::strtod(text.c_str(), &end);
      return end != text.c_str() && end == text.c_str() + text.size() && std::isfinite(n) ? n : 1.0;
    };
    auto& d = g_diff[i];
    d.init_money = multiplier("InitMoney");
    d.income = multiplier("Income");
    d.build_speed = multiplier("BuildSpeed");
    d.discount = multiplier("Discount");
    const auto strength = multiplier("BodyStrength");
    d.body_strength = strength > 0.0 && std::isfinite(1.0 / strength) ? strength : 1.0;  // 受伤除以防御倍率
  }
  nxlog("难度倍率载入: 冷酷[钱x%.2f 收x%.2f 造x%.2f 折x%.2f] 中等[钱x%.2f 收x%.2f 造x%.2f 折x%.2f] 简单[钱x%.2f 收x%.2f 造x%.2f 折x%.2f]",
        g_diff[0].init_money, g_diff[0].income, g_diff[0].build_speed, g_diff[0].discount,
        g_diff[1].init_money, g_diff[1].income, g_diff[1].build_speed, g_diff[1].discount,
        g_diff[2].init_money, g_diff[2].income, g_diff[2].build_speed, g_diff[2].discount);
}

// 每帧: 按收入倍率给受控 AI 家补采矿差额 (HarvestedCredits 增量 × (倍率-1))。
static void nx_diff_income() {
  if (!g_ai_disabled) return;
  auto* arr = HouseClass::Array.get();
  if (!arr) return;
  for (int i = 0; i < arr->Count; i++) {
    auto* hc = arr->Items[i];
    if (!hc || hc == HouseClass::CurrentPlayer) continue;
    if (hc->IsHumanPlayer || hc->Defeated) continue;
    if (!hc->Type || !hc->Type->Multiplay) continue;
    int aidx = hc->ArrayIndex;
    if (aidx < 0 || aidx >= 64) continue;
    int cur = hc->HarvestedCredits;
    int delta = cur - g_last_harvest[aidx];
    g_last_harvest[aidx] = cur;
    double m = g_income_mult[aidx];
    if (delta > 0 && m > 0.0 && m != 1.0)
      game_GiveMoney(hc, static_cast<int>(delta * (m - 1.0)));
  }
}

namespace nxsellctl { inline bool ai(HouseClass*); }
static void nx_close_ai_switches(HouseClass* h, const char* reason) {
  if (!nxsellctl::ai(h)) return;
  if (!h->IQLevel && !h->IQLevel2 && !h->AutocreateAllowed &&
      !h->AITriggersActive && !h->AutoBaseBuilding) return;
  if (reason) nxlog("NXOWN switches f=%d h=%d at=%s iq=%d iq2=%d auto=%d triggers=%d base=%d",
     int(Unsorted::CurrentFrame), h->ArrayIndex, reason, h->IQLevel, h->IQLevel2,
     int(h->AutocreateAllowed),int(h->AITriggersActive),int(h->AutoBaseBuilding));
  h->IQLevel = 0;
  h->IQLevel2 = 0;
  h->AutocreateAllowed = false;
  h->AITriggersActive = false;
  h->AutoBaseBuilding = false;
}

static void disable_ai_houses() {
  if (g_ai_disabled) return;
  g_ai_disabled = true;
  if (g_initial_miner_blocks && nxminerctl::tracePaths)
      nxlog("NXOWN initial-harvest-blocked count=%u",g_initial_miner_blocks);
  nx_diff_load();

  auto* arr = HouseClass::Array.get();
  if (!arr) return;

  int cf = static_cast<int>(Unsorted::CurrentFrame);
  for (int i = 0; i < arr->Count; i++) {
    auto* hc = arr->Items[i];
    if (!hc || hc == HouseClass::CurrentPlayer) continue;
    if (hc->IsHumanPlayer || hc->Defeated) continue;
    if (!hc->Type || !hc->Type->Multiplay) continue;

    if (!nxsellctl::ai(hc)) continue;
    nx_close_ai_switches(hc, nullptr);

    // ── 难度倍率 (NexGen.ini [Difficulty], 按该家【大厅难度】; 默认全1.0=跟人类一样无优势) ──
    // 先取大厅难度，归一化原生难度后按该档赋值。BodyStrength 不影响装填和移动。
    // (不动 IsHumanPlayer: 试过, 会让 PRODUCE 返回 NX_ERROR; 真凶是 spawner 把事件house盖回current_player。)
    int di = static_cast<int>(hc->AIDifficulty);
    if (di < 0 || di > 2) di = 1;                  // 越界兜底=中等
    nxtoy::registerHouse(hc, di);
    nxdisguise::registerHouse(hc, di);
    static const char* const techKeys[]={"Hard_IgnoreTechTree","Normal_IgnoreTechTree","Easy_IgnoreTechTree"};
    static const char* const legacyKeys[]={"困难_无视科技树","中等_无视科技树","简单_无视科技树"};
    auto tech=nxini::lower(nxini::read("Difficulty",techKeys[di],"<absent>"));
    const bool legacy=tech=="<absent>";
    if(legacy)tech=nxini::lower(nxini::read("Difficulty",legacyKeys[di],"no"));
    nxlog("NTECH config h=%d key=%s value=%s",hc->ArrayIndex,legacy?legacyKeys[di]:techKeys[di],tech.c_str());
    if((tech=="yes" || tech=="true" || tech=="1") && hc->ArrayIndex>=0 && hc->ArrayIndex<24)
        nx_all_tech|=1u<<hc->ArrayIndex;
    if(g_shm){g_shm->all_tech=nx_all_tech;g_shm->capabilities|=1u<<9;}
    nxlog("NTECH h=%d tier=%d open=%d",hc->ArrayIndex,di,int(nx_allows_tech(hc)));
    const NxDiff& D = g_diff[di];
    if(D.discount==0.0 && hc->ArrayIndex>=0 && hc->ArrayIndex<24)
        nx_free_orders|=1u<<hc->ArrayIndex;
    hc->AIDifficulty          = static_cast<AIDifficulty>(1); // Normal (掐引擎自带加成)
    // The engine truncates weapon damage in extended precision. For a
    // fractional scale use the upper adjacent double to keep e.g. 140 * 0.7
    // from becoming 97 instead of 98. Do not perturb the neutral multiplier.
    hc->FirepowerMultiplier   = D.body_strength == 1.0 ? 1.0 :
        std::nextafter(D.body_strength, (std::numeric_limits<double>::max)());
    hc->GroundspeedMultiplier = 1.0;
    hc->AirspeedMultiplier    = 1.0;
    hc->ArmorMultiplier       = D.body_strength;
    if (D.body_strength != 1.0 && static_cast<unsigned>(hc->ArrayIndex) < 24) {
        g_incoming_scale[hc->ArrayIndex] = 1.0 / D.body_strength;
        g_body_defense = true;
    }
    hc->ROFMultiplier         = 1.0;
    hc->CostMultiplier        = D.discount;        // 打折 (1.0原价 / 0.5半价 / 0免费)
    hc->BuildTimeMultiplier   = (D.build_speed > 0.01) ? (1.0 / D.build_speed) : 1.0;  // 速度->时间(倒数)
    hc->RepairDelay           = 0.02;
    hc->BuildDelay            = 0.03;
    // A fresh multiplayer house has already received the stock MultiplayerAICM
    // bonus before this frame-zero takeover (Hard: 10000 -> 50000). Changing
    // AIDifficulty cannot undo that payment. StartingCredits retains this
    // house's actual starting allocation; apply only our configured multiplier
    // to it, once, before production. Never reset a resumed game's earned cash.
    if (cf == 0 && hc->StartingCredits >= 0) {
      const int before = hc->Balance;
      const int target = static_cast<int>(hc->StartingCredits * D.init_money);
      if (target != before) game_GiveMoney(hc, target - before);
      nxlog("NCASH initial f=%d h=%d tier=%d allocated=%d before=%d mult=%.3f after=%d",
            cf, hc->ArrayIndex, di, hc->StartingCredits, before, D.init_money, hc->Balance);
    } else {
      nxlog("NCASH initial skipped f=%d h=%d balance=%d (not a fresh allocation)",
            cf, hc->ArrayIndex, hc->Balance);
    }
    // 收入倍率登记: 记下当前累计采矿额 + 该家倍率, 之后每帧 nx_diff_income 补差。
    int aidx = hc->ArrayIndex;
    if (aidx >= 0 && aidx < 64) { g_last_harvest[aidx] = hc->HarvestedCredits; g_income_mult[aidx] = D.income; }

    nxlog("AI难度套用: %s(idx=%d) 大厅难度=%d(0冷酷1中等2简单) -> 钱x%.2f 收x%.2f 造x%.2f 折x%.2f BodyStrength=%.9g @frame%d",
          hc->Type->Name, hc->ArrayIndex, di, D.init_money, D.income, D.build_speed, D.discount, D.body_strength, cf);
  }

  if (g_shm) g_shm->nexgen_ready = 1;
  nxlog("ready — AI blocked, command channel open");
}

// Keep the engine's automatic team and base triggers off. Explicit orders
// for infantry, aircraft and vehicles still use their normal factories.
static void suppress_ai_units() {
  auto* arr = HouseClass::Array.get();
  if (!arr) return;
  for (int i = 0; i < arr->Count; ++i)
    nx_close_ai_switches(arr->Items[i], "frame");
}

// ── 临时诊断: 事件嗅探器 (抓"真人点击"的原生 MegaMission 编码当 ground truth) ──
// 每帧扫 EventClass::OutList 新入队的事件, MegaMission 的 whom/mission/target/dest/follow
// 原样打进 NexGen.log。事件在不限速下只活几帧, Python 采样抓不住; C++ 每帧必中。
// 拿到编码修好 NX_MISSION ENTER (用户要"满载点矿厂直进卸矿位") 后把 NX_EVENT_SNIFF 关成 0。
#define NX_EVENT_SNIFF 0   // 2026-07-02 已抓到原生 Enter 编码(target空/dest=矿厂对象r52), 关掉; 再要诊断改1重编
#if NX_EVENT_SNIFF
static void nx_sniff_events() {
  auto& OL = EventClass::OutList.get();
  static int last_tail = -1;
  if (last_tail < 0) last_tail = OL.Tail;
  int guard = 0;
  while (last_tail != OL.Tail && guard++ < 128) {
    EventClass& E = OL.List[last_tail];
    if (static_cast<int>(E.Type) == 4) {   // EventType::MegaMission
      auto& M = E.Data.MegaMission;
      if (static_cast<int>(M.Mission) == 2) { last_tail = (last_tail + 1) & 127; continue; }  // 略过Move(AI自走噪声), 只留Enter/Harvest等
      nxlog("SNIFF MM house=%d whom=(%d,r%d) mission=%d target=(%d,r%d) dest=(%d,r%d) follow=(%d,r%d) plan=%d",
            (int)E.HouseIndex, M.Whom.m_ID, (int)M.Whom.m_RTTI, (int)M.Mission,
            M.Target.m_ID, (int)M.Target.m_RTTI,
            M.Destination.m_ID, (int)M.Destination.m_RTTI,
            M.Follow.m_ID, (int)M.Follow.m_RTTI, (int)M.IsPlanningEvent);
    } else if (static_cast<int>(E.Type) == 5) {   // MegaMission_F
      auto& M = E.Data.MegaMission_F;
      nxlog("SNIFF MMF house=%d whom=(%d,r%d) mission=%d target=(%d,r%d) dest=(%d,r%d)",
            (int)E.HouseIndex, M.Whom.m_ID, (int)M.Whom.m_RTTI, (int)M.Mission,
            M.Target.m_ID, (int)M.Target.m_RTTI,
            M.Destination.m_ID, (int)M.Destination.m_RTTI);
    }
    last_tail = (last_tail + 1) & 127;
  }
}
#endif

#include "miner_dock_trace.hpp"
static bool nx_super_emergency(BuildingClass* building);
#include "sell_controller.hpp"

// Sample the actual building and its occupants, including attacks that
// finish between two Python turns. Limit observations to AI combat buildings.
namespace nxidle {
struct State { DWORD owner=0; int hp=0; int last=-1000; int seen=-1; };
static std::map<DWORD,State> history;
static int sampled=-1;
inline void observe() {
  const int now=int(Unsorted::CurrentFrame);
  if(now==sampled)return;
  if(now<sampled)history.clear();
  sampled=now;
  auto* a=BuildingClass::Array.get();
  for(int i=0;a && i<a->Count;++i) {
    auto* b=a->Items[i];
    if(!b || !b->Type || int(b->Type->BuildCat)!=5 || !nxsellctl::placed(b))continue;
    auto& s=history[b->UniqueID];
    if(s.owner!=b->Owner->UniqueID || s.seen<now-1)s={b->Owner->UniqueID,b->Health,now,now};
    if(b->Health<s.hp)s.last=now;
    s.seen=now;s.hp=b->Health;
    auto fired=[&](TechnoClass* u) {
      if(!u)return;
      const int f=u->unknown_int_120;
      if(f>0 && f<=now)s.last=std::max(s.last,f);
      if(u->Target || u->CurrentMission==Mission::Attack || u->QueuedMission==Mission::Attack)s.last=now;
    };
    fired(b);fired(b->BunkerLinkedItem);
    for(int j=0;b->Occupants.Items && j<b->Occupants.Count;++j)fired(b->Occupants.Items[j]);
  }
  if(!(now%256))for(auto it=history.begin();it!=history.end();)
    it=it->second.seen!=now ? history.erase(it) : std::next(it);
}
// A queue can stall with a few credits left. OnHold can persist until the
// next payment, so also check current spendable funds (including ore).
inline bool blocked(HouseClass* h,int funds) {
  if(funds<=0)return true;
  auto* a=FactoryClass::Array.get();
  for(int i=0;a && i<a->Count;++i) {
    auto* f=a->Items[i];
    if(!f || f->Owner!=h || !f->Object || !f->OnHold || f->IsSuspended)continue;
    const int left=54-f->Production.Value;
    if(left>0 && f->Balance/left>funds)return true;
  }
  return false;
}
}
static bool nx_idle_sale(BuildingClass* b,HouseClass* h,const NxCmdSlot* slot) {
  if(!nxsellctl::candidate(b) || b->UniqueID!=DWORD(slot->coord_x) || b->Owner!=h ||
     int(b->Type->BuildCat)!=5 || b->Target || b->CurrentMission==Mission::Attack ||
     b->Health<slot->coord_y || b->QueuedMission==Mission::Attack)return false;
  const auto it=nxidle::history.find(b->UniqueID);
  const int now=int(Unsorted::CurrentFrame);
  if(it==nxidle::history.end() || it->second.owner!=h->UniqueID ||
     now-it->second.last<90 || (b->unknown_int_120>0 && now-b->unknown_int_120<90))return false;
  using Available=int (__stdcall*)(const void*);
  const int funds=reinterpret_cast<Available>(0x4F6990U)(reinterpret_cast<unsigned char*>(h)+0x24U);
  if(!nxidle::blocked(h,funds))return false;
  nxlog("NIDLE f=%d h=%d type=%s id=%u last=%d funds=%d",now,h->ArrayIndex,b->Type->ID,unsigned(b->UniqueID),it->second.last,funds);
  return true;
}

static bool nx_redundant_pair(BuildingClass* b,HouseClass* owner,const NxCmdSlot* slot) {
  auto* keep=nxnet::findId(BuildingClass::Array.get(),uint32_t(slot->coord_y));
  if (!keep || keep==b || keep->Owner!=owner || b->UniqueID!=uint32_t(slot->coord_x))return false;
  auto ready=[](BuildingClass* t){
    return nxsellctl::candidate(t) && t->Type->Refinery && !nxroles::is(t->Type->ID,"YAREFN");
  };
  if (!ready(b) || !ready(keep) || nxminerctl::occupiedRefinery(b))return false;
  nxlog("NREF f=%d h=%d sell=%u keep=%u",int(Unsorted::CurrentFrame),owner->ArrayIndex,
        unsigned(b->UniqueID),unsigned(keep->UniqueID));
  return true;
}
#include "repair_controller.hpp"
#include "primary_factory_controller.hpp"
#include "production_clones.hpp"
#include "cheat_damage.hpp"
#include "disguise_detection.hpp"
namespace nxdialogue { inline void noteSurrender(int seat,int frame) noexcept; }
#include "surrender_controller.hpp"
static bool nx_tactical_managed(HouseClass* house) {
  return nxsurrender::managed(house) || nx_player_tactical_active(house);
}
// Orders already in flight can arrive after a gas hit. While the engine
// owns this actor, detach only our leases. Never issue a stop or clear its
// current target. Do not infer berserk from Hunt, which has other sources.
static bool nx_gas_owned(TechnoClass* u) {
    if (!u || !(u->Berzerk || u->BerzerkDurationLeft ||
        (nxprimary::kind(u)==AbstractType::Infantry && static_cast<InfantryClass*>(u)->PermanentBerzerk)))
        return false;
    HouseClass* h=u->Owner;
    return nxsurrender::managed(h) && (!nxnet::multiplayer || nxnet::managed(h->ArrayIndex));
}
#include "maneuver_focus.hpp"
#include "run_fire.hpp"
#include "coordination.hpp"
#include "dialogue_engine.hpp"
#include "maneuver_sentry.hpp"
#include <LocomotionClass.h>
// Nonzero NX_DEPLOY operations are requests for a particular infantry
// stance. Validate against the game thread's state before emitting event 9.
// The old zero operation remains a plain vehicle/yard or legacy toggle.
static bool nx_resolve_posture(TechnoClass* unit,NxCmdSlot* slot) {
    if((slot->rtti_id!=1 && slot->rtti_id!=2) || !slot->heap_id ||
       nxprimary::kind(unit)!=AbstractType::Infantry || !nx_tactical_managed(unit->Owner) ||
       nx_magnetic_motion(unit)) {
        slot->result=-14;slot->status=NX_ERROR;return true;
    }
    const auto seq=static_cast<InfantryClass*>(unit)->SequenceAnim;
    const bool target=slot->rtti_id==1;
    const bool deployed=seq==Sequence::Deployed || seq==Sequence::DeployedIdle || seq==Sequence::DeployedFire;
    const bool changing=seq==Sequence::Deploy || seq==Sequence::Undeploy;
    if(!changing && deployed!=target) {
        // A network order may reach a different cell than the snapshot.
        // Don't brake a walking soldier on his own building. The game
        // would immediately force him to scatter. Leave the walk intact.
        auto* u=static_cast<InfantryClass*>(unit);
        if(target && !u->OnBridge && nxsurrender::managed(u->Owner) &&
           (u->CurrentMission==Mission::Move || u->Destination)) {
            const auto* cell=MapClass::Instance->TryGetCellAt(
                CellStruct{short(u->Location.X/256),short(u->Location.Y/256)});
            // YRpp's inline JMP_THIS shim unwinds the caller under GCC.
            // Use an ordinary typed call, like the other engine queries.
            using AtCell=BuildingClass*(__thiscall*)(const CellClass*);
            auto* building=cell ? reinterpret_cast<AtCell>(0x47C520)(cell) : nullptr;
            if(building && building->Owner==u->Owner && building->IsAlive &&
               building->IsOnMap && !building->InLimbo && building->Health>0) {
                slot->result=-15;slot->status=NX_ERROR;
                if(nxminerctl::tracePaths)
                    nxlog("NXOWN posture-crossing f=%d h=%d uid=%u building=%u",
                          int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,u->UniqueID,building->UniqueID);
                return true;
            }
        }
        return false;
    }
    const bool ok=!changing || (seq==Sequence::Deploy)==target;
    slot->status=ok ? NX_OK : NX_ERROR;
    slot->result=ok ? 0 : -14;
    if(nxminerctl::tracePaths)
        nxlog("NXOWN posture f=%d h=%d uid=%u request=%d sequence=%d satisfied=%d",
              int(Unsorted::CurrentFrame),unit->Owner->ArrayIndex,unit->UniqueID,
              slot->rtti_id,int(seq),int(ok));
    return true;
}
// Braking Walk at the edge of a tile can leave a deployed GI beyond
// the crush check even when the tank crosses the middle of that tile.
// Keep walking into the normal infantry area. Never relocate the soldier
// or change the tank, a player's commands, or the engine's crush rules.
struct NxWalkWait { unsigned id,ptr; int house,frame; };
static std::vector<NxWalkWait> nx_walk_waits;
static void nx_cancel_walk_wait(unsigned id) {
    auto& v=nx_walk_waits;
    v.erase(std::remove_if(v.begin(),v.end(),[id](const NxWalkWait& w){return w.id==id;}),v.end());
}
static bool nx_walk_edge(const TechnoClass* unit) {
    const int x=(unit->Location.X&255)-128,y=(unit->Location.Y&255)-128;
    // Stock corner subpositions are (+/-64, +/-64) around the centre.
    return x*x+y*y>96*96;
}
static bool nx_wait_for_walk(TechnoClass* unit,NxCmdSlot* slot) {
    auto* u=static_cast<InfantryClass*>(unit); // validated by nx_resolve_posture
    if(!nxsurrender::managed(u->Owner) || !u->Type || !u->Type->Deployer ||
       !u->Type->Crushable || u->Uncrushable || !u->Type->DeployedCrushable ||
       nxmaneuver::cycles.count(u->UniqueID) ||
       !IsEqualGUID(u->Type->Locomotor,LocomotionClass::CLSIDs::Walk.get()))return false;
    if(!nx_walk_edge(u)) {nx_cancel_walk_wait(u->UniqueID);return false;}
    auto* walk=u->Locomotor.operator->();
    if(!walk || !walk->Is_Moving())return false;
    const auto id=unsigned(u->UniqueID);
    for(const auto& w:nx_walk_waits)if(w.id==id){
        slot->status=NX_OK;slot->result=0;return true;
    }
    nx_walk_waits.push_back({id,unsigned(u),u->Owner->ArrayIndex,int(Unsorted::CurrentFrame)});
    slot->status=NX_OK;slot->result=0;
    return true;
}
static void nx_finish_walk_waits() {
    if(nx_walk_waits.empty())return;
    const int now=int(Unsorted::CurrentFrame);
    // Order by arrival, never by a process-local address. Recheck identity,
    // ownership, posture, destination building and native eligibility at use.
    for(size_t i=0;i<nx_walk_waits.size();) {
        const auto w=nx_walk_waits[i];
        auto* u=nx_live_techno(w.ptr);
        const bool valid=now>=w.frame && now-w.frame<=45 && u && u->UniqueID==w.id &&
            u->Owner && u->Owner->ArrayIndex==w.house && nxsurrender::managed(u->Owner) &&
            u->IsAlive && u->IsOnMap && !u->InLimbo && u->Health>0 &&
            nxprimary::kind(u)==AbstractType::Infantry && !nx_magnetic_motion(u) &&
            !nx_gas_owned(u) && !nxmaneuver::cycles.count(w.id) &&
            (!nxnet::multiplayer || nxnet::managed(w.house));
        if(valid && nx_walk_edge(u)){++i;continue;}
        nx_walk_waits.erase(nx_walk_waits.begin()+i);
        if(!valid)continue;
        NxCmdSlot q{};q.cmd=NX_DEPLOY;q.house_index=w.house;q.heap_id=int(w.id);
        q.object_ptr=w.ptr;q.rtti_id=1;
        handle_deploy(&q);
    }
}
// A moving infantryman can enter the Deploy animation while still walking
// the previous Attack's last step. On arrival Walk replaces the deployed
// sequence, leaving him upright. Only a validated, explicit computer order
// supersedes that step. Never alter a transport, a radiation cycle, or a
// unit already standing up / deploying.
static void nx_prepare_walk_deployment(TechnoClass* unit) {
    auto* h=unit->Owner;
    if(!nxsurrender::managed(h) || !h->Type->Multiplay || h->ArrayIndex<=0 || h->ArrayIndex>=24 ||
       h->IsLoser || h->IsWinner || (nxnet::multiplayer && !nxnet::managed(h->ArrayIndex)) ||
       unit->Berzerk || unit->BerzerkDurationLeft ||
       nx_magnetic_motion(unit) || nxprimary::kind(unit)!=AbstractType::Infantry)return;
    auto* u=static_cast<InfantryClass*>(unit);
    if(u->PermanentBerzerk || !u->Type || !u->Type->Deployer ||
       nxmaneuver::cycles.count(u->UniqueID) ||
       !IsEqualGUID(u->Type->Locomotor,LocomotionClass::CLSIDs::Walk.get()))return;
    if(u->SequenceAnim==Sequence::Deploy || u->SequenceAnim==Sequence::Undeploy)return;
    nx_sentry_release(u);
    if(u->SequenceAnim==Sequence::Deployed || u->SequenceAnim==Sequence::DeployedFire ||
       u->SequenceAnim==Sequence::DeployedIdle)return;
    auto* walk=u->Locomotor.operator->();
    if(!walk || !walk->Is_Moving() || !nxsentry::install(u))return;
    nxsentry::State stop{};
    if(nxminerctl::tracePaths)
        nxlog("NXOWN deploy-brake f=%d h=%d uid=%u mission=%d pos=%d,%d",
              int(Unsorted::CurrentFrame),h->ArrayIndex,u->UniqueID,int(u->CurrentMission),u->Location.X,u->Location.Y);
    nxsentry::stop(u,stop);
}
#include "mind_control_tasks.hpp"
#include "maneuver_control.hpp"
static bool nx_rule_aim(TechnoClass* unit,TechnoClass* target,HouseClass* owner) {
    if (!nxsurrender::managed(owner) || !unit || unit->Owner!=owner ||
        unit->Berzerk || unit->BerzerkDurationLeft) return false;
    const auto* state=nxcontrol::active(unit);
    if (state && state->mode==nxcontrol::Mode::Waiting) {
        // Arrival and the following aim may be executed in the same event
        // batch. Only replace the opportunity target, never begin a chase.
        if (state->command || state->approachShot || state->braking || state->destination ||
            !nxrunfire::capable(unit) || static_cast<FootClass*>(unit)->Destination ||
            (unit->QueuedMission!=Mission::None && unit->QueuedMission!=Mission::Guard) ||
            (unit->CurrentMission!=Mission::Sleep && unit->CurrentMission!=Mission::Guard &&
             unit->CurrentMission!=Mission::Attack && unit->CurrentMission!=Mission::Area_Guard) ||
            !nxcontrol::opportunity(unit,target) || nxcontrol::hostileRepair(unit,target))return false;
        auto& locks=nxrunfire::locks;
        const auto it=locks.find(unit->UniqueID);
        const bool had=it!=locks.end();
        const auto saved=had ? it->second : nxrunfire::Lock{};
        locks[unit->UniqueID]={unit,target,owner,unit->UniqueID,target->UniqueID,true};
        if(unit->Target!=target)nxrunfire::setTarget(unit,target);
        if(unit->Target!=target){
            if(had)locks[unit->UniqueID]=saved;
            else locks.erase(unit->UniqueID);
            return false;
        }
        if(nxnet::traceOrders || nxminerctl::tracePaths)
            nxlog("NXOWN arrived-aim f=%d h=%d uid=%u target=%u mission=%d",
                  int(Unsorted::CurrentFrame),owner->ArrayIndex,unit->UniqueID,target->UniqueID,
                  int(unit->CurrentMission));
        return true;
    }
    if (state && state->mode!=nxcontrol::Mode::Move) return false;
    return nxrunfire::assign(unit,target,owner,true);
}
// A target-only order overtook its own route in lockstep. The native
// move path normally clears an earlier aim. Preserve only the existing
// rule-owned lock, never resurrect an expired target or a player order.
// The ordinary run-fire tick immediately following the network tick
// validates visibility, weapon, target, owner and mission before firing.
static void nx_dispatch_keeping_aim(NxCmdSlot* s,uint32_t aim) {
    const auto it=nxrunfire::locks.find(unsigned(s->heap_id));
    if(it==nxrunfire::locks.end() || !it->second.ruleAim || it->second.targetID!=aim ||
       unsigned(it->second.unit)!=s->object_ptr) {nx_dispatch(s);return;}
    const auto lock=it->second;
    nx_dispatch(s);
    if(s->status!=NX_OK)return;
    auto* u=nx_live_techno(s->object_ptr);
    auto* t=nx_live_techno(unsigned(lock.target));
    if(u && u==lock.unit && u->UniqueID==lock.unitID && u->Owner==lock.owner &&
       t && t==lock.target && t->UniqueID==aim && !nx_gas_owned(u) && !u->Berzerk &&
       !u->BerzerkDurationLeft && nxprimary::enemy(t,lock.owner) &&
       nxrunfire::capable(u) && static_cast<FootClass*>(u)->Destination &&
       (u->CurrentMission==Mission::Move || u->QueuedMission==Mission::Move)) {
        nxrunfire::locks[u->UniqueID]=lock;
        if(nxnet::traceOrders)nxlog("NXMP retained-aim f=%d h=%d uid=%u target=%u",
            int(Unsorted::CurrentFrame),s->house_index,unsigned(u->UniqueID),aim);
    }
}
#include "slave_miner.hpp"
#include "superweapon_controller.hpp"
#include "magnetron_drop.hpp"

static bool nx_can_restart_ore(UnitClass* u) {
  auto* h = u->Owner;
  return h && !h->IsHumanPlayer && nxsurrender::managed(h) &&
      (!nxnet::multiplayer || nxnet::managed(h->ArrayIndex)) &&
      !nxcontrol::active(u) && !nxmagnet::holding(u);
}

static bool nx_deso_miner_order(TechnoClass* unit) {
  if (!unit || unit->Owner == HouseClass::CurrentPlayer) return false;
  auto* state = nxcontrol::active(unit);
  if (!state || state->mode != nxcontrol::Mode::Attack) return false;
  auto* target = nxcontrol::objective(*state);
  // As in nx_control_command, check the concrete class before reading Type.
  // The SDK's virtual GetTechnoType entry differs from the game's (see the
  // factory command above). A stale target or a missing type gives up focus.
  if (!target || nxprimary::kind(unit) != AbstractType::Unit ||
      nxprimary::kind(target) != AbstractType::Infantry) return false;
  const auto* vehicle = static_cast<UnitClass*>(unit)->Type;
  const auto* soldier = static_cast<InfantryClass*>(target)->Type;
  if (!vehicle || !soldier || !nxroles::is(vehicle->ID,"HARV") ||
      _stricmp(soldier->ID, "DESO")) return false;
  const double dx=double(unit->Location.X)-target->Location.X;
  const double dy=double(unit->Location.Y)-target->Location.Y;
  return dx*dx+dy*dy <= 6.0*256*6.0*256;
}

// ═══════════════════════════════════════════════════════════════════════════
// Hooks
// ═══════════════════════════════════════════════════════════════════════════

static void nx_publish_flights() {
  if (!g_shm || (nxnet::multiplayer && !nxnet::host)) return;
  auto* flights = reinterpret_cast<NxFlightTable*>(g_shm + 1);
  auto* aircraft = AircraftClass::Array.get();
  InterlockedIncrement(&flights->sequence);
  flights->frame=static_cast<uint32_t>(Unsorted::CurrentFrame);
  uint32_t n=0;
  if (aircraft && aircraft->Items) {
    for(int i=0; i<aircraft->Count && n<256; ++i) {
      auto* u=aircraft->Items[i];
      if (!u || !u->Type || u->Type->Spawned || u->InLimbo || !u->IsOnMap ||
          u->Health<=0 || !u->Owner || u->Type->Ammo<0) continue;
      flights->rows[n++]={reinterpret_cast<uint32_t>(u),static_cast<uint32_t>(u->UniqueID),
                          reinterpret_cast<uint32_t>(u->Owner),u->Ammo};
    }
  }
  flights->count=n;
  InterlockedIncrement(&flights->sequence);
}

// A passive Neutral house has no base plan. A captured MCV assigned
// Hunt on release can automatically unpack into a yard and crash the
// game. Map placements may arrive with Hunt already active, so inspect
// the live mission instead of relying on a new command being queued.
static void nx_guard_neutral_yards() {
  auto* units=UnitClass::Array.get();
  if (!units) return;
  for (int i=0;i<units->Count;++i) {
    auto* u=units->Items[i];
    if (!u || u->CurrentMission!=Mission::Hunt || !u->Type || !u->Type->DeploysInto ||
        !u->Type->DeploysInto->ConstructionYard || u->InLimbo || !u->IsAlive ||
        u->Health<=0 || !u->IsOnMap || u->Transporter) continue;
    auto* h=u->Owner;
    if (!h || !h->Type || !h->Type->MultiplayPassive || h->IsHumanPlayer ||
        std::strcmp(h->Type->ID,"Neutral")!=0) continue;
    // Cancel the automatic deployment only. Keep the vehicle on the map
    // and leave explicit missions and playable owners alone.
    u->IsDeploying=false;
    nxcontrol::force(u,Mission::Sleep);
    nxlog("NXMCV neutral-hunt-rest f=%d h=%d uid=%u",
          int(Unsorted::CurrentFrame),h->ArrayIndex,unsigned(u->UniqueID));
  }
}

// Verified free Syringe site in the ordinary simulation loop, after its exit
// checks and before ++CurrentFrame: 8B 15 84 ED A8 00 (mov edx,[CurrentFrame]).
// House construction AI runs only every eight frames; a sale deadline must be
// observed every simulation frame. Returning zero replays the original load.
DEFINE_HOOK(0x55DE73, NexGen_SellTick, 0x6) {
  (void)R;
  // Pure PvP never visits the AI hooks. Initialize after spawning the local house.
  if (!g_init_done && HouseClass::CurrentPlayer.get()) nexgen_init_once();
  nxprofile::FrameScope profile(static_cast<int>(Unsorted::CurrentFrame));
  nxcheat::initialize();
  nxnet::tick();
  nx_publish_flights();
  nxcoord::tick();
  if(g_ai_disabled && nxminerctl::active)nxminerctl::transitTick();
  nx_prune_conyard_packs();
  profile.next();
  nxrunfire::tick();
  nxmagnet::tick();
  nxcaptive::checkAdmissions();
  nx_guard_neutral_yards();
  profile.next();
  nxcontrol::tick();
  profile.next();
  nx_finish_walk_waits();
  nxsentry::tick();
  profile.next();
  nxmaneuver::tick();
  profile.next();
  if (g_ai_disabled) {
    // Scripted changes can occur between the eight-frame base updates.
    suppress_ai_units();
    nxsuper::tick();
    profile.next();
    nxidle::observe();
    nxsellctl::tick(); // Selling/packing must win over repair.
    profile.next();
    nxrepairctl::tick();
    profile.next();
    nxprimary::tick();
    profile.next();
    nxtoy::tick();
    profile.next();
    nxdisguise::tick();
    profile.next();
    nxsurrender::tick();
    profile.next();
  }
  // The house callback drains the complete ring every eighth frame. Spread
  // controller renewals across intervening frames, keeping FIFO and the old
  // phase for every other command. This hook runs after the controllers.
  if (g_ai_disabled && (static_cast<unsigned>(Unsorted::CurrentFrame)&7u)!=0)
    process_commands(true);
  nxdialogue::tick();
  return 0U;
}

// Independent native sites immediately before Phobos's redeploy decisions.
// Syringe runs the first nonzero hook at a shared site, so a later same-site
// NexGen hook would be unreachable. These sites have no other installed hook.
// Ordinary sales replay the original instructions and reach the Phobos chain.
struct NxSyringeRegs {
  DWORD origin, flags, edi, esi, ebp, esp, ebx, edx, ecx, eax;
};
// Syringe.h REGISTERS includes origin; the internal ra2yrcpp X86Regs does not.
static_assert(offsetof(NxSyringeRegs, ebp) == 0x10, "Syringe EBP offset");
static_assert(offsetof(NxSyringeRegs, eax) == 0x24, "Syringe EAX offset");

// Dialog 182 (Abort Mission), WW_INITDIALOG after the mode-specific
// defaults. ESI is the secondary button (1810). Skirmish hides it and
// clears its action. Restore only that slot, leaving Leave and Resume
// alone. Use the game's localized caption and native Observe result.
DEFINE_HOOK(0x4F1A14, NexGen_WatchSkirmish, 0x6) {
  if (nxnet::multiplayer || !SessionClass::IsSkirmish()) return 0U;
  auto* local = HouseClass::CurrentPlayer.get();
  if (!local || local == HouseClass::Observer || !local->IsHumanPlayer ||
      local->Defeated || local->IsGameOver || local->IsLoser || local->IsWinner)
    return 0U;

  auto button = reinterpret_cast<HWND>(static_cast<NxSyringeRegs*>(R)->esi);
  auto& action = *reinterpret_cast<int*>(0xA8EE80);
  if (!button || GetDlgCtrlID(button) != 1810 || action != 0) return 0U;
  using LoadStringFn = const wchar_t* (__fastcall*)(const char*, char*, const char*, int);
  auto load = reinterpret_cast<LoadStringFn>(0x734E60);
  auto caption = load("GUI:Observe", nullptr, __FILE__, __LINE__);
  if (!caption || !*caption) return 0U;
  SendMessageA(button, WW_STATIC_SETTEXT, 0, reinterpret_cast<LPARAM>(caption));
  action = 4; // Observe
  ShowWindow(button, SW_SHOWNA);
  return 0U;
}

// 原生 ObjectClass::ReceiveDamage 已完成护甲/距离/最小伤害处理，尚未扣血。
// 5F5498 的 12 字节只含 mov edx,[esp+14h]; mov [esp+10h],1，无相对跳转。
// 从弹头传入的攻击方保留导弹、溅射等归属；没有攻击方时回退攻击单位所属。
DEFINE_HOOK(0x5F5498, NexGen_CheatDamage, 0xC) {
  nxcheat::initialize();
  if (!g_body_defense && !nxcheat::enabled && !nxdialogue::listening()) return 0U;
  auto* r = static_cast<NxSyringeRegs*>(R);
  auto* damage = reinterpret_cast<int*>(r->edi);
  auto* target = reinterpret_cast<ObjectClass*>(r->esi);
  auto* source = *reinterpret_cast<HouseClass**>(r->esp + 0x40);
  auto* attacker = *reinterpret_cast<ObjectClass**>(r->esp + 0x34);
  auto* victim = (g_body_defense || nxcheat::enabled) ? nxcheat::owner(target) : nullptr;
  int adjusted = *damage;
  // BL retains IgnoreDefenses here. The original stack slot now holds max
  // health. Never weaken a forced kill, scale healing or rewrite an AE.
  if (g_body_defense && adjusted > 0 && !(r->ebx & 0xff) && victim &&
      static_cast<unsigned>(victim->ArrayIndex) < 24) {
    const double scale = g_incoming_scale[victim->ArrayIndex];
    if (scale && nxsellctl::ordinary(*reinterpret_cast<WarheadTypeClass**>(r->esp + 0x30))) {
      const double result = adjusted * scale + 0.5;
      adjusted = result >= INT_MAX ? INT_MAX : std::max(1, static_cast<int>(result));
    }
  }
  if (nxcheat::enabled) {
    if (!source) source = nxcheat::owner(attacker);
    adjusted = nxcheat::adjustDamage(true, adjusted, nxcheat::side(source),
                                    nxcheat::side(victim));
  }
  if (adjusted > 0 && nxdialogue::listening()) nxdialogue::impact(attacker, target, source);
  if (adjusted == *damage) return 0U;
  *damage = adjusted;
  r->ecx = static_cast<DWORD>(adjusted);
  // 使用原生零伤害返回，避免建筑至少扣 1 点以及死亡/伤害状态触发。
  return adjusted == 0 ? 0x5F545CU : 0U;
}
// Register before KeyboardMD.ini is loaded, including saved custom bindings.
DEFINE_HOOK(0x533D20, NexGen_RunFireRegister, 0x6) {
  (void)R;
  nxrunfire::registerCommand();
  nxcoord::registerCommand();
  return 0U;
}
DEFINE_HOOK(0x533D18, NexGen_RunFireSavedBinding, 0x5) {
  (void)R;
  nxrunfire::restoreReservedBinding();
  return 0U;
}
// After Display::LeftMouseButtonUp's prologue: EBP=display, ESI=clicked object.
// The native epilogue clears mouse state and returns with all five args popped.
DEFINE_HOOK(0x4AB9F1, NexGen_RunFireClick, 0x6) {
  auto* r = static_cast<NxSyringeRegs*>(R);
  auto* display = reinterpret_cast<byte*>(r->ebp);
  if (*reinterpret_cast<DWORD*>(display + 0x11A4) || display[0x11CF]) return 0U;
  auto* target = nx_live_techno(r->esi);
  const auto action = *reinterpret_cast<unsigned*>(r->esp + 0x9C);
  nxcoord::click(action,*reinterpret_cast<CellStruct**>(r->esp + 0x94),target);
  return nxrunfire::click(target, action) ? 0x4AC294U : 0U;
}
// Entry is before SUB ESP,370h. A handled target-only event returns at the
// native bare RET, without running normal attack/move mission side effects.
DEFINE_HOOK(0x4C6CB0, NexGen_RunFireEvent, 0x6) {
  auto* r = static_cast<NxSyringeRegs*>(R);
  // Observe the native Destruct event, including skirmish Observe. Do not
  // consume it. A departure alone is not proof of a voluntary surrender.
  const auto* event=reinterpret_cast<const NxEventClass*>(r->ecx);
  if(event && event->Type==0x08)
    nxdialogue::noteSurrender(event->HouseIndex,int(Unsorted::CurrentFrame));
  if(nxcoord::event(reinterpret_cast<NxEventClass*>(r->ecx)))return 0x4C8113U;
  if(nxnet::event(reinterpret_cast<NxEventClass*>(r->ecx)))return 0x4C8113U;
  nxcontrol::event(reinterpret_cast<NxEventClass*>(r->ecx));
  return nxrunfire::event(reinterpret_cast<NxEventClass*>(r->ecx)) ? 0x4C8113U : 0U;
}
// EvaluateTarget: EDI=attacker, ESI=candidate. Only skip disguise rejection;
// native weapon, range, cloak, alliance and subsequent threat checks remain.
DEFINE_HOOK(0x6F84B1, NexGen_AutoTargetDisguise, 0x6) {
  auto* r = static_cast<NxSyringeRegs*>(R);
  return nxdisguise::recognizes(reinterpret_cast<TechnoClass*>(r->edi),
      reinterpret_cast<TechnoClass*>(r->esi)) ? 0x6F8551U : 0U;
}
// Free native entry: SUB ESP,130h. Observe the actual exit selected by native
// production, including recursive redirection, without changing its behavior.
DEFINE_HOOK(0x443C60, NexGen_ProductionExitSource, 0x6) {
  auto* r = static_cast<NxSyringeRegs*>(R);
  nxtoy::observeExit(reinterpret_cast<BuildingClass*>(r->ecx),
                    *reinterpret_cast<TechnoClass**>(r->esp + 4));
  return 0U;
}
static DWORD nx_conyard_pack_branch(void* regs, DWORD next) {
  auto* r = static_cast<NxSyringeRegs*>(regs);
  const bool tagged = nx_is_packing_conyard(r->ebp);
  if (static_cast<int>(Unsorted::CurrentFrame) <= g_conyard_pack_diag_until
      && g_conyard_pack_gate_logs++ < 40) {
    auto* b = nx_live_building(r->ebp);
    nxlog("PACK gate f=%ld origin=%08lX next=%08lX ebp=%08lX esi=%08lX ecx=%08lX eax=%08lX tagged=%d focus=%p mission=%d queued=%d",
          (long)Unsorted::CurrentFrame, r->origin, next, r->ebp, r->esi,
          r->ecx, r->eax, int(tagged), b ? b->Focus : nullptr,
          b ? int(b->CurrentMission) : -99, b ? int(b->QueuedMission) : -99);
  }
  if (!tagged) return 0U;
  return next;
}
DEFINE_HOOK(0x449CA7, NexGen_ConyardPackCreate, 0x6) {
  const DWORD next = nx_conyard_pack_branch(R, 0x449D5E);
  if (!next) return 0U;
  auto* r = static_cast<NxSyringeRegs*>(R);
  auto* b = reinterpret_cast<BuildingClass*>(r->ebp);
  // Preserve the native work at 449CA7..449CC1 before choosing the pack path.
  // This entry is before PUSH 0, so the native stack has no argument to pop.
  b->Owner->RecheckTechTree = true;
  using SetTargetFn = void (__thiscall *)(BuildingClass*, AbstractClass*);
  auto fn = reinterpret_cast<SetTargetFn>(
      (*reinterpret_cast<uintptr_t**>(b))[0x3C8 / sizeof(uintptr_t)]);
  fn(b, nullptr);
  return next;
}
DEFINE_HOOK(0x44A7C7, NexGen_ConyardPackSound, 0x8) {
  // Original TEST AL,AL / JNE 44A89E. Do not replay a relative Jcc from the
  // displaced-code buffer. Preserve the visibility condition for all sales.
  auto* r = static_cast<NxSyringeRegs*>(R);
  if (r->eax & 0xFFU) return 0x44A89EU;
  const DWORD next = nx_conyard_pack_branch(R, 0x44A85B);
  return next ? next : 0x44A7CFU;
}
DEFINE_HOOK(0x44A8DF, NexGen_ConyardPackStart, 0x6) {
  return nx_conyard_pack_branch(R, 0x44A937);
}
DEFINE_HOOK(0x44A95E, NexGen_ConyardPackAnimation, 0x6) {
  return nx_conyard_pack_branch(R, 0x44A9CA);
}

static bool nx_executable_span(uintptr_t address, size_t size) {
  MEMORY_BASIC_INFORMATION info{};
  if (!VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info))
      || info.State != MEM_COMMIT
      || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
  const DWORD access = info.Protect & 0xFFU;
  if (access != PAGE_EXECUTE_READ && access != PAGE_EXECUTE_READWRITE
      && access != PAGE_EXECUTE_WRITECOPY) return false;
  const uintptr_t end = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
  return address <= end && size <= end - address;
}

static bool nx_verify_pack_hook(uintptr_t origin, size_t size,
                                const byte* displaced, uintptr_t function) {
  // Syringe_orig.exe's 41-byte first-hook stub, with only origin and relative
  // CALL operands varying. Require our hook first and the unmodified original
  // bytes immediately after it; another chain shape fails closed.
  static const byte stub[] = {
    0x60,0x9C,0x68,0,0,0,0,0x54,0xE8,0,0,0,0,0x83,0xC4,0x08,
    0x64,0xA3,0x14,0,0,0,0x9D,0x61,0x64,0x83,0x3D,0x14,0,0,0,0,
    0x74,0x07,0x64,0xFF,0x25,0x14,0,0,0
  };
  const auto fail = [origin](const char* stage, uintptr_t actual = 0,
                              uintptr_t expected = 0) {
    nxlog("PACK hook mismatch origin=%08lX stage=%s actual=%08lX expected=%08lX",
          static_cast<DWORD>(origin), stage, static_cast<DWORD>(actual),
          static_cast<DWORD>(expected));
    return false;
  };
  if (!nx_executable_span(origin, size)) return fail("entry-region");
  const byte* entry = reinterpret_cast<const byte*>(origin);
  if (entry[0] != 0xE9) return fail("entry-opcode", entry[0], 0xE9);
  for (size_t i = 5; i < size; ++i) {
    if (entry[i] != 0x90) return fail("entry-padding", entry[i], 0x90);
  }
  int32_t relative;
  memcpy(&relative, entry + 1, 4);
  const uintptr_t address = origin + 5 + relative;
  if (!nx_executable_span(address, sizeof(stub) + size + 5))
    return fail("stub-region", address);
  const byte* installed = reinterpret_cast<const byte*>(address);
  for (size_t i = 0; i < sizeof(stub); ++i) {
    if ((i >= 3 && i < 7) || (i >= 9 && i < 13)) continue;
    if (installed[i] != stub[i]) return fail("stub-template-byte", installed[i], stub[i]);
  }
  DWORD installed_origin;
  memcpy(&installed_origin, installed + 3, 4);
  memcpy(&relative, installed + 9, 4);
  if (installed_origin != origin) return fail("origin", installed_origin, origin);
  if (address + 13 + relative != function)
    return fail("handler", address + 13 + relative, function);
  if (memcmp(installed + sizeof(stub), displaced, size)) return fail("displaced-bytes");
  const byte* resume = installed + sizeof(stub) + size;
  if (resume[0] != 0xE9) return fail("resume-opcode", resume[0], 0xE9);
  memcpy(&relative, resume + 1, 4);
  const uintptr_t destination = reinterpret_cast<uintptr_t>(resume) + 5 + relative;
  // Syringe resumes at origin+5, after replaying all displaced bytes. Bytes
  // [5,size) at the entry are NOPs (validated above), not original code.
  if (destination != origin + 5) return fail("resume", destination, origin + 5);
  return true;
}

// The local player's sidebar also calls House::Place, without NX_DELIVER.
// At this boundary EBP is the house, ESI the completed paid product, and EDI
// its native source. No KickOutUnit side effects or outgoing arguments exist
// yet. Retain the same queue and re-arm the native progress notification:
// Sidebar::AI consumes IsDifferent at 6A8DD3 before queuing the Place event.
// A false return alone leaves the completed product invisible to its retry.
static_assert(offsetof(FactoryClass,IsDifferent)==0x5D);
DEFINE_HOOK(0x4FB558, NexGen_PlayerPaidExit, 0x5) {
  auto* r = static_cast<NxSyringeRegs*>(R);
  auto* house = reinterpret_cast<HouseClass*>(r->ebp);
  if (!nx_player_tactical_active(house)) return 0U;
  static const bool ready = [] {
    const byte original[]{0xA1,0x98,0xEF,0xA8,0x00};
    const bool valid=nx_verify_pack_hook(0x4FB558,sizeof(original),original,
        reinterpret_cast<uintptr_t>(&NexGen_PlayerPaidExit));
    nxlog("PLAYER_PAID_EXIT hook ready=%d",int(valid));
    return valid;
  }();
  if (!ready) return 0U;
  auto* factory=house->Primary_ForVehicles;
  auto* product=reinterpret_cast<TechnoClass*>(r->esi);
  if (!factory || factory->Owner!=house || factory->Object!=product ||
      factory->Production.Value!=54 || !product || product->Owner!=house ||
      !product->IsAlive || product->Health<=0 || !product->InLimbo || product->IsOnMap)
    return 0U;
  auto* occupied=nxtoy::occupiedPaidExit(house,product);
  if (!occupied || reinterpret_cast<uintptr_t>(occupied)!=r->edi) return 0U;
  factory->IsDifferent=true;
  static DWORD lastOrder=0;
  static int lastLog=-300;
  const int now=int(Unsorted::CurrentFrame);
  if (lastOrder!=product->UniqueID || now<lastLog || now-lastLog>=300) {
    lastOrder=product->UniqueID;lastLog=now;
    nxlog("NPLAYERDELIVERWAIT f=%d house=%d product=%p uid=%lu source=%p source_uid=%lu reason=occupied-war-factory",
          now,house->ArrayIndex,product,product->UniqueID,occupied,occupied->UniqueID);
  }
  return 0x4FB512U;
}

// House::Place reaches this branch only after KickOutUnit failed (or returned
// Pending without an attached building factory). Its next non-building path
// calls CancelProduction, deleting an otherwise healthy, paid infantry unit.
// EBX/EBP/ESI/EDI still identify factory/house/product/source. Keep only a live,
// completed managed infantry order and return false through the native epilogue;
// the existing AI executor or leased player's sidebar owns the retry cadence.
DEFINE_HOOK(0x4FB589, NexGen_PaidInfantryExitFailure, 0x7) {
  auto* r=static_cast<NxSyringeRegs*>(R);
  auto* house=reinterpret_cast<HouseClass*>(r->ebp);
  if (!g_ai_disabled || !nx_tactical_managed(house)) return 0U;
  static const bool ready=[] {
    const byte original[]{0x8B,0x06,0x8B,0xCE,0xFF,0x50,0x2C};
    const bool valid=nx_verify_pack_hook(0x4FB589,sizeof(original),original,
        reinterpret_cast<uintptr_t>(&NexGen_PaidInfantryExitFailure));
    nxlog("PAID_INFANTRY_EXIT hook ready=%d",int(valid));
    return valid;
  }();
  if (!ready) return 0U;
  auto* factory=reinterpret_cast<FactoryClass*>(r->ebx);
  if (!factory || factory!=house->Primary_ForInfantry) return 0U;
  auto* factories=FactoryClass::Array.get();
  bool registered=false;
  for (int i=0;factories && i<factories->Count;++i)
    if (factories->Items[i]==factory) {registered=true;break;}
  if (!registered) return 0U;
  auto* product=nx_live_techno(r->esi);
  auto* source=nx_live_building(r->edi);
  if (!product || !source || factory->Owner!=house || factory->Object!=product ||
      factory->Production.Value!=54 || product->Owner!=house ||
      nxprimary::kind(product)!=AbstractType::Infantry || !product->IsAlive ||
      product->Health<=0 || !product->InLimbo || product->IsOnMap ||
      source->Owner!=house || !source->Type || source->Type->Factory!=AbstractType::InfantryType ||
      !source->IsAlive || source->Health<=0 || !source->IsOnMap || source->InLimbo)
    return 0U;
  // Sidebar::AI consumes this notification before issuing Place. Re-arm it
  // only for the same still-completed order, as with the existing vehicle guard.
  factory->IsDifferent=true;
  nxlog("NINFANTRYDELIVERWAIT f=%d house=%d product=%p uid=%lu factory=%p factory_uid=%lu source=%p source_uid=%lu reason=failed-native-exit",
        int(Unsorted::CurrentFrame),house->ArrayIndex,product,product->UniqueID,
        factory,factory->UniqueID,source,source->UniqueID);
  return 0x4FB5BAU;
}

// The stock economy recovery at 4FDD10 bypasses Fire_Sale: it sells BaseNodes
// in reverse and cancels all factory queues to buy a replacement miner/refinery.
// Python owns these decisions after takeover. Keep explicit/emergency sales and
// tagged CY packing on their existing, separate BuildingClass sell paths.
static HouseClass* nx_native_economy_sale_house(uintptr_t pointer) {
  if (!g_ai_disabled || !pointer) return nullptr;
  auto* houses = HouseClass::Array.get();
  if (!houses) return nullptr;
  for (int i = 0; i < houses->Count; ++i) {
    auto* house = houses->Items[i];
    if (reinterpret_cast<uintptr_t>(house) != pointer) continue;
    if (house == HouseClass::CurrentPlayer || house->IsHumanPlayer || house->Defeated
        || !house->Type || !house->Type->Multiplay
        || house->ArrayIndex < 0 || house->ArrayIndex >= 64) return nullptr;
    return house;
  }
  return nullptr;
}

// BuildingClass::Captured has a separate skirmish-only auto-sale even
// when the expert house AI is disabled. The transfer and its notifications
// precede this point. Leave explicit sales on the regular BuildingClass path.
HOOK_SECTION_ENTRY(0x6B00B2, NexGen_NativeEconomySale, 0x6);
HOOK_SECTION_ENTRY(0x6AFDF2, NexGen_NativeEconomySale, 0x5);
HOOK_SECTION_ENTRY(0x4492D7, NexGen_NativeEconomySale, 0x5);
DEFINE_HOOK(0x4FD8E8, NexGen_NativeEconomySale, 0x8) {
  nexgen_init_once();
  auto* r = static_cast<NxSyringeRegs*>(R);
  if (r->origin == 0x6B00B2 || r->origin == 0x6AFDF2)
    return nxslave::longScan(reinterpret_cast<SlaveManagerClass*>(r->esi),r->origin==0x6AFDF2,r->eax);
  if (r->origin == 0x4492D7) {
    auto* b = nx_live_building(r->esi);
    auto* h = b ? b->Owner : nullptr;
    if (!g_ai_disabled || !nxsellctl::ai(h) || !h->Type->Multiplay ||
        reinterpret_cast<uintptr_t>(h) != r->ebp) return 0U;
    nxlog("NXOWN capture f=%d h=%d uid=%u ptr=%u type=%s mission=%d",
        int(Unsorted::CurrentFrame),h->ArrayIndex,b->UniqueID,r->esi,
        b->Type ? b->Type->ID : "?",int(b->CurrentMission));
    return 0x44936EU;
  }
  static const bool ready = [] {
    const byte original[]{0x55,0x8B,0xCB,0xE8,0x20,0x04,0,0};
    const bool ok = nx_verify_pack_hook(0x4FD8E8, sizeof(original), original,
        reinterpret_cast<uintptr_t>(&NexGen_NativeEconomySale));
    nxlog("NECON recovery-hook ready=%d", int(ok));
    return ok;
  }();
  auto* house = ready ? nx_native_economy_sale_house(r->ebx) : nullptr;
  if (house) {
    static int nextLogFrame[64]{};
    const int frame = static_cast<int>(Unsorted::CurrentFrame);
    int& next = nextLogFrame[house->ArrayIndex];
    if (frame >= next) {
      next = frame + 600;
      nxlog("NECON blocked f=%d h=%d cash=%d miners=%d refineries=%d warfactories=%d nodes=%d priority=%lu",
            frame, house->ArrayIndex, house->Balance, house->CountResourceGatherers,
            house->CountResourceDestinations, house->CountWarfactories,
            house->Base.BaseNodes.Count, r->ebp);
    }
    return 0x4FD8F0U; // Before PUSH: skip all eight bytes, with no stack adjustment.
  }
  // Syringe copies displaced instructions verbatim. Never return zero here:
  // its copied relative CALL would land at the wrong address. Replay the native
  // thiscall explicitly for other houses / grace / failed hook verification.
  using NativeRecoveryFn = DWORD (__thiscall *)(HouseClass*, int);
  r->eax = reinterpret_cast<NativeRecoveryFn>(0x4FDD10)(
      reinterpret_cast<HouseClass*>(r->ebx), static_cast<int>(r->ebp));
  return 0x4FD8F0U;
}

static bool nx_run_fire_hooks_ready() {
  static const bool ready = [] {
    const byte reg[]{0x81, 0xEC, 0xCC, 0, 0, 0};
    const byte saved[]{0x5E, 0x5B, 0x83, 0xC4, 0x10};
    const byte click[]{0x8B, 0x85, 0xA4, 0x11, 0, 0};
    const byte event[]{0x81, 0xEC, 0x70, 0x03, 0, 0};
    return nx_verify_pack_hook(0x533D20, sizeof(reg), reg, reinterpret_cast<uintptr_t>(&NexGen_RunFireRegister)) &&
           nx_verify_pack_hook(0x533D18, sizeof(saved), saved, reinterpret_cast<uintptr_t>(&NexGen_RunFireSavedBinding)) &&
           nx_verify_pack_hook(0x4AB9F1, sizeof(click), click, reinterpret_cast<uintptr_t>(&NexGen_RunFireClick)) &&
           nx_verify_pack_hook(0x4C6CB0, sizeof(event), event, reinterpret_cast<uintptr_t>(&NexGen_RunFireEvent));
  }();
  return ready;
}

static bool nx_toy_hook_ready() {
  static const bool ready = [] {
    const byte original[]{0x81,0xEC,0x30,0x01,0,0};
    const bool ok = nx_verify_pack_hook(0x443C60, sizeof(original), original,
        reinterpret_cast<uintptr_t>(&NexGen_ProductionExitSource));
    nxlog("NTOY source-hook ready=%d", ok);
    return ok;
  }();
  return ready;
}

static bool nx_disguise_hook_ready() {
  static const bool ready = [] {
    const byte original[]{0x8B,0x87,0x1C,0x02,0,0};
    const bool ok = nx_verify_pack_hook(0x6F84B1, sizeof(original), original,
        reinterpret_cast<uintptr_t>(&NexGen_AutoTargetDisguise));
    nxlog("NDISGUISE auto-target-hook ready=%d", ok);
    return ok;
  }();
  return ready;
}

static bool nx_conyard_pack_hooks_ready() {
  static const byte create[] = {0x8B,0x85,0x1C,0x02,0,0};
  static const byte sound[] = {0x84,0xC0,0x0F,0x85,0xCF,0,0,0};
  static const byte target[] = {0x8B,0x85,0x20,0x05,0,0};
  const bool create_ok = nx_verify_pack_hook(0x449CA7, sizeof(create), create,
      reinterpret_cast<uintptr_t>(&NexGen_ConyardPackCreate));
  const bool sound_ok = nx_verify_pack_hook(0x44A7C7, sizeof(sound), sound,
      reinterpret_cast<uintptr_t>(&NexGen_ConyardPackSound));
  const bool start_ok = nx_verify_pack_hook(0x44A8DF, sizeof(target), target,
      reinterpret_cast<uintptr_t>(&NexGen_ConyardPackStart));
  const bool animation_ok = nx_verify_pack_hook(0x44A95E, sizeof(target), target,
      reinterpret_cast<uintptr_t>(&NexGen_ConyardPackAnimation));
  nxlog("PACK hooks ready=%d create=%d sound=%d start=%d animation=%d",
        int(create_ok && sound_ok && start_ok && animation_ok), int(create_ok),
        int(sound_ok), int(start_ok), int(animation_ok));
  return create_ok && sound_ok && start_ok && animation_ok;
}

// [诊断] 矿车靠泊"转正东"分支命中计数 (定义在前, 供 per-frame 日志 + 下面 NexGen_DockTurnHit 共用)。
static long g_dock_turn_hits = 0;
// [诊断] 靠泊命令22"跳过转弯->直接卸"落点(0x73771B)命中计数: >0 = 命令22确实在跑且走了我们强制的分支。
static long g_dock_proceed_hits = 0;

// AI_BaseConstructionUpdate: suppress native opening deployment as well as
// later construction, then process the bot's validated commands.
static bool nx_automatic_selector(HouseClass*);
// Guard, release from a magnetic lift and the final step AFTER the
// factory exit can queue an autonomous Harvest. Leave the actual push,
// radio handshake, unloading and explicit orders alone. Saved ESI is on
// the stack before this QueueMission hook.
static DWORD nx_idle_harvest(NxSyringeRegs* r) {
  const auto caller=*reinterpret_cast<const DWORD*>(r->esp+4);
  // Ending a magnetic piggyback also requests Harvest for every non-human
  // harvester. Keep its original locomotor restoration and pointer cleanup.
  const bool dropped = caller==0x54DAC1U;
  if (!dropped && caller!=0x74093AU && caller!=0x740A7FU && caller!=0x73AAF5U) return 0U;
  auto* u=reinterpret_cast<UnitClass*>(r->esi);
  if (!u || nxprimary::kind(u)!=AbstractType::Unit || !nxsellctl::ai(u->Owner) ||
      u->Berzerk || u->BerzerkDurationLeft || !nxminerctl::live(u) ||
      !u->Owner->Type->Multiplay) return 0U;
  if (!g_init_done) {
    // Map units run Guard before the normal hook installer opens the log.
    // Read only the miner opt-in and registrations, without starting IPC.
    if (int(Unsorted::CurrentFrame)<AI_GRACE_FRAMES ||
        !nxminerctl::iniBool("AiMinerOptimize",true)) return 0U;
    nxminerctl::MinerTypes standard,chrono;
    standard.read("StandardMinerTypes","HARV");
    chrono.read("ChronoMinerTypes","CMIN");
    if (!standard.has(u->Type->ID) && !chrono.has(u->Type->ID)) return 0U;
    ++g_initial_miner_blocks;
  } else if (!nxminerctl::active || !nxminerctl::aiEnabled ||
      (!nxminerctl::standardTypes.has(u->Type->ID) && !nxminerctl::chronoTypes.has(u->Type->ID))) return 0U;
  if (dropped) {
      const auto it = nxminerctl::miners.find(u->UniqueID);
      if (it!=nxminerctl::miners.end() && it->second.unit==u && it->second.owner==u->Owner)
          it->second.justDropped=true;
  }
  if (g_init_done && nxminerctl::tracePaths)
      nxlog("NXOWN auto-harvest-blocked f=%d h=%d uid=%u lift=%d old=%d queued=%d via=%08x",
            int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,u->UniqueID,
            int(nx_magnetic_motion(u)),int(u->CurrentMission),int(u->QueuedMission),caller);
  r->eax=0;
  return 0x5B3641U;
}
// Survivors and newly controlled units may receive Hunt before the next
// frame. The infantry Hunt handler can immediately convert that into an
// unrequested Capture. Decline the new mission before it mutates either
// slot. Leave actual landings, transfers, weapon effects and explicit orders.
static DWORD nx_hunt_decision(NxSyringeRegs* r) {
  if (r->eax!=static_cast<DWORD>(Mission::Hunt)) return 0U;
  // Scenario units can be dispatched before the first HouseClass tick.
  // Use the same multiplayer eligibility as the early whole-house hooks.
  const bool setup=!g_ai_disabled;
  if (setup && int(Unsorted::CurrentFrame)<AI_GRACE_FRAMES) return 0U;
  const bool queue=r->origin==0x5B35E7;
  auto* object=reinterpret_cast<ObjectClass*>(queue?r->esi:r->ecx);
  if (!object || reinterpret_cast<uintptr_t>(object)==nx_requested_hunt) return 0U;
  auto kind=nxprimary::kind(object);
  if (kind!=AbstractType::Infantry && kind!=AbstractType::Unit &&
      kind!=AbstractType::Aircraft) return 0U;
  auto* u=static_cast<TechnoClass*>(object);
  if (!nxsellctl::ai(u->Owner) || (setup && !u->Owner->Type->Multiplay) ||
      u->Berzerk || u->BerzerkDurationLeft ||
      (kind==AbstractType::Infantry && static_cast<InfantryClass*>(u)->PermanentBerzerk)) return 0U;
  // The stock expiry branch has just removed the gas target. Blocking its
  // new Hunt alone leaves the prior Hunt free to acquire another target on
  // this same tick. A saved or newly queued order still takes precedence.
  // QueueMission has pushed ESI at our site, above the return address.
  if (queue && *reinterpret_cast<const DWORD*>(r->esp+4)==0x6F9F6EU) {
      if (!nxsurrender::managed(u->Owner) ||
          (nxnet::multiplayer && !nxnet::managed(u->Owner->ArrayIndex))) return 0U;
      if (u->CurrentMission==Mission::Hunt && u->QueuedMission==Mission::None &&
          u->IsAlive && u->Health>0 && u->IsOnMap && !u->InLimbo && !u->Transporter &&
          !u->BeingWarpedOut && !nx_magnetic_motion(u) && !nxmagnet::holding(u)) {
          if (kind!=AbstractType::Aircraft && nxcontrol::install(u))
              nxcontrol::clearMotion(u);
          nxcontrol::force(u,Mission::Guard);
          nxlog("NXOWN hunt-release f=%d h=%d uid=%u current=%d pending=%d target=%u dest=%u",
                int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,u->UniqueID,
                int(u->CurrentMission),int(u->QueuedMission),unsigned(u->Target),
                unsigned(static_cast<FootClass*>(u)->Destination));
      }
  }
  nxlog("NXOWN hunt-blocked f=%d h=%d uid=%u ptr=%u queue=%d old=%d pending=%d",
        int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,u->UniqueID,unsigned(u),
        int(queue),int(u->CurrentMission),int(u->QueuedMission));
  // An initial unit can still have its constructor's Area_Guard.
  // Complete the normal placement with Guard, without roaming the map.
  // Do not replace a real order or an already queued mission.
  if (setup && queue && u->CurrentMission==Mission::Area_Guard &&
      u->QueuedMission==Mission::None) {
    r->eax=static_cast<DWORD>(Mission::Guard);
    return 0U;
  }
  r->eax=0;
  return queue?0x5B3641U:0x5B302DU;
}
// Damage is already applied here. The stock attack override below would
// clear the route before a target-only running-fire lock can recover it.
// Cover ordinary MegaMission orders as well as nxcontrol states. Leave
// Guard acquisition, actual weapon fire, damage and other reactions intact.
static DWORD nx_damage_override(NxSyringeRegs* r) {
  auto* unit=reinterpret_cast<TechnoClass*>(r->esi);
  if (!unit || !nxsurrender::managed(unit->Owner) || unit->Berzerk || unit->BerzerkDurationLeft) return 0U;
  const auto kind=nxprimary::kind(unit);
  if (kind==AbstractType::Building) {
      // Keep acquisition and weapon execution, but never let the latest
      // shooter replace a tower's current target through OverrideMission.
      if(nxminerctl::tracePaths)
          nxlog("NXOWN turret-override-blocked f=%d h=%d uid=%u old=%d target=%u attacker=%u",
                int(Unsorted::CurrentFrame),unit->Owner->ArrayIndex,unsigned(unit->UniqueID),
                int(unit->CurrentMission),unsigned(unit->Target),
                unsigned(*reinterpret_cast<const DWORD*>(r->esp+0xD4)));
      return 0x702B47U;
  }
  if (kind!=AbstractType::Unit && kind!=AbstractType::Infantry && kind!=AbstractType::Aircraft) return 0U;
  if (kind==AbstractType::Infantry && static_cast<InfantryClass*>(unit)->PermanentBerzerk) return 0U;
  if (nxminerctl::tracePaths)
      nxlog("NXOWN retaliation-blocked f=%d h=%d uid=%u ptr=%u mission=%d queued=%d target=%u dest=%u",
            int(Unsorted::CurrentFrame),unit->Owner->ArrayIndex,unit->UniqueID,unsigned(unit),
            int(unit->CurrentMission),int(unit->QueuedMission),unsigned(unit->Target),
            unsigned(static_cast<FootClass*>(unit)->Destination));
  return 0x702B47U;
}
// Both HouseClass automation methods take an IHouse subobject, including
// during setup before the first base tick. Match the actual game house,
// not a seat number guessed from startup order. Decline the entire action
// before it detaches teams, unloads buildings or alters individual orders.
// Neither an explicit building sale nor normal defeat calls this path.
static DWORD nx_house_automation(NxSyringeRegs* r) {
  if (int(Unsorted::CurrentFrame)<AI_GRACE_FRAMES && !g_ai_disabled) return 0U;
  auto* arr=HouseClass::Array.get();
  if (!arr) return 0U;
  const auto iface=*reinterpret_cast<const uintptr_t*>(r->esp+4);
  for (int j=0;j<arr->Count;++j) {
    auto* h=arr->Items[j];
    if (!h || reinterpret_cast<uintptr_t>(h)+0x24!=iface) continue;
    if (!nxsellctl::ai(h) || !h->Type->Multiplay) return 0U;
    const bool hunt=r->origin==0x501400;
    nxlog("NXOWN house-blocked f=%d h=%d hunt=%d early=%d",
        int(Unsorted::CurrentFrame),h->ArrayIndex,int(hunt),int(!g_ai_disabled));
    // Original stdcall epilogues, no prologue has run yet.
    r->eax=hunt?0:1;
    return hunt?0x501528U:0x5013E9U;
  }
  return 0U;
}
#include "troop_paths.hpp"
// A stopped product at the exact loading position cannot start a normal
// drive through the centre of a weapons factory. Use the engine's own short
// exit curve to reach the door, then let ordinary movement take over. Never
// change passability, coordinates, construction, or another unit's mission.
static bool nx_resume_factory_drive(TechnoClass* unit,const NxCmdSlot* cmd) {
  using namespace trooppaths;
  if(!unit || !cmd->heap_id || !cmd->is_naval || cmd->type_ptr || !unit->Owner ||
     unsigned(cmd->heap_id)!=unit->UniqueID || !nxsurrender::managed(unit->Owner) ||
     nxprimary::kind(unit)!=AbstractType::Unit || !unit->IsAlive || unit->Health<=0 ||
     !unit->IsOnMap || unit->InLimbo || unit->OnBridge || unit->Target || unit->Transporter ||
     unit->Berzerk || unit->BerzerkDurationLeft || unit->BeingWarpedOut || unit->WarpingOut ||
     unit->Deactivated || unit->TemporalTargetingMe || unit->EMPLockRemaining || unit->MindControlledBy ||
     (unit->CurrentMission!=Mission::Guard && unit->CurrentMission!=Mission::Sleep &&
      unit->CurrentMission!=Mission::Move && unit->CurrentMission!=Mission::Area_Guard) ||
     int(unit->QueuedMission)>=0) return false;
  auto* u=static_cast<UnitClass*>(unit);
  auto* t=u->Type;
  if(!t || t->Naval || t->Harvester || u->Team || u->Destination || u->ParasiteEatingMe ||
     u->Unloading || nxminerctl::linked(u) || nxminerctl::magneticTrip(u) ||
     u->TubeIndex>=0 || !MapClass::Instance) return false;
  static const GUID driveID={0x4a582741,0x9839,0x11d1,{0xb7,0x09,0x00,0xa0,0x24,0xdd,0xaf,0xd1}};
  if(std::memcmp(&t->Locomotor,&driveID,sizeof(GUID))!=0)return false;
  auto* b=nxminerctl::containingFactory(u);
  if(!b || b->Owner!=u->Owner || b->UniqueID!=unsigned(cmd->is_naval) || b->Health<=0 ||
     !b->IsOnMap || b->Type->Naval || b->Deactivated || b->EMPLockRemaining || b->BeingWarpedOut ||
     (b->Type->Powered && !b->HasPower) || b->CurrentMission==Mission::Selling ||
     b->CurrentMission==Mission::Construction) return false;
  const int x=b->Location.X/256, y=b->Location.Y/256;
  if(x<0 || x+7>=Width || y<0 || y+2>=Width ||
     u->Location.X!=(x+2)*256+128 || u->Location.Y!=(y+1)*256+128 ||
     cmd->coord_x!=u->Location.X+5*256 || cmd->coord_y!=u->Location.Y) return false;
  const CellStruct* body=game_GetFoundation(b->Type,false);
  if(!body)return false;
  unsigned mask=0;
  for(int i=0;i<15;++i){
    int a=body[i].X,c=body[i].Y;
    if(a<0 || a>=5 || c<0 || c>=3)return false;
    mask|=1u<<(a+5*c);
  }
  if(mask!=0x7fff || body[15].X!=0x7fff || body[15].Y!=0x7fff)return false;
  auto* motor=u->Locomotor.operator->();
  if(!motor || motor->Is_Moving() || motor->Is_Moving_Now() || !motor->Is_Powered())return false;
  Paths path(t,u->Owner,int(t->MovementRestrictedTo),b);
  int node=(y+1)*Width+x+2;
  for(int k=1;k<=5;++k){
    int next;
    if(!path.safeStep(node,2,next,true) || next!=node+1)return false;
    auto* cell=path.cell(next);
    if(!cell || cell->ContainsBridge())return false;
    for(auto* o=cell->FirstObject;o;o=o->NextObject){
        if(o==u || o==b || !o->IsAlive || o->InLimbo || !o->IsOnMap || o->Health<=0)continue;
        if(o->Location.X/256==x+2+k && o->Location.Y/256==y+1)return false;
    }
    node=next;
  }
  auto* st=nxcontrol::active(u);
  if(unit->CurrentMission==Mission::Move || unit->CurrentMission==Mission::Area_Guard){
    // A normal order can be accepted from the centre of the plant, then
    // lose its engine destination without ever advancing. Only a prior AI
    // move from this exact point may have its checked production leg back.
    if(!st || st->id!=u->UniqueID || st->unit!=u || st->owner!=u->Owner ||
       (st->mode!=nxcontrol::Mode::Waiting && st->mode!=nxcontrol::Mode::Move) ||
       st->command || st->target || st->targetId || st->terrainTarget || st->friendlyOrder ||
       st->approachShot || st->braking || st->oreEscape || st->dockMove ||
       st->progressX!=u->Location.X || st->progressY!=u->Location.Y ||
       st->progressFrame!=st->issuedFrame || st->issuedFrame<0 ||
       int(Unsorted::CurrentFrame)-st->issuedFrame<2) return false;
  } else if(st && (st->mode!=nxcontrol::Mode::Waiting || st->command))return false;
  auto to=u->Location;to.X+=2*256;
  nx_control_release(u);
  nxcontrol::force(u,static_cast<Mission>(2));
  motor->Force_Track(66,to);
  const bool started=motor->Is_Moving();
  nxlog("NEXIT plant f=%d h=%d uid=%lu plant=%lu door=%d,%d started=%d",
       int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,u->UniqueID,b->UniqueID,to.X/256,to.Y/256,int(started));
  return started;
}

// Apply the same native path and cell checks as normal service exits.
// Ignore exactly one occupied own foundation only while leaving it. The
// destination itself must be clear even without that exemption.
static bool nx_validate_yard_exit(TechnoClass* u,const NxCmdSlot* cmd) {
  using namespace trooppaths;
  auto reject=[&](const char* reason){
    nxlog("NEXIT reject f=%d uid=%u cause=%s",int(Unsorted::CurrentFrame),unsigned(cmd->heap_id),reason);
    return false;
  };
  if(!u || !cmd->heap_id || cmd->type_ptr || !cmd->is_naval ||
     !nxsurrender::managed(u->Owner) || nxprimary::kind(u)!=AbstractType::Unit ||
     !u->IsAlive || u->Health<=0 || !u->IsOnMap || u->InLimbo || u->OnBridge ||
     u->Target || u->Transporter || u->Berzerk || u->BerzerkDurationLeft) return reject("source");
  auto* car=static_cast<UnitClass*>(u);
  auto* t=car->Type;
  if(!t || t->Harvester || t->Naval || car->Team || car->Destination ||
     (u->CurrentMission!=Mission::Guard && u->CurrentMission!=Mission::Sleep)) return reject("not-idle");
  if(cmd->coord_x<0 || cmd->coord_y<0 || cmd->coord_x>=Width*256 || cmd->coord_y>=Width*256 ||
     u->Location.X<0 || u->Location.Y<0 || u->Location.X>=Width*256 || u->Location.Y>=Width*256)return reject("bounds");
  int restriction=int(t->MovementRestrictedTo);
  Paths plain(t,u->Owner,restriction);
  const int node=u->Location.Y/256*Width+u->Location.X/256;
  auto* cell=plain.cell(node);
  if(!cell)return reject("outside");
  BuildingClass* yard=nullptr;
  for(auto* obj=cell->FirstObject;obj;obj=obj->NextObject){
    if(nxprimary::kind(obj)!=AbstractType::Building || !obj->IsAlive || obj->Health<=0 ||
       !obj->IsOnMap || obj->InLimbo) continue;
    auto* b=static_cast<BuildingClass*>(obj);
    // A next-object link can continue into the list attached to a
    // different foundation cell. Require physical overlap at this cell.
    if(!b->Type)return reject("type");
    const CellStruct* offsets=game_GetFoundation(b->Type,false);
    if(!offsets)return reject("unknown-body");
    bool covered=false,complete=false;
    const int dx=node%Width-b->Location.X/256,dy=node/Width-b->Location.Y/256;
    for(int i=0;i<256;++i) {
      if(offsets[i].X==0x7fff && offsets[i].Y==0x7fff){complete=i>0;break;}
      if(offsets[i].X==dx && offsets[i].Y==dy)covered=true;
    }
    if(!complete)return reject("bad-body");
    if(!covered)continue;
    if(b->Owner!=u->Owner || b->UniqueID!=unsigned(cmd->is_naval) ||
       (!b->Type->ConstructionYard && !b->Type->UnitRepair) || yard)return reject("yard-id");
    yard=b;
  }
  const int end=cmd->coord_y/256*Width+cmd->coord_x/256;
  if(!yard)return reject("no-yard");
  if(!plain.clear(end))return reject("blocked-end");
  if(yard->Type->UnitRepair && !yard->Type->ConstructionYard) {
    // This vehicle may have started repairing between the snapshot and the
    // synchronized order. Validate the native links at execution as well.
    if(!u->Owner || u->Owner->Defeated || u->Owner->IsHumanPlayer || u->Owner->IsInPlayerControl ||
       car->Health<t->Strength || car->ParasiteEatingMe || car->MindControlledBy || car->TubeIndex>=0 ||
       yard->CurrentMission!=Mission::Guard || !nx_tactical_managed(u->Owner))
      return reject("depot-busy");
    for(int i=0;car->RadioLinks.Items && i<car->RadioLinks.Capacity;++i)
      if(car->RadioLinks.Items[i])return reject("depot-linked");
    for(int i=0;yard->RadioLinks.Items && i<yard->RadioLinks.Capacity;++i)
      if(yard->RadioLinks.Items[i]==car)return reject("depot-admitted");
    if(cmd->coord_x%256!=128 || cmd->coord_y%256!=128 || end==node ||
       yard->Location.X<0 || yard->Location.Y<0)return reject("depot-goal");
    const auto* shape=game_GetFoundation(yard->Type,false);
    const int x=end%Width-yard->Location.X/256, y=end/Width-yard->Location.Y/256;
    for(int i=0;i<256 && shape[i].X!=0x7fff;++i)
      if(shape[i].X==x && shape[i].Y==y)return reject("depot-interior");
    // Never make the pad traversable for a different vehicle's route.
    Paths leaving(t,u->Owner,restriction,yard);
    const Point from{double(u->Location.X),double(u->Location.Y),node};
    const Point goal{double(cmd->coord_x),double(cmd->coord_y),end};
    if(distance(from,goal)>6.*256. || !leaving.line(from,goal))return reject("depot-route");
    return true;
  }
  if(plain.clear(node))return reject("free-start");
  // Only the first edge may leave an occupied cell. Every subsequent
  // cell (including the first landing cell) uses normal static blockers.
  const Point target{double(cmd->coord_x),double(cmd->coord_y),end};
  for(int d=0;d<8;++d){
    int next;
    if(!plain.safeStep(node,d,next,true) || next>=Cells)continue;
    const Point first{double((next%Width)*256+128),double((next/Width)*256+128),next};
    if(plain.reaches(first,target,24.*256.))return true;
  }
  return reject("route");
}
// Reinforcement scripts may construct teams directly. By the first
// team update the map has created the units and resolved the house.
// Use TeamClass::Update's own disband path before it can recruit, pick
// targets, queue production or run either extension's script dispatch.
// This releases members through the game's standard cleanup.
static_assert(offsetof(TeamClass,Owner)==0x2C);
static_assert(offsetof(TeamClass,FirstUnit)==0x54);
static DWORD nx_team_script(NxSyringeRegs* r) {
  auto* team=reinterpret_cast<TeamClass*>(r->esi);
  if (!team || (!g_ai_disabled && int(Unsorted::CurrentFrame)<AI_GRACE_FRAMES)) return 0U;
  auto* h=team->Owner;
  if (!nxsellctl::ai(h) || !h->Type->Multiplay) {
    // A change of house can leave a new computer unit in its old team.
    // Only release the transferred members. Player and neutral members of
    // this same team must still be able to execute the scenario script.
    static_assert(offsetof(FootClass,Team)==0x5D4);
    static_assert(offsetof(FootClass,NextTeamMember)==0x5D8);
    using Release = void (__thiscall*)(TeamClass*,FootClass*,int,unsigned char);
    const auto release=reinterpret_cast<Release>(0x6EA870);
    for (auto* u=team->FirstUnit; u;) {
      auto* next=u->NextTeamMember;
      auto* owner=u->Owner;
      if (u->Team==team && nxsellctl::ai(owner) && owner->Type->Multiplay &&
          u->IsAlive && u->Health>0) {
        const auto id=unsigned(u->UniqueID);
        release(team,u,-1,0);
        nxlog("NXOWN team-release f=%d h=%d uid=%u remain=%d",
              int(Unsorted::CurrentFrame),owner->ArrayIndex,id,team->TotalObjects);
      }
      u=next;
    }
    return 0U;
  }
  nxlog("NXOWN script-blocked f=%d h=%d count=%d first=%u",
        int(Unsorted::CurrentFrame),h->ArrayIndex,team->TotalObjects,unsigned(team->FirstUnit));
  return 0x6E9713U;
}
HOOK_SECTION_ENTRY(0x6E9149, NexGen_SkipBaseAI, 0x6);
// Creating a specific team bypasses the automatic trigger switches.
// Only inspect the resolved house (explicit owner or multiplayer slot).
// Take the game's ordinary no-team branch before allocating a script.
static DWORD nx_team_recruitment(NxSyringeRegs* r) {
  const bool create=r->origin==0x6F0A03;
  auto* unit=create ? nullptr : reinterpret_cast<FootClass*>(r->edi);
  HouseClass* h=create ? reinterpret_cast<HouseClass*>(r->edi) : (unit?unit->Owner:nullptr);
  if (!nxsellctl::ai(h) || !h->Type->Multiplay ||
      (!g_ai_disabled && int(Unsorted::CurrentFrame)<AI_GRACE_FRAMES)) return 0U;
  // AddMember can also be called outside normal team creation. Protect
  // units already deployed without consuming a scenario's incoming payload.
  if (unit && (!unit->IsOnMap || unit->InLimbo || !unit->IsAlive || unit->Health<=0)) return 0U;
  nxlog("NXOWN team-blocked f=%d h=%d create=%d uid=%u",
        int(Unsorted::CurrentFrame),h->ArrayIndex,int(create),unit?unsigned(unit->UniqueID):0u);
  return create ? 0x6F0A28U : 0x6EA50DU;
}
HOOK_SECTION_ENTRY(0x6F0A03, NexGen_SkipBaseAI, 0x5);
HOOK_SECTION_ENTRY(0x6EA515, NexGen_SkipBaseAI, 0x8);
// A map can reenable recruitment between house ticks. The inline
// dispatcher and stand-alone action methods resolve the actual house
// before these writes. Never infer ownership from map start positions.
// End the automatic action before it builds nodes or runs teams.
// Production, scenario cinematics, disable actions and individual orders
// keep their normal handlers.
static DWORD nx_map_automation(NxSyringeRegs* regs) {
  unsigned action=0;
  DWORD done=0;
  switch(regs->origin) {
    case 0x6DEAFF: action=9; done=0x6DEB09; break;
    case 0x6E1EE6: action=9; done=0x6E1EF0; break;
    case 0x6DEB41: action=13; done=0x6DEB48; break;
    case 0x6E1F46: action=13; done=0x6E1F4D; break;
    case 0x6DE21B: action=30; done=0x6DE289; break;
    case 0x6E0F02: action=30; done=0x6E0F72; break;
    case 0x6DF2FA: action=74; done=0x6DF301; break;
    case 0x6E2FE6: action=74; done=0x6E2FED; break;
    default: return 0U;
  }
  auto* h=reinterpret_cast<HouseClass*>(action==30 ? regs->esi : regs->eax);
  if (!nxsellctl::ai(h) || !h->Type->Multiplay ||
      (!g_ai_disabled && int(Unsorted::CurrentFrame)<AI_GRACE_FRAMES)) return 0U;
  nxlog("NXOWN automation-blocked f=%d h=%d action=%u",int(Unsorted::CurrentFrame),h->ArrayIndex,action);
  return done;
}
HOOK_SECTION_ENTRY(0x6DEAFF, NexGen_SkipBaseAI, 0xA);
HOOK_SECTION_ENTRY(0x6E1EE6, NexGen_SkipBaseAI, 0xA);
HOOK_SECTION_ENTRY(0x6DEB41, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x6E1F46, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x6DE21B, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x6E0F02, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x6DF2FA, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x6E2FE6, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x501400, NexGen_SkipBaseAI, 0x5);
HOOK_SECTION_ENTRY(0x5013A0, NexGen_SkipBaseAI, 0x5);
HOOK_SECTION_ENTRY(0x702B31, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x70995B, NexGen_SkipBaseAI, 0x5);
HOOK_SECTION_ENTRY(0x7080F3, NexGen_SkipBaseAI, 0x6);
HOOK_SECTION_ENTRY(0x7367B7, NexGen_SkipBaseAI, 0x6);
HOOK_SECTION_ENTRY(0x4D8F4A, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x442A34, NexGen_SkipBaseAI, 0x5);
HOOK_SECTION_ENTRY(0x73AA0D, NexGen_SkipBaseAI, 0x6);
HOOK_SECTION_ENTRY(0x444D34, NexGen_SkipBaseAI, 0x6);
HOOK_SECTION_ENTRY(0x5B35E7, NexGen_SkipBaseAI, 0x6);
HOOK_SECTION_ENTRY(0x5B2FE7, NexGen_SkipBaseAI, 0x8);
HOOK_SECTION_ENTRY(0x4F85A9, NexGen_SkipBaseAI, 0x7);
HOOK_SECTION_ENTRY(0x739920, NexGen_SkipBaseAI, 0x6);
HOOK_SECTION_ENTRY(0x50A7F6, NexGen_SkipBaseAI, 0x7);
// The stock Guard timer tries to deploy idle infantry. This is the AI-only
// arm, after the local-player and elapsed-time checks but before it can
// stop the unit or start a new animation. Explicit Unload, weapon cycles,
// and units already deploying or deployed take separate paths.
HOOK_SECTION_ENTRY(0x52157A, NexGen_SkipBaseAI, 0x6);
DEFINE_HOOK(0x4FE3E0, NexGen_SkipBaseAI, 0x5) {
  auto* regs = static_cast<NxSyringeRegs*>(R);
  if(regs->origin==0x52157A) {
    auto* u=reinterpret_cast<InfantryClass*>(regs->esi);
    if(!u || !nxsurrender::managed(u->Owner) || !u->Owner->Type->Multiplay ||
       u->Owner->ArrayIndex<=0 || u->Owner->ArrayIndex>=24 ||
       u->Owner->IsWinner || u->Owner->IsLoser ||
       (nxnet::multiplayer && !nxnet::managed(u->Owner->ArrayIndex)) ||
       u->Berzerk || u->BerzerkDurationLeft || u->PermanentBerzerk) return 0U;
    if(nxminerctl::tracePaths)
      nxlog("NXOWN idle-deploy-blocked f=%d h=%d uid=%u ptr=%u current=%d queued=%d",
          int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,u->UniqueID,unsigned(u),
          int(u->CurrentMission),int(u->QueuedMission));
    return 0x5216B6U; // same no-decision exit as the player branch
  }
  if(regs->origin==0x6E9149) return nx_team_script(regs);
  if(regs->origin==0x6F0A03 || regs->origin==0x6EA515) return nx_team_recruitment(regs);
  if(regs->origin>=0x6DE21B && regs->origin<=0x6E2FE6) return nx_map_automation(regs);
  if(regs->origin==0x501400 || regs->origin==0x5013A0) return nx_house_automation(regs);
  if(regs->origin==0x702B31) return nx_damage_override(regs);
  if(regs->origin==0x73AA0D || regs->origin==0x444D34) {
    // A factory must still unlimbo the product, complete the door/radio
    // handshake and release the next order. Only skip the computer-only
    // rally point and Area Guard. The human exit and service depot paths
    // are separate. At the barracks, rejoin at the normal radio handshake.
    const bool infantry=regs->origin==0x444D34;
    auto* product=reinterpret_cast<TechnoClass*>(infantry ? regs->edi : regs->ebp);
    auto* factory=reinterpret_cast<BuildingClass*>(regs->esi);
    if(!product || !factory || !nx_automatic_selector(product->Owner) ||
       product->Owner!=factory->Owner || product->Berzerk || product->BerzerkDurationLeft ||
       nxprimary::kind(product)!=(infantry ? AbstractType::Infantry : AbstractType::Unit))
        return 0U;
    nxlog("NXOWN factory-rally-blocked f=%d h=%d uid=%u factory=%u infantry=%d current=%d queued=%d",
          int(Unsorted::CurrentFrame),product->Owner->ArrayIndex,product->UniqueID,
          factory->UniqueID,int(infantry),int(product->CurrentMission),int(product->QueuedMission));
    return infantry ? 0x444DBCU : 0x73AB6CU;
  }
  if(regs->origin==0x442A34) {
    // Building damage also has a direct SetTarget path, independent of
    // OverrideMission. Keep a valid objective and use our own gun selection
    // if idle. Do not skip destruction, hit response or weapon processing.
    auto* b=reinterpret_cast<BuildingClass*>(regs->esi);
    if(!b || !nxsurrender::managed(b->Owner) || b->Berzerk || b->BerzerkDurationLeft)return 0U;
    auto* pick=nxcontrol::passiveAim(b,reinterpret_cast<AbstractClass*>(regs->ebp),true);
    if(pick && pick!=b->Target)nxrunfire::setTarget(b,pick);
    return 0x442A95U;
  }
  if(regs->origin==0x4D8F4A) {
    // FootClass::OverrideMission, before saving the old target or
    // clearing the path. Locomotors can force an attack on a blocking
    // enemy or terrain even on a plain Move. Explicit player and NexGen
    // attacks go through the ordered mission paths. Keep status effects.
    if(regs->edx!=unsigned(Mission::Attack))return 0U;
    auto* t=reinterpret_cast<TechnoClass*>(regs->ecx);
    if(!t || !nx_automatic_selector(t->Owner) || t->Berzerk || t->BerzerkDurationLeft)return 0U;
    const auto k=nxprimary::kind(t);
    if(k!=AbstractType::Unit && k!=AbstractType::Infantry && k!=AbstractType::Aircraft)return 0U;
    if(k==AbstractType::Infantry && static_cast<InfantryClass*>(t)->PermanentBerzerk)return 0U;
    // The prologue pushed ESI and EDI. Pop both on the ordinary ret 12 path.
    if(nxminerctl::tracePaths) {
        auto* args=reinterpret_cast<const DWORD*>(regs->esp+8);
        nxlog("NXOWN override-blocked f=%d h=%d uid=%u old=%d queued=%d via=%08x proposal=%u dest=%u target=%u",
              int(Unsorted::CurrentFrame),t->Owner->ArrayIndex,unsigned(t->UniqueID),
              int(t->CurrentMission),int(t->QueuedMission),unsigned(args[0]),unsigned(args[2]),
              unsigned(static_cast<FootClass*>(t)->Destination),unsigned(t->Target));
    }
    return 0x4D8F73U;
  }
  if(regs->origin==0x7367B7) {
    // A damaged Guard/Area Guard vehicle can autonomously request entry
    // every 16 frames. EDI is the building chosen by the stock search.
    // Exit before SetFocus, QueueMission(Enter), SetTarget and SetDestination.
    // Explicit service/boarding orders and dock/harvest logic are elsewhere.
    auto* u=reinterpret_cast<UnitClass*>(regs->esi);
    if(!u || !nx_automatic_selector(u->Owner))return 0U;
    if(nxminerctl::tracePaths)
        nxlog("NXOWN auto-entry-blocked f=%d h=%d uid=%u old=%d offer=%u",
              int(Unsorted::CurrentFrame),u->Owner->ArrayIndex,unsigned(u->UniqueID),
              int(u->CurrentMission),unsigned(regs->edi));
    return 0x73681DU;
  }
  if(regs->origin==0x7080F3) {
    // TechnoClass::EvaluateMission asks nearby units of the attacked
    // house to interrupt their orders (Rescue or Area Guard), then writes
    // their focus and target. Exit at the same point as a local player,
    // before the candidate scan, random mission, timer and target writes.
    // Damage handling and the planner's own reinforcement orders are
    // outside this routine. EBX holds the attacked techno, ESI the attacker.
    auto* victim=reinterpret_cast<TechnoClass*>(regs->ebx);
    if(!victim || !nx_automatic_selector(victim->Owner))return 0U;
    if(nxminerctl::tracePaths)
        nxlog("NXOWN rescue-blocked f=%d h=%d uid=%u attacker=%u",
              int(Unsorted::CurrentFrame),victim->Owner->ArrayIndex,
              unsigned(victim->UniqueID),unsigned(regs->esi));
    return 0x7087ACU;
  }
  if(regs->origin==0x70995B) {
    auto* pick=nxcontrol::movingAim(reinterpret_cast<TechnoClass*>(regs->esi),
                                  reinterpret_cast<AbstractClass*>(regs->edi));
    if (!pick) return 0x7099B8U;
    regs->edi=unsigned(pick);
    return 0U;
  }
  if(regs->origin==0x5B35E7 && regs->eax==static_cast<DWORD>(Mission::Harvest))
      return nx_idle_harvest(regs);
  if(regs->origin==0x5B35E7 || regs->origin==0x5B2FE7)
      return nx_hunt_decision(regs);
  nexgen_init_once();
  if (regs->origin != 0x4FE3E0) {
    // The game enables normal production and the stock AI together. Retain
    // production, the new yard, its base reference and factory deliveries.
    if (regs->origin == 0x4F85A9) {
      auto* h = reinterpret_cast<HouseClass*>(regs->esi);
      if (!nx_automatic_selector(h)) return 0U;
      nx_close_ai_switches(h, "startup");
      h->Production = true;
      return 0x4F85BEU;
    }
    if (regs->origin == 0x739920) {
      // At the Phobos regroup decision EBP holds the deploying MCV.
      auto* mcv = reinterpret_cast<UnitClass*>(regs->ebp);
      auto* h = mcv ? mcv->Owner : nullptr;
      if (!nx_automatic_selector(h)) return 0U;
      nx_close_ai_switches(h, "yard");
      nxlog("NXOWN regroup-blocked f=%d h=%d unit=%u",int(Unsorted::CurrentFrame),h->ArrayIndex,mcv->UniqueID);
      return 0x73992BU;
    }
    if (regs->origin == 0x50A7F6) {
      // A disconnected player may become an AI. Never affect a human seat.
      auto* h = reinterpret_cast<HouseClass*>(regs->ebp);
      if (!nx_automatic_selector(h)) return 0U;
      nx_close_ai_switches(h, "conversion");
      return 0x50A804U;
    }
    return 0U;
  }
  nx_ensure_ares_patch();   // Ares 就位后打"取消投降"补丁(每帧试, 打一次)
  if (g_ares_hit != g_ares_hit_logged) {    // [diag] 投降闸被命中 -> 打日志(建筑数=判定那刻真实值)
    g_ares_hit_logged = g_ares_hit;
    nxlog("[diag] native defeat gate #%ld: buildings=%ld voluntary-new-condition=%d",
          g_ares_hit, g_ares_bc, int(nxsurrender::enabled));
  }
  if (!g_ai_disabled) {
    if (static_cast<int>(Unsorted::CurrentFrame) >= AI_GRACE_FRAMES)
      disable_ai_houses();
    else
      return 0U;
  }
  nxprofile::Scope profile(static_cast<int>(Unsorted::CurrentFrame));
  process_commands();
  profile.next();
  if (nxminerctl::active) {nxminerctl::tick();nxslave::tick();}
  else if(!nxnet::multiplayer) nx_auto_dock_click(); // Legacy fallback only when native hooks cannot install.
  profile.next();
  {   // [诊断] 每~600帧报一次: 原生转弯路径命中(应恒0=被Ares接管) + 命令22"直接卸"落点命中(>0=cmd22在跑)
    static long dock_log_next = 0;
    long cf = static_cast<long>(Unsorted::CurrentFrame);
    if (cf >= dock_log_next) { dock_log_next = cf + 600;
      nxlog("[diag] dock-turn-hits=%ld proceed-hits=%ld", g_dock_turn_hits, g_dock_proceed_hits); }
  }
  nxminerdocktrace::trace(nxminerctl::traceDock);
  profile.next();
#if NX_EVENT_SNIFF
  nx_sniff_events();   // 临时诊断: 抓原生点击事件编码 (见上)
#endif
  nx_dump_footprints_once();   // 一次性 dump 各楼精确脚印 W/H 给 Python (摆位精确散开用)
  nx_dump_building_specs();   // Versioned planner metadata; read-only engine access.
  profile.next();
  nx_close_ai_switches(reinterpret_cast<HouseClass*>(regs->ecx), "base");
  nx_diff_income();      // 难度收入倍率: 按 HarvestedCredits 增量补差 (见函数头)
  if (g_ret_stub) return reinterpret_cast<uint32_t>(g_ret_stub);
  return 0U;
}

// ★[诊断] 矿车靠泊"转正东"分支(loc_7376FB, case22里 Do_Turn(0x4000) 的入口)命中计数。
// EngineDockNoTurn=yes 时 jz已改jmp -> 此分支【应永不进入】-> 计数恒0; 若>0 = 我的jz补丁被那个hook架空了。
// (g_dock_turn_hits 定义在 NexGen_SkipBaseAI 前, 供 per-frame 日志共用)
DEFINE_HOOK(0x007376FB, NexGen_DockTurnHit, 0x6) {
  (void)R;
  g_dock_turn_hits++;
  return 0U;   // 续跑(只计数, 不改行为)
}

// [诊断] 命令22 "跳过转弯->直接卸" 落点 (0x73771B: mov eax,[esi+674h] = 6字节)。
// 命中>0 = cmd22 确实到达且走了"直接卸"分支(补丁开=Ares被强制走这; 关=朝向对齐后走这)。
DEFINE_HOOK(0x0073771B, NexGen_DockProceedHit, 0x6) {
  (void)R;
  g_dock_proceed_hits++;
  return 0U;   // 续跑(只计数)
}

#if NX_DOCK_TRACE
// [诊断] 抓"第二处强制转正东"的真凶: hook FacingClass::SetDesired(0x4C9220, 开头 8B542404 668B01 = 7字节)。
// DKT 实测: 牛开进卸矿格后 mission16 一启动就被人 SetDesired(0x4000) 原地180° -> 这里记录调用者返回地址,
// 与 DKT 的帧号对上 -> ret 地址就是第二处强制点, 再去反编译里读它、打掉它。
// R = Syringe 寄存器块: +0x14=原ESP(栈顶=返回地址, +4=DirStruct*参数), +0x20=ECX(this=FacingClass*)。
DEFINE_HOOK(0x004C9220, NexGen_SetDesiredTrace, 0x7) {
  uint32_t* Rd = reinterpret_cast<uint32_t*>(R);
  uint32_t esp = Rd[0x14 / 4];
  uint16_t des = **reinterpret_cast<uint16_t**>(esp + 4);
  if (des == 0x4000) {                       // 只记"设成正东"的(卸矿强制朝向)
    static long n = 0;
    if (n++ < 400) {
      uint32_t ret1 = *reinterpret_cast<uint32_t*>(esp);
      // ret1==0x4B0F0F -> 调用者是 Do_Turn 薄封装(sub_4B0EF0, __stdcall 2参: 进入时栈=ret,a1,a2;
      // 它 push &a2 后调 SetDesired -> 我们看到的 esp 顶=ret1, +4=&a2 ...原封装的 ret 在 esp+8)。
      uint32_t ret2 = *reinterpret_cast<uint32_t*>(esp + 8);
      nxlog("SDT f=%ld ret=0x%08X ret2=0x%08X unit?=%05X", (long)Unsorted::CurrentFrame,
            ret1, ret2, (unsigned)((Rd[0x20 / 4] - 0x388) & 0xFFFFF));
    }
  }
  return 0U;   // 续跑(只记录)
}
#endif

// The first house can enter its selector before the first base tick. Use
// the same control predicate from the configured takeover frame, without
// advancing economy initialization or touching human / observer commands.
static bool nx_automatic_selector(HouseClass* house) {
  return g_ret_stub && (g_ai_disabled || int(Unsorted::CurrentFrame)>=AI_GRACE_FRAMES)
      && nxsellctl::ai(house);
}

// Skip only the engine's choice of what to build. The extension's existing
// "already queued" return value leaves normal factory completion intact.
static uint32_t nx_auto_production(void* R,unsigned category) {
  nexgen_init_once();
  auto* regs=static_cast<NxSyringeRegs*>(R);
  // Phobos supplies its own vehicle/naval selection at both House AI
  // dispatch sites. There the caller still holds the house in ESI.
  const bool vehicleDispatch=regs->origin==0x4F90F0 || regs->origin==0x4F9250;
  auto* house=reinterpret_cast<HouseClass*>(vehicleDispatch ? regs->esi : regs->ecx);
  const bool block=nx_automatic_selector(house);
  static unsigned seen[3][2]{};
  if(house && unsigned(house->ArrayIndex)<32u){
    const unsigned mask=1u<<unsigned(house->ArrayIndex);
    if(!(seen[category][block]&mask)){
      seen[category][block]|=mask;
      nxlog("PRODUCTION selector f=%d house=%d q=%u managed=%d human=%d dispatch=%d",int(Unsorted::CurrentFrame),
          house->ArrayIndex,category,int(block),int(house->IsHumanPlayer),int(vehicleDispatch));
    }
  }
  if(!block)return 0U;
  regs->eax=15;
  if(vehicleDispatch)return regs->origin+7;
  return reinterpret_cast<uint32_t>(g_ret_stub);
}
// Register the selection points against the existing production callback.
// Syringe supplies the entry address, so the exported names and ordinals stay stable.
HOOK_SECTION_ENTRY(0x4F90F0, NexGen_SkipVehicleAI, 0x7);
HOOK_SECTION_ENTRY(0x4F9250, NexGen_SkipVehicleAI, 0x7);
HOOK_SECTION_ENTRY(0x4FEEE0, NexGen_SkipVehicleAI, 0x6);
HOOK_SECTION_ENTRY(0x4FF210, NexGen_SkipVehicleAI, 0x6);
DEFINE_HOOK(0x4FEA60, NexGen_SkipVehicleAI, 0x5) {
  const auto origin=static_cast<NxSyringeRegs*>(R)->origin;
  return nx_auto_production(R,origin==0x4FEEE0 ? 1u : origin==0x4FF210 ? 2u : 0u);
}

// Register before Ares' own selector. It can consume a charge and return
// without passing control to later callbacks on this same entry. Only skip
// automatic AI targeting. Player auto-fire, scripted events and explicit
// Fire_SW / ClickFire orders have their original routes.
DEFINE_HOOK(0x5098F0, NexGen_SkipSWAI, 0x5) {
  nexgen_init_once();
  auto* house=reinterpret_cast<HouseClass*>(static_cast<NxSyringeRegs*>(R)->ecx);
  const bool block=nx_automatic_selector(house);
  if (block) nx_close_ai_switches(house, "selector");
  static unsigned seen[2]{};
  if(house && unsigned(house->ArrayIndex)<32u){
    const unsigned mask=1u<<unsigned(house->ArrayIndex);
    if(!(seen[block]&mask)){
      seen[block]|=mask;
      nxlog("SUPER selector f=%d house=%d managed=%d human=%d", int(Unsorted::CurrentFrame),
          house->ArrayIndex,int(block),int(house->IsHumanPlayer));
    }
  }
  return block ? reinterpret_cast<uint32_t>(g_ret_stub) : 0U;
}

// ═══════════════════════════════════════════════════════════════════════════
#include "funds_overlay.hpp"

// DLL entry
// ═══════════════════════════════════════════════════════════════════════════

BOOL APIENTRY DllMain(HINSTANCE, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_DETACH) {
    // Tell an already-connected Python client that this mapping is no longer serviceable before
    // tearing the view down. InterlockedExchange also provides the required cross-process barrier.
    if (g_shm) InterlockedExchange(
        reinterpret_cast<volatile LONG*>(&g_shm->nexgen_ready), 0);
    if (g_shm)     { UnmapViewOfFile(g_shm); g_shm = nullptr; }
    if (g_hMap)    { CloseHandle(g_hMap); g_hMap = nullptr; }
    if (g_logfile) { fclose(g_logfile); g_logfile = nullptr; }
  }
  return TRUE;
}
