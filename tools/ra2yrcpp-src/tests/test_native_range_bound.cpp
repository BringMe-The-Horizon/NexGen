#include "../src/native_range_bound.hpp"
#include <cassert>
#include <climits>
#include <cmath>
#include <iostream>
#include <random>

int main() {
    nxrange::Bound disabled;
    assert(!disabled.outside(INT_MIN,INT_MAX));
    nxrange::Bound edge{INT_MIN,INT_MAX,std::int64_t(UINT_MAX)};
    assert(!edge.outside(INT_MAX,INT_MIN));
    --edge.radius;
    assert(edge.outside(INT_MAX,INT_MIN));
    nxrange::Bound closed{0,0,258};
    assert(!closed.outside(258,-258));
    assert(closed.outside(259,0));

    std::mt19937 random(451023);
    std::uniform_int_distribution<int> coord(-1000000,1000000),reach(0,100000),snap(-255,255);
    unsigned long long rejected=0;
    for(int n=0;n<2000000;++n) {
        const int x=coord(random),y=coord(random),range=reach(random),bonus=reach(random);
        const int tx=coord(random),ty=coord(random),z=coord(random);
        const int sx=x+snap(random),sy=y+snap(random);
        const auto radius=std::int64_t(range)+bonus;
        nxrange::Bound bound{x,y,radius+258};
        // The unfiltered straight-projectile test uses snapped source coords,
        // all positive airborne bonuses, 3D distance and integer rounding.
        const double dx=double(tx)-sx,dy=double(ty)-sy;
        const auto length=std::llround(std::sqrt(dx*dx+dy*dy+double(z)*z));
        const bool possible=length<=radius;
        if(bound.outside(tx,ty)) {++rejected;assert(!possible);}
    }
    assert(rejected>1000000);
    std::cout<<"PASS 2000000 conservative bounds; rejected="<<rejected<<'\n';
}
