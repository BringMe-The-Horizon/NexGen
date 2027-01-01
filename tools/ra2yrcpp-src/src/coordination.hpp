#pragma once
// The built-in B beacon is a local UI object with a separate chat broadcast.
// Keep its visuals and selection/deletion. Only our explicitly armed clicks
// publish a second, ordered marker for the host AI (also when placed by a guest).
#include <RulesClass.h>
namespace nxcoord {
inline void confirmPlacement() {
    // The original beacon constructor skips its local EVA and cue in
    // skirmish (0x430CD4). Network modes already play both exactly once.
    if(!SessionClass::IsSkirmish())return;
    using Voice=void (__fastcall*)(const char*,int,int);
    using Sound=void (__fastcall*)(int,int,float,void*);
    reinterpret_cast<Voice>(0x752700)("EVA_BeaconPlaced",-1,-1);
    auto* rules=RulesClass::Instance.get();
    static_assert(offsetof(RulesClass,PlaceBeaconSound)==0x1CC);
    if(rules && rules->PlaceBeaconSound>=0)
        reinterpret_cast<Sound>(0x750920)(rules->PlaceBeaconSound,0x2000,1.f,nullptr);
}
using Command=nxrunfire::Command;
static Command command{};
static bool enabled=false, armed=false;
static uint32_t serial=0;
struct Local {
    void* token; int slot; NxCoordRow row;
};
static std::vector<Local> local;
static std::vector<NxCoordRow> outgoing;
// The beacon is local UI. Keep its address out of the ordered game event.
// While following, the AI sees a stable command ID and resolves the unit on
// every snapshot. Moving the display must never restart its whole plan.
struct Signal : NxCoordRow {
    int slot=-1;
    void* token=nullptr;
    int lastX=0,lastY=0;
    bool parked=false;
};
static std::vector<Signal> active;
static Local pending{};
static int lastFrame=-1;
constexpr uint8_t Protocol=0xD2;
constexpr uint16_t Magic=0x434e;

inline bool human(HouseClass* h) {
    return h && h->ArrayIndex>=0 && h->ArrayIndex<8 && h->IsHumanPlayer &&
        !h->Defeated && !h->IsGameOver && h!=HouseClass::Observer;
}
inline void** slots(int house) {
    // Beacon manager stores three native pointers per house, then total count.
    return reinterpret_cast<void**>(0x89C3B0)+3*house;
}
inline bool placing() { return *reinterpret_cast<const byte*>(0x87F7E8+0x11B4)!=0; }
inline void setMode(int on) {
    using Set=void (__thiscall*)(void*,int);
    reinterpret_cast<Set>(0x4AC960)(reinterpret_cast<void*>(0x87F7E8),on);
}
inline void observe() {
    // Never dereference a cached beacon pointer. The game owns and frees it.
    for(auto i=local.begin();i!=local.end();) {
        if(slots(i->row.house)[i->slot]==i->token) { ++i; continue; }
        auto gone=i->row;
        gone.x=gone.y=-1; gone.uid=0;
        outgoing.push_back(gone);
        i=local.erase(i);
    }
    if(!pending.row.id)return;
    auto* object=slots(pending.row.house)[pending.slot];
    if(object) {
        auto* pos=static_cast<CoordStruct*>(object);
        if(pos->X/256==pending.row.x && pos->Y/256==pending.row.y) {
            pending.token=object;
            local.push_back(pending);
            outgoing.push_back(pending.row);
            confirmPlacement();
        }
    }
    pending={};
}
inline void retire(const Local& old) {
    // Delete via the native selected-beacon command so allies see the removal
    // as well. Preserve selection of any different, ordinary beacon.
    void* saved[24]{};
    for(int i=0;i<24;++i) {
        auto* obj=static_cast<byte*>(slots(0)[i]);
        if(!obj)continue;
        if(obj[12]&2)saved[i]=obj;
        obj[12]=(obj[12]&~2u)|(obj==old.token?2:0);
    }
    using Remove=void (__thiscall*)(void*,int,int);
    reinterpret_cast<Remove>(0x4311C0)(slots(0),-1,-1);
    for(int i=0;i<24;++i)if(saved[i] && slots(0)[i]==saved[i])
        static_cast<byte*>(saved[i])[12]|=2;
}
static const char* __thiscall name(const Command*) { return "NexGenCoordinate"; }
static const wchar_t* __thiscall title(const Command*) { return L"AI协同"; }
static const wchar_t* __thiscall desc(const Command*) {
    return L"左键标记位置让电脑队友前往，标记自己的单位让坐标和队友一起跟随。选中坐标按 Del 取消。";
}
static void __thiscall execute(const Command*,int) {
    auto* h=HouseClass::CurrentPlayer.get();
    if(!enabled || !human(h) || *reinterpret_cast<int*>(0xA8B538))return;
    observe();
    if(armed && placing()){armed=false;setMode(0);return;}
    // Vanilla refuses to enter placement with all three slots in use.
    // Temporarily exempt our oldest slot for this UI check only. A cancelled
    // click must leave both existing signals and every normal B marker intact.
    void** spare=nullptr; void* token=nullptr;
    if(local.size()==2) {
        spare=slots(h->ArrayIndex)+local.front().slot;
        token=*spare; *spare=nullptr;
    }
    setMode(1);
    if(spare)*spare=token;
    armed=placing();
}
static void* table[]{
    reinterpret_cast<void*>(&nxrunfire::destroy),reinterpret_cast<void*>(&name),
    reinterpret_cast<void*>(&title),reinterpret_cast<void*>(0x536CC0),
    reinterpret_cast<void*>(&desc),reinterpret_cast<void*>(&nxrunfire::no),
    reinterpret_cast<void*>(&nxrunfire::onPress),reinterpret_cast<void*>(&nxrunfire::no),
    reinterpret_cast<void*>(&execute)
};
inline void registerCommand() {
    auto setting=nxini::read("AICoordination","Enabled","no");
    setting=nxini::lower(nxini::trim(setting.substr(0,setting.find(u8"；"))));
    enabled=nx_run_fire_hooks_ready() && (setting=="yes" || setting=="true" || setting=="on" || setting=="1");
    if(!enabled)return;
    auto* arr=CommandClass::Array.get();
    for(int i=0;i<arr->Count;++i)if(arr->Items[i]==reinterpret_cast<CommandClass*>(&command))return;
    command.vtable=table;
    auto* entry=&command;
    using Add=bool (__thiscall*)(void*,Command**);
    const bool ok=reinterpret_cast<Add>(0x538780)(arr,&entry);
    nxlog("NCOORD command registered=%d",int(ok));
}
inline void click(unsigned action,CellStruct* cell,TechnoClass* target) {
    if(!enabled)return;
    observe();
    if(!armed || !placing() || action!=unsigned(Action::PlaceBeacon))return;
    armed=false;
    auto* h=HouseClass::CurrentPlayer.get();
    if(!human(h) || !cell || !MapClass::Instance->TryGetCellAt(*cell))return;
    if(local.size()==2) {
        retire(local.front());
        observe();
        if(local.size()==2)return;
    }
    // PlaceBeacon can hide the hovered object. Resolve only our own mobile
    // unit in that exact cell, never a nearby friendly/enemy or a building.
    auto mobile=[h](TechnoClass* t) {
        if(!nxrunfire::living(t) || t->Owner!=h)return false;
        const auto k=nxprimary::kind(t);
        return k==AbstractType::Unit || k==AbstractType::Infantry || k==AbstractType::Aircraft;
    };
    if(!target) {
        auto* a=TechnoClass::Array.get();
        for(int i=0;i<a->Count;++i) {
            auto* t=a->Items[i];
            if(mobile(t) && t->Location.X/256==cell->X && t->Location.Y/256==cell->Y &&
               (!target || t->UniqueID<target->UniqueID))target=t;
        }
    }
    const int owner=h->ArrayIndex;
    for(int i=0;i<3;++i)if(!slots(owner)[i]) {
        if(!++serial)++serial;
        pending={nullptr,i,{owner,serial,cell->X,cell->Y,mobile(target)?uint32_t(target->UniqueID):0u}};
        break;
    }
    // Let the original click construct the beacon, including its terrain Z,
    // sound and ally notification. Observe success before sending an order.
}
inline bool event(const NxEventClass* e) {
    if(!e || e->Type!=5)return false;
    nxnet::Order w{};
    std::memcpy(&w,e->Data.SpaceGap,sizeof(w));
    if(w.magic!=Magic || w.version!=Protocol)return false;
    const int h=e->HouseIndex;
    if(!enabled || h<0 || h>=8 || !human(nx_resolve_house(h)) || !w.subject)return true;
    if(w.command>1 || (w.command && (w.x<0 || w.x>=512 || w.y<0 || w.y>=512 ||
        !MapClass::Instance->TryGetCellAt(CellStruct{short(w.x),short(w.y)}))))return true;
    // HouseIndex is the actual event issuer, never an address or a claimed
    // house in the payload. Players may only change their own entries.
    active.erase(std::remove_if(active.begin(),active.end(),[&](const NxCoordRow& r){
        return r.house==h && r.id==w.subject;
    }),active.end());
    if(w.command) {
        auto ours=[h](const NxCoordRow& r){return r.house==h;};
        if(std::count_if(active.begin(),active.end(),ours)>=2)
            active.erase(std::find_if(active.begin(),active.end(),ours));
        active.push_back({{h,w.subject,w.x,w.y,w.argument},int(w.flags)-1,nullptr,w.x,w.y});
    }
    nxlog("NCOORD f=%d house=%d id=%u set=%u cell=%d,%d follow=%u active=%u",
          int(Unsorted::CurrentFrame),h,w.subject,unsigned(w.command),w.x,w.y,w.argument,unsigned(active.size()));
    return true;
}
inline void follow(Signal& r,int frame) {
    if(!r.uid)return;
    auto* t=nxnet::findId(TechnoClass::Array.get(),r.uid);
    auto* owner=nx_resolve_house(r.house);
    if(!t || !owner || t->Owner!=owner || !t->IsAlive || t->Health<=0) {
        // Never follow a unit that changed sides, even if later recaptured.
        r.x=r.lastX; r.y=r.lastY; r.uid=0;
        return;
    }
    if(!nxrunfire::living(t)) {
        // Boarding or a temporary absence: wait at the last friendly cell.
        r.x=r.lastX; r.y=r.lastY; r.parked=true;
        return;
    }
    const auto k=nxprimary::kind(t);
    if(k!=AbstractType::Unit && k!=AbstractType::Infantry && k!=AbstractType::Aircraft) {
        r.uid=0;return;
    }
    const auto p=t->Location;
    if(p.X<0 || p.Y<0 || p.X>=512*256 || p.Y>=512*256 ||
        !MapClass::Instance->TryGetCellAt(CellStruct{short(p.X/256),short(p.Y/256)}))return;
    r.lastX=p.X/256; r.lastY=p.Y/256;
    r.parked=false;
    if(r.slot<0 || r.slot>=3)return;
    auto* obj=slots(r.house)[r.slot];
    if(!r.token) {
        // A remote beacon notification can arrive after the ordered event.
        // Bind only the original slot at the issued cell. The owner also
        // checks the local serial, including after rapid replacement.
        if(!obj)return;
        auto* coord=static_cast<CoordStruct*>(obj);
        if(owner==HouseClass::CurrentPlayer.get()) {
            if(std::none_of(local.begin(),local.end(),[&](const Local& l){
                return l.row.house==r.house && l.row.id==r.id && l.token==obj;
            }))return;
        }else if(coord->X/256!=r.x || coord->Y/256!=r.y)return;
        r.token=obj;
        nxlog("NCOORD bound f=%d h=%d id=%u slot=%d follow=%u",frame,r.house,r.id,r.slot,r.uid);
    }
    if(obj!=r.token || (owner==HouseClass::CurrentPlayer.get() &&
        std::none_of(local.begin(),local.end(),[&](const Local& l){return l.row.id==r.id&&l.token==obj;}))) {
        r.slot=-1; r.token=nullptr;return;
    }
    // Re-read the live slot and update position alone. Keep the selection,
    // text, sound, deletion and slot accounting owned by the native game.
    *static_cast<CoordStruct*>(obj)=p;
}
inline void tick() {
    if(!enabled)return;
    const int f=int(Unsorted::CurrentFrame);
    if(f<lastFrame){active.clear();local.clear();outgoing.clear();pending={};armed=false;}
    lastFrame=f;
    if(armed && !placing())armed=false;
    if(pending.row.id || !local.empty())observe();
    while(!outgoing.empty()) {
        const auto& r=outgoing.front();
        NxEventClass e{}; e.Type=5; e.HouseIndex=int8_t(r.house);
        uint8_t slot=0;
        if(r.uid)for(const auto& l:local)
            if(l.row.house==r.house && l.row.id==r.id)slot=uint8_t(l.slot+1);
        nxnet::Order w{Magic,0,Protocol,uint8_t(r.x>=0),slot,0,r.id,r.uid,r.x,r.y};
        std::memcpy(e.Data.SpaceGap,&w,sizeof(w));
        if(!EventClass::AddEvent(*reinterpret_cast<const EventClass*>(&e),int(timeGetTime())))break;
        outgoing.erase(outgoing.begin());
    }
    for(auto& r:active)follow(r,f);
    if(!g_shm || (nxnet::multiplayer && !nxnet::host))return;
    auto* view=reinterpret_cast<NxCoordTable*>(reinterpret_cast<NxFlightTable*>(g_shm+1)+1);
    InterlockedIncrement(&view->sequence);
    view->frame=f;view->count=0;
    for(const auto& r:active)if(human(nx_resolve_house(r.house))) {
        auto& row=view->rows[view->count++];row=r;
        if(r.parked)row.uid=0;
    }
    InterlockedIncrement(&view->sequence);
}
}

