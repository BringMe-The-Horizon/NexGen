#pragma once
#include "dialogue_types.hpp"
#include "dialogue_words.hpp"
#include <unordered_set>

namespace nxdialogue {
// A reply is an expiring intention, not a pre-rendered string. On a change
// of alliance, marker, or tactical situation we can discard the whole thread.
struct Reply {
    int due=0,expiry=0,from=-1,to=-1;
    Topic topic=Nothing;
    unsigned mask=0;
    int owner=-1;
    unsigned mark=0;
    Impact hit{};
};
struct PendingMarker {
    Topic topic=Nothing;
    int expiry=0;
    unsigned id=0;
};
struct Table {
    Random rng;
    Voice voices[Seats];
    Snapshot prior;
    bool ready=false,opened=false,finished=false;
    Speech departure;
    int openedAt=0, lastPublic=Never, lastTopic[Topics]{}, heard[Seats]{};
    int tailTimes[Tails]{};
    bool used[LineCount]{};
    // Owned by this match. At most two languages x two settings per row.
    // The body history is shared across speakers and channels. Selection
    // must not depend on the language or profanity setting of this client.
    std::unordered_set<std::string> spoken;
    Reply replies[Seats]{};
    Speech pick;
    int rank=0;
    PendingMarker requests[Seats][Seats]{};
    int lastLoss[Seats]{}, lastKill[Seats]{};
    explicit Table(uint32_t seed=1):rng{seed?seed:0x91e10da5u}{
        std::fill_n(lastTopic,int(Topics),Never);
        std::fill_n(heard,Seats,Never);
        std::fill_n(lastLoss,Seats,Never);
        std::fill_n(lastKill,Seats,Never);
        std::fill_n(tailTimes,int(Tails),Never);
    }
    void start(const Snapshot& w){
        prior=w; ready=true;
        openedAt=w.f+36+int(rng.pick(65));
        for(int i=0;i<Seats;++i){
            const auto& c=countries[w.h[i].nation];
            auto& p=voices[i];
            p.main=rng.chance(48)?(rng.chance(60)?c.primary:c.secondary):Style(rng.pick(Styles));
            do {p.second=rng.chance(25)?c.secondary:Style(rng.pick(Styles));}while(p.main==p.second);
            p.talk=(willingness[p.main]*3+willingness[p.second])/4+int(rng.pick(13))-6;
            p.hadFactory=w.h[i].factories>0;
            p.nextIdle=w.f+245+int(rng.pick(370))+3*(100-p.talk);
            p.settle=w.f+600;
        }
    }
    // On-screen space is shared. Never let seven personalities race to echo
    // the same incident. Unrelated teams have independent message budgets.
    bool busy(unsigned mask,int f,int gap)const{
        for(int h=0;h<Seats;++h)if((mask&(1u<<h)) && f-heard[h]<gap)return true;
        return false;
    }
    void offer(const Snapshot& w,int i,Topic t,int chance,int priority,int other=-1,
               unsigned limit=255,bool reply=false,Impact hit={}){
        const int f=w.f;
        auto& v=voices[i];
        if(!w.h[i].ai || (!w.h[i].live && t!=Bye))return;
        unsigned mask=team(t)?(w.audience(i)&limit):255;
        // An ally of mine might be hostile to the player whose beacon I
        // acknowledge. Never forward a third party's private signal to them.
        if(team(t) && other>=0 && (marker(t) || t==Thanks || t==Share || t==Cheer)){
            if(!w.allies(i,other))return;
            mask&=w.audience(other);
        }
        if(team(t) && !(mask & ~(1u<<i)))return;
        const bool urgent=named(t) || marker(t) || t==Help || t==Hit || t==Bye || t==Thanks;
        if(busy(mask,f,reply?64:urgent?72:96))return;
        if(f-v.spoken<(reply?80:marker(t)?72:urgent?98:v.pause))return;
        if(!reply && !urgent && !team(t) && f-lastPublic<178)return;
        if(f-v.last[t]<(marker(t)?72:reply?350:urgent?400:760))return;
        if(!team(t) && f-lastTopic[t]<(reply?275:560))return;
        if(team(t) && !reply){
            for(int j=0;j<Seats;++j)if((mask&(1u<<j)) && f-voices[j].last[t]<(marker(t)?72:urgent?144:425))return;
        }
        if(!rng.chance(chance) || !available(v,w.h[i].nation,t,f,hit))return;
        int r=priority*100+int(rng.pick(100));
        if(r>rank){rank=r;pick={t,i,other,priority,mask};pick.hit=hit;}
    }
    static Topic answer(Topic t){
        switch(t){
        case RepairTalk:return RepairAnswer;
        case ParaTalk:return ParaAnswer;
        case SpyTalk:return SpyAnswer;
        case QueueTalk:return QueueAnswer;
        case SellTalk:return SellAnswer;
        case SuperPick:return SuperAnswer;
        case Colors:return ColorAnswer;
        case Walls:return WallsAnswer;
        case Maps:return MapsAnswer;
        case Pain:return PainAnswer;
        case Capture:return CaptureAnswer;
        case Favorites:return FavoriteAnswer;
        case Crate:return CrateAnswer;
        case Dogs:return DogsAnswer;
        case Bridge:return BridgeAnswer;
        case Rules:return RulesAnswer;
        case FirstGame:return FirstAnswer;
        case Hotkeys:return HotkeysAnswer;
        case Hello:return Welcome;
        case Dare:return Retort;
        case Retort:return LastWord;
        case Poker:return Counter;
        case MinersTalk:return MinersAnswer;
        case Groups:return GroupsAnswer;
        case Rally:case Pair:case Switch:case Again:case AfterWin:case AfterLoss:return RallyReply;
        case PowerOut:return PowerReply;
        case Miner:return MinerReply;
        case Hit:case HitAgain:case Help:return HitReply;
        case Battered:case Loss:return LossReply;
        case Combo:case Trade:case Breakthrough:case Cheer:return WinReply;
        case Thanks:return ThanksReply;
        case Clash:case MineDuel:case BaseDuel:case Mirror:return ClashReply;
        case UnitHit:case MinerUnderFire:case StructureHit:return UnitReply;
        default:return Nothing;
        }
    }
    // Anyone can answer a casual room question. Taunts are for rivals only.
    static bool openReply(Topic t){
        return t==Welcome || t==MinersAnswer || t==GroupsAnswer || t==Counter ||
               t==DogsAnswer || t==BridgeAnswer || t==RulesAnswer || t==FirstAnswer || t==HotkeysAnswer ||
               t==SuperAnswer ||
               t==ColorAnswer ||
               t==WallsAnswer ||
               t==MapsAnswer ||
               t==PainAnswer ||
               t==CaptureAnswer ||
               t==FavoriteAnswer ||
               t==CrateAnswer || t==RepairAnswer || t==ParaAnswer ||
               t==SpyAnswer || t==QueueAnswer || t==SellAnswer;
    }
    void listen(const Snapshot& w){
        for(auto& q:replies){
            if(q.topic==Nothing || q.due>w.f)continue;
            int a=q.from,b=q.to;
            if(w.f>q.expiry || !w.h[a].live || !w.h[b].live || !w.h[b].ai ||
               (team(q.topic) && (!w.allies(a,b) || (w.audience(a)&q.mask)!=q.mask)) ||
               (!team(q.topic) && !openReply(q.topic) && w.allies(a,b)) ||
               (q.topic==ClashReply && !duel(w,a,b)) ||
               (q.topic==PowerReply && !w.h[a].blackout) ||
               (q.topic==MinerReply && w.h[a].miners>0) ||
               (q.owner>=0 && (w.h[q.owner].mark!=q.mark || !w.allies(a,q.owner) || !w.allies(b,q.owner))) ){
                q.topic=Nothing;
                continue;
            }
            unsigned allowed=q.mask;
            if(q.owner>=0)allowed&=w.audience(q.owner);
            offer(w,b,q.topic,100,named(q.topic)?8:7,a,allowed,true,q.hit);
        }
    }
    void respond(const Snapshot& w,const Speech& s){
        const auto next=answer(s.topic);
        if(next==Nothing)return;
        const int a=s.speaker;
        int b=-1,top=0;
        for(int j=0;j<Seats;++j){
            if(a==j || !w.h[j].ai || !w.h[j].live || w.f-voices[j].spoken<98)continue;
            if(team(next) && !(s.audience&(1u<<j)))continue;
            if(!team(next) && !openReply(next) && w.allies(a,j))continue;
            if((next==ThanksReply || next==LastWord || next==ClashReply) && j!=s.other)continue;
            if(next==RallyReply && !w.allies(j,s.other))continue;
            int score=voices[j].talk+int(rng.pick(70))+voices[j].credit[a]*3;
            if(score>top){b=j;top=score;}
        }
        if(b<0 || !rng.chance((next==LastWord?16:60)+voices[b].talk/2))return;
        const int due=w.f+66+int(rng.pick(47));
        Reply q{due,due+72,a,b,next,s.audience};
        q.hit=s.hit;
        if(next==RallyReply){q.owner=s.other;q.mark=w.h[q.owner].mark;}
        replies[b]=q;
    }
    void signals(const Snapshot& w,int i){
        auto& v=voices[i];
        for(int j=0;j<Seats;++j){
            auto& pending=requests[i][j];
            if(!w.allies(i,j) || w.h[j].ai){pending={};continue;}
            const auto& b=w.h[j];const auto& a=prior.h[j];
            if(a.mark!=b.mark){
                pending={};
                if(!b.mark){
                    if(v.signals[j] && rng.chance(40+v.talk/2))pending={Clear,w.f+120,0};
                }else if(b.points>=a.points){ // deleting the newest flag re-exposes an old one
                    Topic t=b.follow?Escort:Rally;
                    if(!b.follow && a.mark)t=b.points>a.points?Pair:Switch;
                    if(!b.follow && v.signals[j] && !a.mark){
                        t=Again;
                        if(w.f-v.marksAt[j]<1800){
                            if(v.won>v.marksAt[j] && v.won>v.lost)t=AfterWin;
                            if(v.lost>v.marksAt[j] && v.lost>v.won)t=AfterLoss;
                        }
                    }
                    v.marksAt[j]=w.f;
                    ++v.signals[j];
                    pending={t,w.f+120,b.mark};
                }
            }
            if(pending.topic==Pair && b.points!=2)pending={};
            if(pending.topic!=Nothing && pending.id==b.mark && pending.expiry>=w.f)
                offer(w,i,pending.topic,100,pending.topic==Clear?8:10,j);
        }
    }
    void economy(const Snapshot& w,int i){
        const auto& b=w.h[i];const auto& a=prior.h[i];auto& v=voices[i];
        if(b.blackout!=a.blackout){
            if(b.blackout){
                v.power=w.f;v.mood=std::max(-5,v.mood-1);
                offer(w,i,PowerOut,24+v.talk,6);
            }else if(v.power>Never && v.last[PowerOut]>=v.power)
                offer(w,i,PowerBack,65+v.talk/2,6);
        }
        if(a.miners>0 && !b.miners && b.nation!=Yuri && w.f-lastLoss[i]<32){
            v.mine=w.f;
            offer(w,i,Miner,55+v.talk,9);
        }
        if(b.miners>0 && a.miners==0 && v.mine>Never && v.last[Miner]>=v.mine)
            offer(w,i,Reopen,65+v.talk/2,6);
        if(!v.special && b.nation!=Unknown && b.specialty && !a.specialty){
            v.special=true;offer(w,i,Signature,42+v.talk,5);
        }
        if(!a.factories && b.factories>0){
            offer(w,i,v.hadFactory?Rebuild:Factory,19+v.talk/2,3);
            v.hadFactory=true;
        }else if(a.factories>0 && !b.factories)
            offer(w,i,NoFactory,35+v.talk/2,6);
        if(!v.sea && b.navy>a.navy){v.sea=true;offer(w,i,Fleet,v.talk,3);}
        if(!v.air && b.planes>a.planes){v.air=true;offer(w,i,Planes,v.talk,3);}
        if(!v.income && a.harvest<10000 && b.harvest>=10000){
            v.income=true;offer(w,i,Income,20+v.talk/2,2);
        }
    }
    static bool burst(int (&history)[3],int count,int f){
        if(count<=0)return false;
        const bool wasBusy=f-history[0]<=120;
        for(int k=0;k<std::min(3,count);++k){
            history[0]=history[1];history[1]=history[2];history[2]=f;
        }
        return !wasBusy && f-history[0]<=120;
    }
    void contact(const Snapshot& w,int i){
        auto& v=voices[i];
        const int f=w.f;
        int foe=-1,damage=0,score=0,target=-1,losses=0,kills=0;
        bool building=false,breach=false;
        for(int j=0;j<Seats;++j){
            if(i==j || w.allies(i,j) || !prior.h[j].live)continue;
            int du=w.h[j].units[i]-prior.h[j].units[i];
            int db=w.h[j].buildings[i]-prior.h[j].buildings[i];
            int ku=w.h[i].units[j]-prior.h[i].units[j];
            int kb=w.h[i].buildings[j]-prior.h[i].buildings[j];
            losses+=std::max(0,du);kills+=std::max(0,ku);
            if((du+db*3>damage && (!building || db>0)) || (db>0 && !building)){
                damage=du+db*3;foe=j;building=db>0;
            }
            if((ku+kb*3>score && (!breach || kb>0)) || (kb>0 && !breach)){
                score=ku+kb*3;target=j;breach=kb>0;
            }
        }
        if(burst(v.dropped,losses,f))offer(w,i,Battered,28+v.talk,8);
        if(burst(v.gained,kills,f))offer(w,i,Combo,24+v.talk,7);
        if(foe>=0){
            lastLoss[i]=f;
            if(f-v.lost>96 || building)v.mood=std::max(-5,v.mood-(building?2:1));
            bool repeat=v.grudge[foe]>0 && f-v.fights[foe]>240;
            if(f-v.lost>150 || building){
                v.grudge[foe]=std::min(8,v.grudge[foe]+1);
                if(building){
                    offer(w,i,v.raidedBy[foe]++?HitAgain:Hit,64+v.talk/2,9,foe);
                    v.raid=f;
                }else if(repeat && v.grudge[foe]>=3 && v.mood<=-2){
                    offer(w,i,Help,23+v.talk/2,7,foe);
                }else if(v.mood<=-2){
                    offer(w,i,Loss,15+v.talk/2,5,foe);
                }
                if(w.h[foe].live && (f-v.lost>500 || building))
                    offer(w,i,Duel,37+v.talk/2+(v.has(Heat)?12:0),4,foe);
            }
            v.fights[foe]=f;v.enemy=foe;v.lost=f;
        }
        if(target>=0){
            lastKill[i]=f;
            const bool swing=f-v.lost<800 && v.enemy==target && v.lost>v.won;
            if(f-v.won>96 || breach)v.mood=std::min(5,v.mood+(breach?2:1));
            if(breach)offer(w,i,Breakthrough,34+v.talk/2,6,target);
            if(swing){
                offer(w,i,Trade,10+v.talk/2,5,target);
                if(w.h[target].live)offer(w,i,Rebound,43+v.talk/2,5,target);
            }else if(f-v.won>200 && v.mood>=2 && w.h[target].live){
                offer(w,i,HotStreak,19+v.talk/2,3,target);
            }
            v.won=f;
        }
        if(v.enemy>=0 && !w.allies(i,v.enemy) && f-v.lost>0 && f-v.lost<500){
            for(int j=0;j<Seats;++j)if(w.allies(i,j)){
                int k=v.enemy;
                if(w.h[j].units[k]>prior.h[j].units[k] || w.h[j].buildings[k]>prior.h[j].buildings[k]){
                    if(v.hurt<v.lost){
                        v.hurt=f;v.credit[j]=std::min(6,v.credit[j]+1);
                        offer(w,i,v.credit[j]>1?Share:Thanks,25+v.talk,8,j);
                    }
                }
            }
        }
        if(f-v.raid>=840 && f-v.raid<852 && f-v.lost>=720 && std::max(v.last[Hit],v.last[HitAgain])>=v.raid)
            offer(w,i,Hold,v.talk,5);

    }
    static bool hostile(const Snapshot& w,int a,int b){
        return a!=b && w.h[a].live && w.h[b].live &&
            !(w.h[a].allies&(1u<<b)) && !(w.h[b].allies&(1u<<a));
    }
    static bool duel(const Snapshot& w,int a,int b){
        if(!hostile(w,a,b))return false;
        for(int k=0;k<Seats;++k)if(k!=a && k!=b && w.h[k].live)return false;
        return true;
    }
    void exchanges(const Snapshot& w,int i){
        auto& v=voices[i];
        for(int j=0;j<Seats;++j){
            if(!hostile(w,i,j))continue;
            for(int fire=0;fire<2;++fire){
                auto h=fire?w.hits[i][j]:w.hits[j][i];
                if(!h || h.frame<=prior.f || h.frame>w.f || w.f-h.frame>12)continue;
                v.lastContact=h.frame;
                // In a crowded game address only allies, and mention only
                // our own unit. In a duel both sides know the encounter.
                const bool both=duel(w,i,j);
                if(!both && w.audience(i)==(1u<<i))continue;
                const auto role=calls[h.target].role;
                const bool alert=!fire && h.important();
                if(w.f-v.unitSpoken<(alert?285:500+3*(100-v.talk)))continue;
                Topic t;
                if(fire)t=both?Poke:UnitFire;
                else if(role==Subject::Miner)t=both?MineDuel:MinerUnderFire;
                else if(role==Subject::Structure)t=both?BaseDuel:StructureHit;
                else if(!both)t=UnitHit;
                else t=h.attacker==h.target?Mirror:Clash;
                int interest=fire?(v.main==Show || v.main==Buzz || v.main==Wit):
                                  (v.main==Scout || v.main==Kind || v.main==Heat);
                int chance=(alert?52:14)+v.talk/2+interest*24;
                offer(w,i,t,chance,alert?9:6+interest,j,255,false,h);
            }
        }
    }
    void smalltalk(const Snapshot& w,int i){
        auto& v=voices[i];
        if(w.f<v.nextIdle || w.f-v.lastContact<240)return;
        // Eligibility is random and individual. A missed opportunity creates
        // no debt. Silence is always allowed, even with a full lobby.
        v.nextIdle=w.f+186+int(rng.pick(530))+3*(100-v.talk);
        if(w.f-v.spoken<210 || !rng.chance(14+v.talk))return;
        int rival=-1;
        for(int j=0;j<Seats;++j)
            if(i!=j && w.h[j].live && !w.allies(i,j) &&
               (rival<0 || v.grudge[j]>v.grudge[rival]))rival=j;
        if(rival<0)return;
        if(w.f>=13500 && !v.marathon){
            v.marathon=true;offer(w,i,Marathon,100,2);
        }else{
            // Give specific subjects a long room-wide cooldown. Rotate to
            // a different subject if a speaker has run out of fresh lines.
            constexpr Topic casual[]={Dogs,Bridge,Rules,FirstGame,Hotkeys,Groups,MinersTalk,
                                      SuperPick,Colors,Walls,Maps,Pain,Capture,Favorites,Crate,
                                      RepairTalk,ParaTalk,SpyTalk,QueueTalk,SellTalk};
            constexpr int count=int(sizeof(casual)/sizeof(*casual));
            int offset=int(rng.pick(count));
            const bool dare=rng.chance(v.has(Show)?60:37);
            const bool question=rng.chance(40);
            for(int k=0;k<count+2;++k){
                int n=question?(k+2)%(count+2):k;
                Topic t=n<2?((n==0)==dare?Dare:Poker):casual[(n-2+offset)%count];
                if(v.last[t]==v.spoken || w.f-lastTopic[t]<(n<2?560:9200))continue;
                if(!available(v,w.h[i].nation,t,w.f))continue;
                offer(w,i,t,100,2,rival);
                break;
            }
        }
    }
    bool available(const Voice& v,Nation nation,Topic t,int f,Impact hit={})const{
        for(int k=0;k<LineCount;++k)
            if(!used[k] && lines[k].topic==t && compatible(lines[k],v,nation,f,hit))return true;
        return false;
    }
    static std::string key(const Speech& s,Nation nation,bool english,bool strong){
        auto text=render(s,nation,english,strong);
        text.erase(0,text.find(": ")+2);
        // Ignore ASCII case, spaces and common punctuation in either locale.
        std::string out;
        for(size_t i=0;i<text.size();++i){
            unsigned char c=text[i];
            if(c>=128){
                if(!text.compare(i,3,"？") || !text.compare(i,3,"！") ||
                   !text.compare(i,3,"。") || !text.compare(i,3,"，")){i+=2;continue;}
            }else if(c>='A' && c<='Z')c+=32;
            else if(!(c>='a' && c<='z') && !(c>='0' && c<='9'))continue;
            out+=char(c);
        }
        return out;
    }
    // Check the final wording, including optional leads, endings, variants
    // and local edits. Preserve group conversations when more players remain.
    static bool groupAddress(const std::string& body) {
        for(auto s:{"你们","你俩","哥几个","各位","诸位","大伙","兄弟们","大家","各家","哥们儿们",
                    "都进来","都轻点","人齐了","都看好","都加油","各自","谁家","你队友","剩下的接着",
                    "everyone","everybody","youguys","youall","yall","youfolks","commanders","quickpoll","anyoneelse"})
            if(body.find(s)!=std::string::npos)return true;
        return body.find("有人")!=std::string::npos &&
            (body.find("吗")!=std::string::npos || body.find("没")!=std::string::npos);
    }
    bool compose(const Snapshot& w,Voice& v,Topic t){
        int active=0;
        for(auto& h:w.h)active+=int(h.live);
        const Nation home=w.h[pick.speaker].nation;
        for(int attempt=0;attempt<12;++attempt){
            pick.variant=chooseLine(rng,v,home,t,used,w.f,pick.hit);
            if(pick.variant<0)return false;
            used[pick.variant]=true;
            pick.level=lines[pick.variant].level;
            pick.wording=rng.x;
            pick.lead=named(t)?-1:chooseLead(rng,v,t);
            pick.tail=named(t)?-1:chooseTail(rng,v,w,pick,tailTimes);
            std::string keys[4];
            int count=pick.level==5?4:2;
            bool duplicate=false;
            for(int i=0;i<count;++i){
                keys[i]=key(pick,home,i%2,i<2);
                if((active<=2 && groupAddress(keys[i])) || spoken.count(keys[i])){duplicate=true;break;}
            }
            if(duplicate)continue;
            for(int i=0;i<count;++i)spoken.insert(std::move(keys[i]));
            return true;
        }
        return false;
    }
    // A disappearing seat, an alliance change, or opening the quit dialog
    // is not a defeat. Some winning computers never set IsWinner. In that
    // case require a confirmed final enemy defeat and a complete roster.
    void outcomes(const Snapshot& w){
        int left=-1,alive=0,winning=-1,voice=-1;
        bool complete=true,opponents=false,beatEnemy=false,declared=false;
        for(int i=0;i<Seats;++i){
            const auto& now=w.h[i];
            const auto& was=prior.h[i];
            if(was.live && !now.live && !now.defeated)complete=false;
            if(was.live && now.defeated && !now.live){
                if(left<0 || (now.surrendered && !w.h[left].surrendered))left=i;
            }
            if(!now.live)continue;
            ++alive;
            if(now.winner && !was.winner)declared=true;
            if(winning<0 || now.winner)winning=i;
            if(now.ai && was.ai && (voice<0 || voices[i].talk>voices[voice].talk))voice=i;
            for(int j=0;j<i;++j)if(w.h[j].live && !w.allies(i,j))opponents=true;
        }
        if(left>=0 || declared){
            for(int i=0;i<Seats;++i)if(w.h[i].live && prior.h[i].live)
                for(int j=0;j<Seats;++j)if(prior.h[j].live && w.h[j].defeated && !prior.allies(i,j))
                    beatEnemy=true;
            // A single short closing line fits between a concession and the
            // native scoreboard. Never assign a line to a human player.
            if(alive && (declared || (complete && !opponents && beatEnemy))){
                finished=true;
                departure={};
                if(opponents)voice=w.h[winning].ai && prior.h[winning].ai?winning:-1;
                if(voice>=0){
                    const bool conceded=left>=0 && w.h[left].surrendered && !prior.allies(voice,left);
                    pick={conceded?WinByYield:alive>1 && !opponents?TeamVictory:Victory,voice,left,12,255};
                }else if(left>=0 && prior.h[left].ai && w.h[left].ai && !prior.allies(left,winning)){
                    pick={w.h[left].surrendered?Concede:Outplayed,left,winning,12,255};
                }
                return;
            }
            if(left>=0 && alive && opponents){
                if(prior.h[left].ai && w.h[left].ai)
                    departure={w.h[left].surrendered?Yield:Bye,left,-1,11,255};
                else if(voice>=0){
                    Topic t=!w.h[left].surrendered?Knockout:prior.allies(voice,left)?AllyYield:RivalYield;
                    departure={t,voice,left,11,255};
                }
            }
        }
        // Only the latest non-final departure may wait for the chat gap.
        if(departure){
            const int i=departure.speaker;
            if(!w.h[i].ai || (departure.other>=0 && !w.h[i].live))departure={};
            else if(!busy(255,w.f,64)){pick=departure;departure={};}
        }
    }
    Speech update(const Snapshot& w){
        if(!ready || w.f<prior.f){if(ready)*this=Table(rng.x);start(w);return {};}
        if(w.f==prior.f || finished)return {};
        rank=0;pick={};
        outcomes(w);
        if(!finished && !pick)regular(w);
        prior=w;
        if(!pick)return {};
        auto& v=voices[pick.speaker];
        const Topic t=pick.topic;
        if(!compose(w,v,t))return {};
        if(pick.tail>=0)tailTimes[pick.tail]=w.f;
        if(pick.level==5)v.vent=w.f;
        if(named(t))v.unitSpoken=w.f;
        v.last[t]=v.spoken=lastTopic[t]=w.f;
        v.pause=113+(100-v.talk)*3+int(rng.pick(192));
        if(!team(t))lastPublic=w.f;
        for(int j=0;j<Seats;++j)if(pick.audience&(1u<<j)){
            heard[j]=w.f;
            replies[j].topic=Nothing;
        }
        if(marker(t))for(int i=0;i<Seats;++i)requests[i][pick.other]={};
        respond(w,pick);
        return pick;
    }
    void regular(const Snapshot& w){
        listen(w);
        bool opening=!opened && w.f>=openedAt;
        if(opening)opened=true;
        for(int i=0;i<Seats;++i){
            const auto& b=w.h[i];
            if(!b.ai)continue;
            auto& v=voices[i];
            if(!b.live)continue;
            if(opening)offer(w,i,Hello,100,4+v.talk/40);
            if(w.testMode && w.f>=420 && lastTopic[TestMode]==Never) {
                for(int j=0;j<Seats;++j)if(!w.h[j].ai && hostile(w,i,j)){
                    offer(w,i,TestMode,100,8,j);
                    break;
                }
            }
            if(w.f>=v.settle){v.mood+=(v.mood<0)-(v.mood>0);v.settle=w.f+600;}
            signals(w,i);contact(w,i);exchanges(w,i);economy(w,i);smalltalk(w,i);
        }
        // Decide praise after all eight updates, independent of seat order.
        for(int j=0;j<Seats;++j)if(lastKill[j]==w.f && w.f-lastLoss[j]<300)
            for(int i=0;i<Seats;++i)if(w.allies(i,j) && w.h[i].ai)
                offer(w,i,Cheer,voices[i].has(Kind)?45:voices[i].talk/6,3,j);
    }
};
} // namespace nxdialogue
