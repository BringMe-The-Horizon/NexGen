#pragma once
#include <cstdint>

namespace nxrange {
// A conservative square, not a replacement for the native weapon predicate.
// Use wide subtraction: native coordinates and modified ranges are signed ints.
struct Bound {
    int x=0,y=0;
    std::int64_t radius=-1;
    bool outside(int targetX,int targetY) const {
        if(radius<0)return false;
        const auto dx=std::int64_t(targetX)-x,dy=std::int64_t(targetY)-y;
        return dx>radius || dx< -radius || dy>radius || dy< -radius;
    }
};
}
