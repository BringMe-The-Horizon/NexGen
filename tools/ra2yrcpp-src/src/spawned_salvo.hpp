#pragma once
// Finite, currently launched child units. Never extrapolate respawns/reloads.
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace nxsalvo {
struct Threat { double hp=0, damage=0, impact=0; unsigned target=0; };
struct Lane { double enter=0, leave=0, flight=0, damage=0; };
struct Defense { double ready=0, period=1; int ammo=-1; std::vector<Lane> lanes; };

// One shared firing schedule per defender, across every simultaneous child.
// A shot in flight reserves damage, but only counts if it arrives before impact.
inline std::vector<double> survivors(const std::vector<Threat>& threats, std::vector<Defense> defense) {
    std::vector<double> hp; for(const auto& t:threats)hp.push_back(t.hp);
    for(int step=0;step<32768;++step) {
        double soon=std::numeric_limits<double>::infinity(); int bestD=-1,bestT=-1;
        for(unsigned d=0;d<defense.size();++d) {
            const auto& gun=defense[d]; if(gun.ammo==0)continue;
            double fire=std::numeric_limits<double>::infinity(),deadline=fire; int chosen=-1;
            for(unsigned t=0;t<threats.size() && t<gun.lanes.size();++t) {
                const auto& lane=gun.lanes[t]; const auto& missile=threats[t];
                if(hp[t]<=0 || lane.damage<=0)continue;
                double at=std::max(gun.ready,lane.enter);
                if(at>lane.leave || at+lane.flight>=missile.impact)continue;
                if(at<fire || (at==fire && missile.impact<deadline)) {fire=at;deadline=missile.impact;chosen=t;}
            }
            if(chosen>=0 && fire<soon) {soon=fire;bestD=d;bestT=chosen;}
        }
        if(bestD<0)break;
        auto& gun=defense[bestD]; hp[bestT]-=gun.lanes[bestT].damage;
        gun.ready=soon+std::max(1.0,gun.period); if(gun.ammo>0)--gun.ammo;
    }
    return hp;
}

// Time in the stationary defender's 3-D range on the remaining approach.
inline bool window(double x,double y,double z,double dx,double dy,double dz,
                   double radius,double duration,double& enter,double& leave) {
    const double a=dx*dx+dy*dy+dz*dz,c=x*x+y*y+z*z-radius*radius;
    if(a<0.001) {if(c>0)return false;enter=0;leave=duration;return true;}
    const double b=2*(x*dx+y*dy+z*dz),disc=b*b-4*a*c;
    if(disc<0)return false;
    double low=std::max(0.0,(-b-std::sqrt(disc))/(2*a));
    double high=std::min(1.0,(-b+std::sqrt(disc))/(2*a));
    if(low>high)return false;
    enter=low*duration;leave=high*duration;return true;
}
}
