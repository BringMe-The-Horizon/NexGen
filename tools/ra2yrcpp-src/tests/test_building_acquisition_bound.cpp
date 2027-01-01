#include "../src/native_acquisition_points.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <random>
#include <vector>

// A conservative square must retain every legal original 3D/arching target,
// including each building's native foundation addition and cell rangefinding.
// Tests use individual sizes as the oracle, not the group's maximum size.
int main() {
    std::mt19937 rng(25102587);
    unsigned long long checks=0,pruned=0;
    for(int trial=0;trial<12000;++trial) {
        const int x=int(rng()%100000),y=int(rng()%100000);
        const int sx=x+int(rng()%511)-255,sy=y+int(rng()%511)-255;
        const int range=int(rng()%7000),elevation=int(rng()%4000);
        nxacquire::Points points;
        std::vector<int> foundations,z;
        int largest=0;
        for(int i=0;i<96;++i) {
            int foundation=i%5 ? (1+int(rng()%24)+1+int(rng()%24))*64 : 0;
            largest=std::max(largest,foundation);foundations.push_back(foundation);
            z.push_back(int(rng()%10000)-5000);
            points.rows.push_back({x+int(rng()%40001)-20000,y+int(rng()%40001)-20000,i});
        }
        const auto original=points.rows;points.sort();std::vector<int> candidates;
        points.append({x,y,std::int64_t(range)+elevation+largest+258},candidates);
        std::sort(candidates.begin(),candidates.end());
        for(bool arcing:{false,true}) {
            std::vector<int> legal;
            for(const auto& p:original) {
                const double dx=double(p.x)-sx,dy=double(p.y)-sy;
                const auto distance=std::llround(std::sqrt(dx*dx+dy*dy+(arcing ? 0. : double(z[p.id])*z[p.id])));
                const bool allowed=distance<=range+elevation+(arcing ? 0 : foundations[p.id]);
                if(allowed)legal.push_back(p.id);
                const bool kept=std::binary_search(candidates.begin(),candidates.end(),p.id);
                if(!kept){++pruned;assert(!allowed);}
                ++checks;
            }
            std::vector<int> filtered;
            for(int id:candidates)if(std::binary_search(legal.begin(),legal.end(),id))filtered.push_back(id);
            assert(filtered==legal); // preserves first-legal and nearest/tie choice
        }
    }
    nxacquire::Points edges;edges.rows={{258+64*5,0,0},{259+64*5,0,1}};edges.sort();
    std::vector<int> found;edges.append({0,0,258+64*5},found);
    assert((found==std::vector<int>{0}));assert(pruned>1000000);
    std::cout<<"PASS "<<checks<<" building/height/snap range checks; pruned="<<pruned<<'\n';
}
