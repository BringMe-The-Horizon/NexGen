#include "../src/live_array_lookup.hpp"
#include <chrono>
#include <iostream>
#include <random>
#include <utility>
#include <vector>
#define CHECK(condition) do { if (!(condition)) { std::cerr << "FAIL line " << __LINE__ << "\n"; return 1; } } while (0)
struct Object { int unused; };
static Object* address(std::uintptr_t value) { return reinterpret_cast<Object*>(value); }
int main() {
    nxlive::ArrayLookup<Object> lookup;
    std::vector<Object*> items;
    std::mt19937 random(1023);
    std::uint64_t comparisons=0;
    // Invalid addresses are intentional: the lookup must compare membership
    // without dereferencing any candidate, including removed/reused objects.
    for (int turn=0; turn<20000; ++turn) {
        const int action=random()%8;
        if (items.empty() || action==0) items.push_back(address(1+random()%2048));
        else if (action==1) items.erase(items.begin()+random()%items.size());
        else if (action==2) items[random()%items.size()]=nullptr;
        else if (action==3) items[random()%items.size()]=address(1+random()%2048);
        else if (action==4) std::shuffle(items.begin(),items.end(),random);
        else if (action==5 && turn%97==0) items.clear();
        else if (action==6) { auto replacement=items; items.swap(replacement); }
        for (int query=0; query<100; ++query) {
            const std::uintptr_t pointer=random()%2050;
            CHECK(lookup.find(items.data(),int(items.size()),pointer)==
                  lookup.linear(items.data(),int(items.size()),pointer));
            ++comparisons;
        }
    }
    CHECK(!lookup.find(nullptr,100,1));
    CHECK(!lookup.find(items.data(),-1,1));
    // Repeated allocation/death without revisiting old pointers is bounded.
    for (int i=1; i<=100000; ++i) {
        Object* current=address(i);
        CHECK(lookup.find(&current,1,i)==current);
    }
    CHECK(lookup.size()<=64);
    // Same array address and size, removal then reuse of an old address.
    Object* same[2]={address(17),address(29)};
    CHECK(lookup.find(same,2,17)==address(17));
    same[0]=address(31);
    CHECK(!lookup.find(same,2,17));
    same[1]=address(17);
    CHECK(lookup.find(same,2,17)==address(17));
    // A real-match sized hot lookup benchmark; a checksum keeps both loops.
    items.clear();
    for (int i=1; i<=1000; ++i) items.push_back(address(i*16));
    for (auto* item:items) lookup.find(items.data(),1000,reinterpret_cast<std::uintptr_t>(item));
    auto measure=[&](bool indexed) {
        std::uintptr_t checksum=0;
        const auto start=std::chrono::steady_clock::now();
        for(int i=0;i<1000000;++i) {
            const auto pointer=std::uintptr_t((i*97%1000+1)*16);
            auto* result=indexed ? lookup.find(items.data(),1000,pointer) : lookup.linear(items.data(),1000,pointer);
            checksum+=reinterpret_cast<std::uintptr_t>(result);
        }
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        return std::make_pair(ms,checksum);
    };
    const auto original=measure(false),cached=measure(true);
    CHECK(original.second==cached.second);
    std::cout << "PASS " << comparisons << " dynamic membership comparisons; hot lookup ms "
              << original.first << " -> " << cached.first << "\n";
}
