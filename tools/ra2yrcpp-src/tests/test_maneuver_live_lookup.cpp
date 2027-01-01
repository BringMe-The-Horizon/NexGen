#include "../src/maneuver_live_lookup.hpp"
#include <chrono>
#include <iostream>
#include <map>
#include <random>
#include <vector>

struct Object { bool alive=true, onMap=true, limbo=false; unsigned identity=0; };
static bool living(const Object* value) { return value && value->alive && value->onMap && !value->limbo; }
static unsigned pointer(Object* value) { return static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(value)); }
int main() {
    std::vector<Object> objects(1100);
    std::vector<Object*> entries;
    for (int i=0;i<1000;++i) { objects[i].identity=i; entries.push_back(&objects[i]); }
    std::mt19937 random(761024);
    unsigned long long checks=0;
    for (int turn=0;turn<5000;++turn) {
        switch (turn%6) {
            case 0: std::swap(entries[random()%1000],entries[random()%1000]); break;
            case 1: entries[random()%1000]=nullptr; break;
            case 2: entries[random()%1000]=&objects[random()%objects.size()]; break;
            case 3: objects[random()%objects.size()].alive^=1; break;
            case 4: objects[random()%objects.size()].limbo^=1; break;
            case 5: objects[random()%objects.size()].onMap^=1; break;
        }
        std::map<unsigned,Object*> original;
        for(auto* object:entries) if(living(object)) original[pointer(object)]=object;
        for(int probe=0;probe<30;++probe) {
            const unsigned id=probe==0?0:pointer(&objects[random()%objects.size()]);
            auto* actual=maneuverlive::find(entries.data(),int(entries.size()),id,"test",turn);
            if(!living(actual)) actual=nullptr;
            const auto found=original.find(id);
            auto* expected=found==original.end()?nullptr:found->second;
            if(actual!=expected) { std::cerr << "Mismatch turn=" << turn << "\n"; return 1; }
            ++checks;
        }
    }
    // Compare the old per-query full map with the exact validated-position path.
    for(auto& object:objects) object.alive=object.onMap=true,object.limbo=false;
    for(int i=0;i<1000;++i) entries[i]=&objects[i];
    auto run=[&](bool cached) {
        std::uintptr_t checksum=0;
        const auto start=std::chrono::steady_clock::now();
        for(int query=0;query<5000;++query) {
            std::map<unsigned,Object*> old;
            if(!cached) for(auto* object:entries) if(living(object)) old[pointer(object)]=object;
            for(int probe=0;probe<24;++probe) {
                const unsigned id=pointer(&objects[(query*17+probe*31)%1000]);
                auto* object=cached?maneuverlive::find(entries.data(),1000,id,"test",6000+query):old.at(id);
                if(cached&&!living(object)) object=nullptr;
                checksum+=reinterpret_cast<std::uintptr_t>(object);
            }
        }
        return std::make_pair(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(),checksum);
    };
    const auto before=run(false),after=run(true);
    if(before.second!=after.second) return 2;
    std::cout << "PASS " << checks << " complete live-map comparisons; query map milliseconds "
              << before.first << " -> " << after.first << " (isolated benchmark, not match FPS)\n";
}
