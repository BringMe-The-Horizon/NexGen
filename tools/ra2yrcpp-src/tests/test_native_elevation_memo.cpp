#include "../src/native_elevation_memo.hpp"
#include <algorithm>
#include <cassert>
#include <climits>
#include <iostream>

int main() {
    nxelevation::Memo memo;
    unsigned comparisons=0;
    // Exhaust the real signed-byte/bridge level domain. Distinct source and
    // target pairs at the same positive difference must select the same slot.
    for(int source=-128;source<=131;++source) {
        memo.clear();
        for(int target=-128;target<=131;++target) {
            for(bool arcing:{false,true}) {
                const int d=std::max(0,source-target);
                const int expected=arcing ? -17*d : 104*d;
                int actual=INT_MIN;
                if(!memo.get(d,arcing,actual)) {
                    memo.put(d,arcing,expected);
                    assert(memo.get(d,arcing,actual));
                }
                assert(actual==expected);++comparisons;
            }
        }
        memo.clear();
        int ignored;
        for(int d=0;d<260;++d)for(bool arcing:{false,true})assert(!memo.get(d,arcing,ignored));
    }
    // Unknown helper level domains must never address outside the fixed table.
    for(int d:{INT_MIN,-1,260,INT_MAX}) {
        int value=7;memo.put(d,false,99);assert(!memo.get(d,false,value));assert(value==7);
    }
    // Every integer result is data, including negative values and zero.
    for(int value:{INT_MIN,-1,0,1,INT_MAX}) {
        memo.put(0,false,value);int actual=0;assert(memo.get(0,false,actual));assert(actual==value);
    }
    std::cout<<"PASS "<<comparisons<<" level-pair and projectile memo comparisons\n";
}
