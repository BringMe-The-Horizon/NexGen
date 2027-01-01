#include "../src/native_acquisition_points.hpp"
#include <cassert>
#include <climits>
#include <iostream>
#include <random>

int main() {
    std::mt19937 random(251025);
    unsigned long long comparisons=0;
    for(int trial=0;trial<1200;++trial) {
        nxacquire::Points group;
        const int size=trial%129;
        for(int i=0;i<size;++i) {
            int x=int(random()%400001)-200000,y=int(random()%400001)-200000;
            if(trial%17==0)x=trial%2 ? INT_MIN : INT_MAX;
            if(trial%23==0)y=trial%2 ? INT_MIN : INT_MAX;
            group.rows.push_back({x,y,i});
        }
        group.sort();
        for(int query=0;query<32;++query) {
            nxrange::Bound area;
            area.x=query%5==0 ? INT_MIN : query%7==0 ? INT_MAX : int(random()%400001)-200000;
            area.y=query%3==0 ? INT_MIN : query%11==0 ? INT_MAX : int(random()%400001)-200000;
            area.radius=query==0 ? -1 : query==1 ? 0 : query==2 ? std::int64_t(INT_MAX)*3 : random()%60000;
            std::vector<int> expected,actual{999999};
            for(const auto& p:group.rows)if(!area.outside(p.x,p.y))expected.push_back(p.id);
            group.append(area,actual);
            assert(actual[0]==999999);actual.erase(actual.begin());
            std::sort(actual.begin(),actual.end());std::sort(expected.begin(),expected.end());
            assert(actual==expected);++comparisons;
        }
    }
    // Inclusive edges, identical coordinates and stable engine-array selection.
    nxacquire::Points boundary;
    boundary.rows={{-10,-10,7},{10,10,2},{-11,0,1},{10,11,0},{0,0,3},{0,0,5}};
    boundary.sort();std::vector<int> result;
    boundary.append({0,0,10},result);std::sort(result.begin(),result.end());
    assert((result==std::vector<int>{2,3,5,7}));
    // Rebuilding after a mutation must replace old coordinates and membership.
    boundary.rows={{100,100,0},{0,0,1}};boundary.sort();result.clear();
    boundary.append({0,0,10},result);assert((result==std::vector<int>{1}));
    // Several exact elevation groups plus unpruned custom/building entries.
    // Compare the complete ordered candidates, not just the first match.
    for(int trial=0;trial<400;++trial) {
        std::vector<nxacquire::Points> groups(7);
        std::vector<nxacquire::Point> all;
        std::vector<int> kinds,unchecked,actual,expected;
        for(int i=0;i<257;++i) {
            nxacquire::Point p{int(random()%80001)-40000,int(random()%80001)-40000,i};
            int kind=int(random()%9);all.push_back(p);kinds.push_back(kind);
            if(kind>=7)unchecked.push_back(i);else groups[kind].rows.push_back(p);
        }
        nxrange::Bound base{int(random()%80001)-40000,int(random()%80001)-40000,int(random()%20000)};
        std::vector<int> bonuses;
        for(int kind=0;kind<7;++kind)bonuses.push_back(kind==0 ? -1 : kind==1 ? INT_MAX : int(random()%10000));
        actual=unchecked;
        for(int kind=0;kind<7;++kind) {
            groups[kind].sort();auto area=base;
            area.radius=bonuses[kind]<0 ? -1 : area.radius+bonuses[kind];
            groups[kind].append(area,actual);
        }
        for(const auto& p:all) {
            auto area=base;const int kind=kinds[p.id];
            if(kind>=7 || bonuses[kind]<0)area.radius=-1;else area.radius+=bonuses[kind];
            if(!area.outside(p.x,p.y))expected.push_back(p.id);
        }
        std::sort(actual.begin(),actual.end());assert(actual==expected);++comparisons;
        // Vehicles retain strict nearest-distance ranking and original-array
        // tie breaks; sentries retain the first legal candidate. Conditions
        // stand in for live weapon, ownership and visibility checks.
        const auto legal=[&](int id) {return id%3 && id%7 &&
            std::binary_search(expected.begin(),expected.end(),id);};
        const auto nearest=[&](const std::vector<int>& ids) {
            int selected=-1;double best=1.e30;
            for(int id:ids) {
                const double dx=double(all[id].x)-base.x,dy=double(all[id].y)-base.y;
                const double cost=dx*dx+dy*dy;
                if(cost<best && legal(id)) {best=cost;selected=id;}
            }
            return selected;
        };
        const auto first=[&](const std::vector<int>& ids) {
            for(int id:ids)if(legal(id))return id;
            return -1;
        };
        std::vector<int> original;
        for(int i=0;i<int(all.size());++i)original.push_back(i);
        assert(nearest(original)==nearest(actual));
        assert(first(original)==first(actual));comparisons+=2;
    }
    std::cout<<"PASS "<<comparisons<<" exact spatial queries and boundary/order/rebuild cases\n";
}
