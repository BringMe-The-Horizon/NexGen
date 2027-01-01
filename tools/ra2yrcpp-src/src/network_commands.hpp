#pragma once
// Game events are the only authority for commands in a multiplayer match.
// In particular, never turn a local IPC receipt or a wall-clock deadline
// into a simulation change. YR ships 24 bytes for type 5 (0x8208EC[5]),
// without the type-4 coalescing of consecutive orders. A normal MEGAMISSION_F
// has a target RTTI at byte 4. Only our versioned non-RTTI tag is reserved.
namespace nxnet {
#pragma pack(push,1)
struct Order {
    uint16_t magic;
    uint16_t sequence;
    uint8_t version;
    uint8_t command;
    uint8_t flags; // low three bits are an absolute multiplayer house index
    int8_t operation;
    uint32_t subject, argument;
    int32_t x, y;
};
#pragma pack(pop)
static_assert(sizeof(Order)==24);
constexpr uint16_t Magic=0x584E;
constexpr uint8_t Version=0xD1, HasTarget=8, LiveHold=16, YardExit=32;
static int players=1, issuer=-1, aiCount=0;
static bool host=false;
static uint32_t published=0, count=0, digest=2166136261u;
#include "network_order_window.hpp"
static MissionWindow applied;
static PublishedSlots wire;
static bool traceOrders=false;
static Order inflight[NX_MAX_SLOTS]{};
static bool received[NX_MAX_SLOTS]{};
static std::vector<Order> inbox;
inline void init() {
    std::ifstream f(".\\spawn.ini",std::ios::binary);
    const auto ini=nxini::decode(std::string(std::istreambuf_iterator<char>(f),{}));
    const auto setting=[&ini](const char* key,const char* fallback) {
        return nxini::value(ini,"Settings",key,fallback);
    };
    players=std::atoi(setting("PlayerCount","1").c_str());
    if(players<2)return;
    multiplayer=true;
    traceOrders=std::getenv("NX_CAPTURE")!=nullptr;
    aiCount=std::atoi(setting("AIPlayers","0").c_str());
    auto role=nxini::lower(setting("Host","false"));
    host=role=="true" || role=="yes" || role=="1";
    issuer=std::atoi(setting("NexGenHostHouse","-1").c_str());
    auto* local=HouseClass::CurrentPlayer.get();
    nxlog("NXMP v1 role=%s humans=%d ai=%d host=%d local=%d",host?"host":"peer",
          players,aiCount,issuer,local?local->ArrayIndex:-1);
    if(!local || issuer<0 || issuer>=players || players+aiCount>8 ||
       host!=(local->ArrayIndex==issuer)) {
        host=false;
        nxlog("NXMP ERROR invalid host metadata; no IPC orders allowed");
    }
}
inline bool managed(int h) {
    if(h<players || h>=players+aiCount || h>=8)return false;
    auto* owner=nx_resolve_house(h);
    return owner && owner->Type && !owner->Type->MultiplayPassive &&
           !owner->IsHumanPlayer && !owner->IsInPlayerControl && !owner->Defeated && !owner->IsGameOver;
}
template<class T> inline T* findId(const DynamicVectorClass<T*>* array,uint32_t id) {
    if(array && id)for(int i=0;i<array->Count;++i) {
        auto* obj=array->Items[i];
        if(obj && obj->UniqueID==id)return obj;
    }
    return nullptr;
}
inline ObjectClass* targetAt(uint32_t ptr) {
    if(auto* t=nx_live_techno(ptr))return t;
    auto* a=TerrainClass::Array.get();
    if(a)for(int i=0;i<a->Count;++i)if(a->Items[i] && unsigned(a->Items[i])==ptr)return a->Items[i];
    return nullptr;
}
inline bool mission(int op) {
    return (op>=1 && op<=32) || (op>=0x71 && op<=0x7e && op!=0x7c) || op==NxEndOreEscape;
}
inline bool encode(const NxCmdSlot& s,uint16_t seq,Order& w) {
    if(!managed(s.house_index) || s.rtti_id<-1 || s.rtti_id>127)return false;
    w={Magic,seq,Version,s.cmd,uint8_t(s.house_index),int8_t(s.rtti_id),0,0,s.coord_x,s.coord_y};
    switch(s.cmd) {
        case NX_CANCEL:case NX_PRODUCE:case NX_PLACE:case NX_DELIVER:
            if(!nx_production_type(&s))return false;
            w.subject=s.heap_id;
            w.argument=s.is_naval;
            if(s.cmd==NX_CANCEL) {
                auto* t=nx_live_techno(s.object_ptr);
                if(!t || t->UniqueID!=uint32_t(s.coord_x))return false;
            }
            return true;
        case NX_SPECIAL:
            if(s.rtti_id==3) {
                auto* car=nx_live_techno(s.object_ptr);
                if(!car || !car->Owner || car->Owner->ArrayIndex!=s.house_index ||
                   car->UniqueID!=unsigned(s.heap_id) || car->Passengers.NumPassengers!=1)return false;
                auto* man=car->Passengers.FirstPassenger;
                if(!man || unsigned(man)!=s.type_ptr || man->UniqueID!=unsigned(s.coord_z) ||
                   man->Transporter!=car || man->Owner!=car->Owner)return false;
            }
            w.subject=s.heap_id;
            w.argument=s.coord_z;
            return true;
        case NX_MISSION:case NX_DEPLOY:case NX_SELL:case NX_REPAIR: {
            auto* t=nx_live_techno(s.object_ptr);
            if(!t || !t->Owner || t->Owner->ArrayIndex!=s.house_index)return false;
            if((s.cmd==NX_MISSION || s.cmd==NX_DEPLOY) && nx_gas_owned(t))return false;
            w.subject=t->UniqueID;
            if(s.cmd==NX_DEPLOY && ((s.heap_id && unsigned(s.heap_id)!=w.subject) ||
               (s.rtti_id && (!s.heap_id || s.rtti_id<1 || s.rtti_id>2))))return false;
            if(s.cmd!=NX_MISSION)return true;
            if(!mission(s.rtti_id) || (s.heap_id && unsigned(s.heap_id)!=w.subject))return false;
            if(s.rtti_id==NxEndOreEscape && (!s.heap_id || s.type_ptr || !nx_ore_token(unsigned(s.is_naval)) ||
                    s.coord_x || s.coord_y || s.coord_z))return false;
            // A yard escape has a facility ID, not a target pointer. The
            // guard must survive delivery so each peer checks its current state.
            if(s.coord_z==NxYardExit) {
                if(s.rtti_id!=0x77 || !s.heap_id || !s.is_naval || s.type_ptr)return false;
                w.flags|=YardExit;
            }
            if(s.coord_z==0x484F4C44)w.flags|=LiveHold;
            if(s.type_ptr) {
                auto* target=targetAt(s.type_ptr);
                if(!target || (s.is_naval && unsigned(s.is_naval)!=target->UniqueID))return false;
                w.flags|=HasTarget;
                w.argument=target->UniqueID;
            } else w.argument=s.is_naval; // includes the sentry hold-fire marker
            return true;
        }
        default:return false; // local WATCH leases never cross the network
    }
}
inline bool decode(const Order& w,NxCmdSlot& s) {
    s.house_index=w.flags&7;
    if(!managed(s.house_index) || (w.flags&0xc0))return false;
    if((w.flags&YardExit) && (w.command!=NX_MISSION || w.operation!=0x77 ||
            (w.flags&(HasTarget|LiveHold)) || !w.subject || !w.argument))return false;
    s.cmd=w.command;
    s.rtti_id=w.operation;
    s.coord_x=w.x;s.coord_y=w.y;
    switch(s.cmd) {
        case NX_CANCEL:case NX_PRODUCE:case NX_PLACE:case NX_DELIVER: {
            s.heap_id=int(w.subject);
            s.is_naval=int(w.argument);
            auto* type=nx_production_type(&s);
            if(!type || w.argument>1)return false;
            if(s.cmd==NX_PLACE && (s.rtti_id!=int(AbstractType::BuildingType) ||
                unsigned(w.x)>=512*256 || unsigned(w.y)>=512*256))return false;
            if(s.cmd==NX_DELIVER && s.rtti_id==int(AbstractType::BuildingType))return false;
            s.type_ptr=unsigned(type);
            if(s.cmd==NX_CANCEL) {
                auto* product=findId(TechnoClass::Array.get(),uint32_t(w.x));
                if(!product)return false;
                s.object_ptr=unsigned(product);
            }
            return true;
        }
        case NX_SPECIAL:
            s.heap_id=int(w.subject);s.coord_z=int(w.argument);
            if(s.rtti_id==3 || s.rtti_id==4) {
                if(!w.subject || !w.argument || w.x<0 || w.y<0 || (w.flags&~7))return false;
                if(s.rtti_id==4)return true;
                auto* car=findId(TechnoClass::Array.get(),w.subject);
                if(!car || !car->Owner || car->Owner->ArrayIndex!=s.house_index ||
                   car->Passengers.NumPassengers!=1)return false;
                auto* man=car->Passengers.FirstPassenger;
                if(!man || man->UniqueID!=w.argument || man->Transporter!=car || man->Owner!=car->Owner)return false;
                s.object_ptr=unsigned(car);s.type_ptr=unsigned(man);
                return true;
            }
            return s.rtti_id>=0 && s.rtti_id<=2 && s.heap_id>=0;
        case NX_MISSION:case NX_DEPLOY:case NX_SELL:case NX_REPAIR: {
            auto* unit=findId(TechnoClass::Array.get(),w.subject);
            if(!unit || !unit->Owner || unit->Owner->ArrayIndex!=s.house_index)return false;
            if((s.cmd==NX_MISSION || s.cmd==NX_DEPLOY) && nx_gas_owned(unit))return false;
            s.object_ptr=unsigned(unit);
            if(s.cmd==NX_DEPLOY){
                if(w.operation<0 || w.operation>2)return false;
                s.heap_id=int(w.subject);
            }
            if(s.cmd!=NX_MISSION)return s.cmd!=NX_REPAIR || (s.rtti_id>=-1 && s.rtti_id<=1);
            if(!mission(s.rtti_id))return false;
            if(s.rtti_id==NxEndOreEscape && (!w.subject || !nx_ore_token(w.argument) ||
                    (w.flags & (HasTarget|LiveHold|YardExit)) || w.x || w.y))return false;
            s.heap_id=int(w.subject);s.is_naval=int(w.argument);
            if(w.flags&YardExit)s.coord_z=NxYardExit;
            if(w.flags&LiveHold)s.coord_z=0x484F4C44;
            if(w.flags&HasTarget) {
                ObjectClass* target=findId(TechnoClass::Array.get(),w.argument);
                // Only regular Attack and StandAttack may target trees.
                if(!target && (w.operation==1 || w.operation==0x76))
                    target=findId(TerrainClass::Array.get(),w.argument);
                if(!target)return false;
                s.type_ptr=unsigned(target);
            }
            return true;
        }
        default:return false;
    }
}
inline bool event(const NxEventClass* e) {
    if(!e || e->Type!=5)return false;
    Order w{};
    std::memcpy(&w,e->Data.SpaceGap,sizeof(w));
    if(w.magic!=Magic || w.version!=Version)return false;
    if(multiplayer && e->HouseIndex==issuer && issuer>=0 && issuer<players)
        inbox.push_back(w);
    else nxlog("NXMP rejected issuer=%d expected=%d",int(e->HouseIndex),issuer);
    return true;
}
// Do not advance read_pos while any earlier event is in the lockstep queue.
// This prevents Python from recycling an in-flight slot even after a timeout.
inline void release() {
    auto rp=g_shm->read_pos;
    while(rp!=published && received[rp%NX_MAX_SLOTS]) {
        received[rp%NX_MAX_SLOTS]=false;
        ++rp;
    }
    MemoryBarrier();
    g_shm->read_pos=rp;
}
inline void finish(uint32_t pos,int status,int result) {
    auto& s=g_shm->slots[pos%NX_MAX_SLOTS];
    s.result=result;
    MemoryBarrier();
    s.status=uint8_t(status);
    received[pos%NX_MAX_SLOTS]=true;
}
inline void publish() {
    const uint32_t wp=g_shm->write_pos;
    if(wp-g_shm->read_pos>NX_MAX_SLOTS || wp-published>NX_MAX_SLOTS) {
        nxlog("NXMP ERROR corrupt IPC cursors");
        return;
    }
    // Leave the majority of the engine queue available for real player input.
    for(int n=0;n<12 && published!=wp && EventClass::OutList->Count<48;++n) {
        const uint32_t i=published%NX_MAX_SLOTS;
        auto& s=g_shm->slots[i];
        auto& w=inflight[i];
        if(!encode(s,wire.sequence,w)) {
            nxlog("NXMP stale/invalid before send seq=%u h=%d cmd=%u op=%d",published,s.house_index,unsigned(s.cmd),s.rtti_id);
            finish(published++,NX_ERROR,-31);
            continue;
        }
        NxEventClass e{};
        e.Type=5;e.HouseIndex=int8_t(issuer);
        std::memcpy(e.Data.SpaceGap,&w,sizeof(w));
        if(!EventClass::AddEvent(*reinterpret_cast<const EventClass*>(&e),int(timeGetTime())))break;
        if(traceOrders)nxlog("NXMP published slot=%u seq=%u",published,unsigned(w.sequence));
        wire.record(published);
        ++published;
    }
    release();
}
inline void tick() {
    if(!multiplayer || (aiCount>0 && !g_ai_disabled))return;
    const int frame=int(Unsorted::CurrentFrame);
    // Re-establish the host's order within this tick only. Across ticks
    // never stall the engine or delay a new order waiting for a predecessor.
    if(inbox.size()>1)std::sort(inbox.begin(),inbox.end(),MissionWindow::earlier);
    for(const auto& w:inbox) {
        NxCmdSlot s{};
        if(!decode(w,s)) {s.status=NX_ERROR;s.result=-32;}
        else {
            const auto d=applied.check(w);
            if(d.stale) {
                s.status=NX_ERROR;s.result=-33;
                nxlog("NXMP superseded f=%d seq=%u by=%u h=%d uid=%u op=%d",frame,
                      unsigned(w.sequence),unsigned(d.replacement),s.house_index,w.subject,int(w.operation));
            } else if(d.keepAim)nx_dispatch_keeping_aim(&s,d.keepAim);
            else nx_dispatch(&s);
        }
        applied.finish(w,s.status==NX_OK);
        ++count;
        for(size_t k=0;k<sizeof(w);++k)
            digest=(digest^reinterpret_cast<const unsigned char*>(&w)[k])*16777619u;
        digest=(digest^unsigned(frame)^unsigned(s.result))*16777619u;
        if(traceOrders || count<=24 || s.cmd!=NX_MISSION || s.status!=NX_OK)
            nxlog("NXMP exec f=%d seq=%u h=%d cmd=%d op=%d subject=%u arg=%u status=%d result=%d",frame,
                  unsigned(w.sequence),int(w.flags&7),int(w.command),int(w.operation),w.subject,w.argument,int(s.status),s.result);
        if(host && g_shm) {
            auto rp=g_shm->read_pos;
            auto pos=wire.position(w.sequence);
            if(pos-rp<published-rp && !std::memcmp(&w,&inflight[pos%NX_MAX_SLOTS],sizeof(w)))finish(pos,s.status,s.result);
            else nxlog("NXMP ERROR unmatched receipt seq=%u",unsigned(w.sequence));
        }
    }
    inbox.clear();
    if(aiCount>0 && host && g_shm)publish();
    if(frame%120==0)nxlog("NXMP sync f=%d count=%u digest=%08x crc=%08x tech=%d",frame,count,digest,
        unsigned(EventClass::CurrentFrameCRC.get()),TechnoClass::Array->Count);
}
} // namespace nxnet
