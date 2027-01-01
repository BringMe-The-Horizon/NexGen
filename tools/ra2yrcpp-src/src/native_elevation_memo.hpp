#pragma once
#include <array>
#include <bitset>

namespace nxelevation {
// Native Cell::GetLevel is a signed byte plus either zero or four bridge
// levels. Positive differences therefore fit 0..259, including invalid cells.
struct Memo {
    std::array<int,520> values{};
    std::bitset<520> known;
    void clear() {known.reset();}
    bool get(int difference,bool arcing,int& value) const {
        if(difference<0 || difference>=260)return false;
        const unsigned index=unsigned(difference)+(arcing ? 260u : 0u);
        if(!known[index])return false;
        value=values[index];return true;
    }
    void put(int difference,bool arcing,int value) {
        if(difference<0 || difference>=260)return;
        const unsigned index=unsigned(difference)+(arcing ? 260u : 0u);
        values[index]=value;known.set(index);
    }
};
}
