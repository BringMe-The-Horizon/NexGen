#include "../src/spawned_salvo.hpp"
#include "../src/sell_prediction.hpp"
#include <cassert>
#include <cstdio>
#include <string>
int main() {
    using namespace nxsalvo;
    std::vector<Threat> salvo={{50,195,100,0},{50,195,100,0}};
    Defense aa;aa.ready=1;aa.period=60;aa.lanes={{0,99,0,50},{0,99,0,50}};
    auto left=survivors(salvo,{aa});assert(left[0]<=0 && left[1]<=0);
    aa.period=120;left=survivors(salvo,{aa});assert(left[0]<=0 && left[1]>0);
    aa.ammo=1;aa.period=10;left=survivors(salvo,{aa});assert(left[1]>0);
    aa.ammo=-1;aa.ready=100;left=survivors(salvo,{aa});assert(left[0]>0 && left[1]>0);
    aa.ready=1;aa.lanes[0].flight=aa.lanes[1].flight=100;
    left=survivors(salvo,{aa});assert(left[0]>0 && left[1]>0);
    // Different buildings must not each borrow the same shot.
    salvo[1].target=1;aa.lanes[0].flight=aa.lanes[1].flight=0;aa.period=120;
    left=survivors(salvo,{aa});assert(left[0]<=0 && left[1]>0);
    double enter,leave;
    assert(!window(1000,1000,0,100,0,0,100,100,enter,leave));
    assert(window(1000,0,0,-1000,0,0,200,100,enter,leave));
    assert(std::abs(enter-80)<.01 && leave==100);
    nxsell::Input in;in.hp=in.maxHP=350;in.sellFrames=50;
    in.spawnedShots={{150,195,0},{155,195,0}};
    auto d=nxsell::predict(in);assert(d.sell && !d.late);
    assert(std::string(d.model)=="spawned-salvo");
    in.spawnedShots.pop_back();assert(!nxsell::predict(in).sell);
    in.hp=300;in.maxHP=350;in.spawnedShots={{150,195,0},{155,195,0}};
    in.healingPerFrame=1;assert(nxsell::predict(in).sell); // maxHP caps repair before the salvo
    in.healingPerFrame=20;in.spawnedShots[1].after=200;assert(!nxsell::predict(in).sell);
    in.spawnedShots.clear();in.shots={{1,1000,65}};
    assert(!nxsell::predict(in).sell); // Ordinary guns still need actual damage evidence.
    std::puts("spawned salvo: all assertions passed");
}
