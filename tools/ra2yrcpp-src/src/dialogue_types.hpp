#pragma once
// A value snapshot is the only input. The dialogue engine never sees command
// queues, the game RNG, player text, object pointers, map cells or targets.
#include <cstdint>
#include "dialogue_units.hpp"
#include <cstring>
#include <string>
#include <algorithm>

namespace nxdialogue {
constexpr int Seats=8, Never=-1000000;
enum Style { Calm, Kind, Wit, Heat, Show, Dry, Scout, Sunny, Quiet, Buzz, Styles, Any=Styles };
enum Nation { US, Korea, France, Germany, UK, Libya, Iraq, Cuba, Russia, Yuri, Unknown };
struct Country {
    const char *reg, *zh, *en;
    Style primary, secondary;
};
inline constexpr Country countries[]={
    {"Americans","美国","USA",Kind,Buzz}, {"Alliance","韩国","Korea",Show,Scout},
    {"French","法国","France",Calm,Dry}, {"Germans","德国","Germany",Scout,Calm},
    {"British","英国","UK",Dry,Quiet}, {"Africans","利比亚","Libya",Wit,Heat},
    {"Arabs","伊拉克","Iraq",Scout,Heat}, {"Confederation","古巴","Cuba",Sunny,Wit},
    {"Russians","苏俄","Russia",Show,Kind}, {"YuriCountry","尤里","Yuri",Dry,Quiet},
    {"","电脑","AI",Calm,Sunny}
};
inline Nation country(const char* id) {
    for(int i=0;i<Unknown;++i) if(!std::strcmp(id,countries[i].reg))return Nation(i);
    return Unknown;
}
inline constexpr int willingness[]={34,68,74,64,78,52,48,65,17,95};
enum Topic {
    // Public banter. Named encounters are restricted to a direct duel.
    Hello,Welcome,Dare,Retort,LastWord,Duel,Rebound,HotStreak,
    Poker,Counter,MinersTalk,MinersAnswer,Groups,GroupsAnswer,Marathon,Bye,
    Dogs,DogsAnswer,Bridge,BridgeAnswer,Rules,RulesAnswer,FirstGame,FirstAnswer,Hotkeys,HotkeysAnswer,SuperPick,SuperAnswer,Colors,ColorAnswer,Walls,WallsAnswer,Maps,MapsAnswer,Pain,PainAnswer,Capture,CaptureAnswer,Favorites,FavoriteAnswer,Crate,CrateAnswer,
    RepairTalk,RepairAnswer,ParaTalk,ParaAnswer,SpyTalk,SpyAnswer,QueueTalk,QueueAnswer,SellTalk,SellAnswer,
    Yield,AllyYield,RivalYield,Knockout,Victory,TeamVictory,WinByYield,Concede,Outplayed,
    Clash,Poke,MineDuel,BaseDuel,Mirror,ClashReply,TestMode,
    // Only the speaker and mutual allies may see the remaining topics.
    Rally,Escort,Switch,Again,Clear,Pair,AfterWin,AfterLoss,
    Factory,Fleet,Planes,Income,Signature,PowerOut,PowerBack,Miner,Reopen,
    Hit,HitAgain,Hold,Help,Thanks,Share,Cheer,Loss,Trade,Breakthrough,
    Combo,Battered,Rebuild,NoFactory,
    RallyReply,PowerReply,MinerReply,HitReply,LossReply,WinReply,ThanksReply,
    UnitHit,UnitFire,MinerUnderFire,StructureHit,UnitReply,
    Topics,Nothing=Topics
};
inline constexpr const char* names[]={
    "hello","welcome","dare","retort","last_word","duel","rebound","streak",
    "poker","counter","miners_talk","miners_answer","groups","groups_answer","marathon","bye",
    "dogs","dogs_answer","bridge","bridge_answer","rules","rules_answer","first_game","first_answer","hotkeys","hotkeys_answer","super_pick","super_answer","colors","color_answer","walls","walls_answer","maps","maps_answer","pain","pain_answer","capture","capture_answer","favorites","favorite_answer","crate","crate_answer",
    "repair_talk","repair_answer","para_talk","para_answer","spy_talk","spy_answer","queue_talk","queue_answer","sell_talk","sell_answer",
    "yield","ally_yield","rival_yield","knockout","victory","team_victory","win_by_yield","concede","outplayed",
    "clash","poke","mine_duel","base_duel","mirror","clash_reply","test_mode",
    "rally","escort","switch","again","clear","pair","after_win","after_loss",
    "factory","fleet","planes","income","signature","power_out","power_back","miner","reopen",
    "hit","hit_again","hold","help","thanks","share","cheer","loss","trade","breakthrough",
    "combo","battered","rebuild","no_factory",
    "rally_reply","power_reply","miner_reply","hit_reply","loss_reply","win_reply","thanks_reply",
    "unit_hit","unit_fire","miner_under_fire","structure_hit","unit_reply"
};
static_assert(sizeof(names)/sizeof(*names)==Topics);
inline bool matchEvent(Topic t){return t==Bye || (t>=Yield && t<=Outplayed);}
inline bool named(Topic t){return (t>=Clash && t<=ClashReply) || (t>=UnitHit && t<=UnitReply);}
inline bool team(Topic t){return t>=Rally;}
inline bool marker(Topic t){return t>=Rally && t<=AfterLoss;}
struct Seat {
    bool live=false, ai=false;
    bool defeated=false, surrendered=false, winner=false;
    Nation nation=Unknown;
    unsigned allies=0;
    int factories=0, miners=0, navy=0, planes=0, harvest=0;
    bool blackout=false, specialty=false;
    int units[Seats]{}, buildings[Seats]{}; // cumulative credited kills per opponent
    unsigned mark=0;
    bool follow=false;
    int points=0;
};
struct Snapshot {
    bool testMode=false;
    int f=0;
    Seat h[Seats]{};
    Impact hits[Seats][Seats]{}; // source, victim. Only direct positive damage.
    bool allies(int i,int j)const{
        return i>=0 && i<Seats && j>=0 && j<Seats && i!=j &&
            h[i].live && h[j].live && (h[i].allies&(1u<<j)) && (h[j].allies&(1u<<i));
    }
    unsigned audience(int i)const{
        unsigned result=1u<<i;
        for(int j=0;j<Seats;++j)if(allies(i,j))result|=1u<<j;
        return result;
    }
};
struct Random {
    uint32_t x=1;
    unsigned pick(unsigned n) {
        x^=x<<13; x^=x>>17; x^=x<<5;
        return n?x%n:0;
    }
    bool chance(int p){return p>0 && (p>=100 || int(pick(100))<p);}
};
struct Voice {
    Style main=Calm,second=Kind;
    int talk=40, mood=0, spoken=Never, pause=0, nextIdle=0;
    int won=Never, lost=Never, raid=Never, hurt=Never, settle=Never;
    int lastContact=Never,unitSpoken=Never;
    int power=Never, mine=Never, vent=Never;
    int last[Topics], credit[Seats]{}, grudge[Seats]{}, raidedBy[Seats]{};
    int signals[Seats]{}, marksAt[Seats]{}, fights[Seats]{};
    int enemy=-1;
    int gained[3]{Never,Never,Never}, dropped[3]{Never,Never,Never};
    bool hadFactory=false;
    bool air=false,sea=false,income=false,marathon=false,special=false;
    Voice(){std::fill_n(last,int(Topics),Never);}
    bool has(Style style)const{return main==style || second==style;}
};
struct Speech {
    Topic topic=Nothing;
    int speaker=-1, other=-1, weight=0;
    unsigned audience=0;
    int variant=-1, lead=-1, level=1, tail=-1;
    uint32_t wording=1;
    Impact hit{};
    explicit operator bool()const{return topic!=Nothing;}
};
struct Line {
    Topic topic;
    Style style;
    int level;
    const char* zh;
    const char* en;
    Nation home=Unknown;
    const char *mildZh=nullptr, *mildEn=nullptr;
    const char *requiresSource=nullptr, *requiresTarget=nullptr;
};
} // namespace nxdialogue
