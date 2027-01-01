#pragma once
#include "dialogue_model.hpp"
#include <MessageListClass.h>
#include <TextLabelClass.h>

// The game owns every pointer used below. Never retain any over a frame
// boundary. No outbound game events, no command slots or simulation RNG.
namespace nxdialogue {
static bool configured=false, enabled=true, english=false, strong=true, diagnostics=false;
static bool hints=true,matchEvents=true,hintDone=false;
static int surrenderedAt[Seats]{};
inline void noteSurrender(int seat,int frame) noexcept {
    if(seat>=0 && seat<Seats)surrenderedAt[seat]=frame;
}
static Table conversation;
static int previousFrame=-1;
inline void configure(){
    std::ifstream file(".\\NexGen.ini",std::ios::binary);
    const auto settings=nxini::decode(std::string(std::istreambuf_iterator<char>(file),{}));
    auto get=[&](const char* key,const char* def){
        return nxini::lower(nxini::value(settings,"Chat",key,def));
    };
    auto on=[&](const char* key,const char* def){
        auto v=get(key,def);
        return v=="yes" || v=="on" || v=="true" || v=="1";
    };
    const auto room=nxini::lower(nxini::read("Settings","NexGenAIChat","true",".\\spawn.ini"));
    enabled=on("Enabled","yes") && (room=="true" || room=="yes" || room=="1" || room=="on");
    english=get("Language","zh")=="en";
    strong=on("StrongLanguage","yes");
    diagnostics=on("Diagnostics","no");
    hints=on("HotkeyHints","yes");
    matchEvents=on("MatchEvents","yes");
    hintDone=false;
    std::fill_n(surrenderedAt,Seats,Never);
    const auto str=nxini::read("Settings","Seed","0",".\\spawn.ini");
    auto seed=uint32_t(std::strtoul(str.c_str(),nullptr,10));
    conversation=Table(seed^0xa3b20657u);
    if(enabled) {
        std::ifstream phrases(".\\AIChat.ini",std::ios::binary|std::ios::ate);
        std::string text;
        if(phrases && phrases.tellg()>0 && phrases.tellg()<=1024*1024){
            phrases.seekg(0);
            text=nxini::decode(std::string(std::istreambuf_iterator<char>(phrases),{}));
        }
        int entries=corpus.load(text);
        nxlog("NCHAT AIChat.ini entries=%d",entries);
    }
    configured=true;
    if(diagnostics)nxlog("NCHAT config enabled=%d lang=%s strong=%d seed=%u hints=%d events=%d",
        int(enabled),english?"en":"zh",int(strong),unsigned(seed),int(hints),int(matchEvents));
}
// Resolve type IDs once per game. Read counters directly. Non-const
// CounterClass::GetItemCount may resize the game vector and must not be used.
static int specialties[Unknown]{};
template<class T> inline int typeIndex(const char* reg){
    auto* a=T::Array.get();
    for(int i=0;a && i<a->Count;++i)
        if(a->Items[i] && !_stricmp(a->Items[i]->ID,reg))return a->Items[i]->ArrayIndex;
    return -1;
}
inline bool present(const HouseClass& h,Nation n){
    if(n>=Unknown)return false;
    const auto& counter=n==France?h.ActiveBuildingTypes:n==Korea?h.ActiveAircraftTypes:
        (n==UK || n==Cuba || n==Iraq)?h.ActiveInfantryTypes:h.ActiveUnitTypes;
    int k=specialties[n];
    return k>=0 && k<counter.Capacity && counter.Items && counter.Items[k]>0;
}
// The engine passes the damage source separately from its house. Keep
// only direct, attributable hits. Never retain a game pointer or manufacture
// a kill from disappearing units. All string lookup happens at match start.
constexpr int TypeSlots=512;
static uint8_t callIndex[4][TypeSlots]{};
static Impact pending[Seats][Seats]{};
template<class T> inline void catalogue(int kind){
    auto& ids=callIndex[kind];
    std::fill_n(ids,TypeSlots,uint8_t(0));
    auto* a=T::Array.get();
    for(int i=0;a && i<a->Count;++i){
        auto* t=a->Items[i];
        if(!t || unsigned(t->ArrayIndex)>=TypeSlots)continue;
        for(int u=1;u<CallCount;++u)if(!_stricmp(t->ID,calls[u].reg)){
            ids[t->ArrayIndex]=uint8_t(u);break;
        }
    }
}
inline uint8_t unitCode(ObjectClass* o){
    if(!o)return 0;
    int k;
    switch(nxprimary::kind(o)){
        case AbstractType::Unit:k=0;break;
        case AbstractType::Infantry:k=1;break;
        case AbstractType::Aircraft:k=2;break;
        case AbstractType::Building:k=3;break;
        default:return 0;
    }
    auto* u=static_cast<TechnoClass*>(o);
    if(!u->Owner || u->Disguised || u->CloakState!=CloakState::Uncloaked)return 0;
    using TypeFn=TechnoTypeClass* (__thiscall*)(TechnoClass*);
    auto* type=nxsellctl::vt<TypeFn>(u,0x84)(u);
    if(!type)return 0;
    const int id=k==0?static_cast<UnitTypeClass*>(type)->ArrayIndex:
                 k==1?static_cast<InfantryTypeClass*>(type)->ArrayIndex:
                 k==2?static_cast<AircraftTypeClass*>(type)->ArrayIndex:
                      static_cast<BuildingTypeClass*>(type)->ArrayIndex;
    return unsigned(id)<TypeSlots?callIndex[k][id]:0;
}
inline bool listening() noexcept{
    return configured && enabled && conversation.ready && !conversation.finished;
}
inline void impact(ObjectClass* source,ObjectClass* target,HouseClass* credit) noexcept{
    const auto a=unitCode(source);
    if(!a)return;
    auto* u=static_cast<TechnoClass*>(source);
    if(u->Target!=target || (credit && credit!=u->Owner))return;
    const auto b=unitCode(target);
    if(!b)return;
    HouseClass* victim=static_cast<TechnoClass*>(target)->Owner;
    const int i=u->Owner->ArrayIndex,j=victim->ArrayIndex;
    if(unsigned(i)>=Seats || unsigned(j)>=Seats || i==j ||
       (u->Owner->Allies.data&(1u<<j)) || (victim->Allies.data&(1u<<i)))return;
    auto& slot=pending[i][j];
    Impact hit{a,b,int(Unsorted::CurrentFrame)};
    if(!slot || hit.important() || !slot.important())slot=hit;
}
inline Snapshot read(int f,HouseClass* (&seats)[Seats]){
    Snapshot w;
    w.f=f;
    w.testMode=nxcheat::enabled;
    if(!conversation.ready){
        catalogue<UnitTypeClass>(0);catalogue<InfantryTypeClass>(1);
        catalogue<AircraftTypeClass>(2);catalogue<BuildingTypeClass>(3);
        for(auto& row:pending)for(auto& entry:row)entry={};
        specialties[US]=typeIndex<UnitTypeClass>("BFRT");
        specialties[Korea]=typeIndex<AircraftTypeClass>("BEAG");
        specialties[France]=typeIndex<BuildingTypeClass>("GTGCAN");
        specialties[Germany]=typeIndex<UnitTypeClass>("TNKD");
        specialties[UK]=typeIndex<InfantryTypeClass>("SNIPE");
        specialties[Libya]=typeIndex<UnitTypeClass>("DTRUCK");
        specialties[Iraq]=typeIndex<InfantryTypeClass>("DESO");
        specialties[Cuba]=typeIndex<InfantryTypeClass>("TERROR");
        specialties[Russia]=typeIndex<UnitTypeClass>("TTNK");
        specialties[Yuri]=typeIndex<UnitTypeClass>("DISK");
    }
    auto* houses=HouseClass::Array.get();
    if(!houses)return w;
    for(int n=0;n<houses->Count;++n){
        auto* h=houses->Items[n];
        if(!h || !h->Type || !h->Type->Multiplay || h->Type->MultiplayPassive || h->IsObserver())continue;
        const int i=h->ArrayIndex;
        if(i<0 || i>=Seats)continue;
        seats[i]=h;
        auto& b=w.h[i];
        b.ai=!h->IsHumanPlayer && (!nxnet::multiplayer || (i>=nxnet::players && i<nxnet::players+nxnet::aiCount));
        b.defeated=h->Defeated || h->IsLoser;
        b.winner=h->IsWinner && !b.defeated;
        // IsGameOver flickers before the native Destruct event takes effect.
        // Keep the prior contestant until defeat is actually confirmed.
        b.live=!b.defeated && (!h->IsGameOver || b.winner || conversation.prior.h[i].live);
        b.surrendered=b.defeated && f>=surrenderedAt[i] && f-surrenderedAt[i]<=60;
        if(diagnostics && conversation.prior.h[i].live &&
           (b.defeated || (b.winner && !conversation.prior.h[i].winner)))
            nxlog("NCHAT outcome f=%d seat=%d defeated=%d surrender=%d winner=%d",
                f,i,int(b.defeated),int(b.surrendered),int(b.winner));
        b.nation=country(h->Type->ID);
        b.specialty=present(*h,b.nation);
        b.allies=h->Allies.data;
        b.factories=h->CountWarfactories;
        b.miners=h->CountResourceGatherers;
        b.harvest=h->HarvestedCredits;
        b.blackout=h->PowerDrain>h->PowerOutput;
        b.navy=h->OwnedNavy;
        b.planes=h->OwnedAircraft;
        for(int j=0;j<Seats;++j){
            w.hits[i][j]=pending[i][j];pending[i][j]={};
            b.units[j]=h->KilledUnitsOfHouses[j];
            b.buildings[j]=h->KilledBuildingsOfHouses[j];
        }
    }
    for(const auto& r:nxcoord::active)if(r.house>=0 && r.house<Seats){
        auto& p=w.h[r.house];
        ++p.points;p.mark=r.id;p.follow=r.uid!=0;
    }
    return w;
}
struct Delivery {bool added=false,read=false,animated=false;};
inline Delivery post(HouseClass* h,const std::string& text){
    wchar_t line[150]{};
    if(text.empty() || MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.c_str(),-1,line,150)<=0)return {};
    auto* list=&MessageListClass::Instance.get();
    if(!list || list->MaxMessageCount<1 || list->IsEdit)return {};
    // YRpp's inline assembler is MSVC-specific. Use the project's explicit
    // thiscall convention. The last argument enables silent, instant
    // delivery when true. Keep the native notification and typing timer.
    using Add=TextLabelClass* (__thiscall*)(MessageListClass*,const wchar_t*,int,const wchar_t*,int,int,int,bool);
    const auto add=reinterpret_cast<Add>(0x5D3BA0);
    auto* label=add(list,nullptr,0,line,h->ColorSchemeIndex,0x4046,225,false);
    Delivery d{label!=nullptr,false,label && label->Animate};
    if(diagnostics)for(const auto& buf:list->MessageBuffers)
        if(!std::wcsncmp(buf,line,150)){d.read=true;break;}
    return d;
}
// Local UI only. Consult the game's live command bindings after startup,
// including modifiers and overrides. Never edit a binding or advance RNG.
inline void openingHint(const Snapshot& w){
    if(hintDone || !hints || w.f<180 || w.f>600 || conversation.finished)return;
    auto* local=HouseClass::CurrentPlayer.get();
    if(diagnostics && w.f==180)
        nxlog("NCHAT startup local=%d player=%d observer=%d tactical=%d run=%d coord=%d",
              local?local->ArrayIndex:-1,int(local && local->IsHumanPlayer),int(local==HouseClass::Observer),
              int(nx_player_tactical_active(local)),int(nxrunfire::playerEnabled && nxrunfire::command.vtable),
              int(nxcoord::enabled && nxcoord::command.vtable));
    if(!local || local==HouseClass::Observer || !local->IsHumanPlayer ||
       local->Defeated || local->IsGameOver || local->IsLoser || local->IsWinner ||
       nx_player_tactical_active(local))return;
    int i=local->ArrayIndex;
    if(i<0 || i>=Seats || !w.h[i].live || w.f-conversation.heard[i]<64)return;
    for(const auto& q:conversation.replies)
        if(q.topic!=Nothing && (q.mask&(1u<<i)) && q.expiry>=w.f && q.due<=w.f+64)return;
    const auto* keys=reinterpret_cast<const IndexClass<int,nxrunfire::Command*>*>(0x87F680);
    if(!keys->IndexTable || keys->IndexCount<1)return;
    bool run=nxrunfire::playerEnabled && nxrunfire::command.vtable;
    bool coord=nxcoord::enabled && nxcoord::command.vtable;
    for(int j=0;j<keys->IndexCount && (run || coord);++j){
        const auto& b=keys->IndexTable[j];
        if(!(b.ID&0xff))continue;
        if(b.Data==&nxrunfire::command)run=false;
        if(b.Data==&nxcoord::command)coord=false;
    }
    if(diagnostics && (!run && !coord))nxlog("NCHAT bindings complete f=%d",w.f);
    if(!run && !coord){hintDone=true;return;}
    std::string text=english?"[NexGen] Unbound: ":"[NexGen] ";
    if(run)text+=english?"Run and Fire Target":"跑打点杀";
    if(run && coord)text+=english?" and ":"、";
    if(coord)text+=english?"AI Coordination":"AI协同";
    text+=english?". Set in Options > Controls.":"还没绑键，按 Esc 到「控制」里设置";
    const auto d=post(local,text);
    hintDone=d.added;
    if(diagnostics && hintDone)
        nxlog("NCHAT hint f=%d to=%d run=%d coord=%d read=%d animate=%d text=%s",
              w.f,i,int(run),int(coord),int(d.read),int(d.animated),text.c_str());
}
inline void display(const Snapshot& w,HouseClass* h,const Speech& s){
    if(!s || !h || (matchEvent(s.topic) && !matchEvents))return;
    auto* local=HouseClass::CurrentPlayer.get();
    if(!local)return;
    const int i=local->ArrayIndex;
    if(team(s.topic) && (i<0 || i>=Seats || local==HouseClass::Observer || local->Defeated ||
        !(s.audience&(1u<<i)) || !w.allies(s.speaker,i)))return;
    if(diagnostics && s.hit)
        nxlog("NCHAT contact f=%d impact=%d topic=%s from=%d other=%d a=%s b=%s",
            w.f,s.hit.frame,names[s.topic],s.speaker,s.other,calls[s.hit.attacker].reg,calls[s.hit.target].reg);
    const auto text=render(s,w.h[s.speaker].nation,english,strong);
    const auto d=post(h,text);
    if(diagnostics && d.added){
        nxlog("NCHAT line f=%d to=%d from=%d topic=%s row=%d level=%d style=%d/%d talk=%d mood=%d label=%d read=%d animate=%d text=%s",
            w.f,i,s.speaker,names[s.topic],s.variant,s.level,int(conversation.voices[s.speaker].main),
            int(conversation.voices[s.speaker].second),conversation.voices[s.speaker].talk,
            conversation.voices[s.speaker].mood,int(d.added),int(d.read),int(d.animated),text.c_str());
    }
}
inline void tick() noexcept{
    int f=int(Unsorted::CurrentFrame);
    if(f<previousFrame)configured=false;
    if(f==previousFrame)return;
    previousFrame=f;
    if(f<12 || f%12!=0 || (configured && !enabled) || !g_init_done || !g_ai_disabled)return;
    try{
        if(!configured)configure();
        if(!enabled || conversation.finished)return;
        HouseClass* seats[Seats]{};
        const auto view=read(f,seats);
        auto s=conversation.update(view);
        if(s)display(view,seats[s.speaker],s);
        openingHint(view);
    }catch(...){
        configured=true;enabled=false;
        nxlog("NCHAT disabled after local display failure");
    }
}
} // namespace nxdialogue
