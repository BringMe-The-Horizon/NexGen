#pragma once
#include "native_range_bound.hpp"
#include <algorithm>
#include <vector>

namespace nxacquire {
// A read-only group of points with the same exact native elevation bonus.
// IDs are engine-array positions, not pointer order or distance order.
struct Point {int x,y,id;};
struct Points {
    std::vector<Point> rows;
    void sort() {
        std::sort(rows.begin(),rows.end(),[](const Point& a,const Point& b) {
            return a.x<b.x || (a.x==b.x && a.id<b.id);
        });
    }
    void append(const nxrange::Bound& area,std::vector<int>& output) const {
        if(area.radius<0) {
            for(const auto& p:rows)output.push_back(p.id);
            return;
        }
        const auto low=std::int64_t(area.x)-area.radius;
        const auto high=std::int64_t(area.x)+area.radius;
        auto it=std::lower_bound(rows.begin(),rows.end(),low,
            [](const Point& p,std::int64_t x){return p.x<x;});
        for(;it!=rows.end() && it->x<=high;++it)
            if(!area.outside(it->x,it->y))output.push_back(it->id);
    }
};
}
