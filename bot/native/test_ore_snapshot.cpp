#include "ore_snapshot.hpp"
#include <cassert>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

struct Cell {
    int32_t idx=0,value=0;
    int32_t index() const {return idx;}
    int32_t tiberium_value() const {return value;}
    void set_index(int32_t v) {idx=v;}
    void set_tiberium_value(int32_t v) {value=v;}
};
struct Map {
    unsigned w=0,h=0,x=0,y=0;
    std::vector<Cell> entries;
    void Clear() {*this=Map();}
    unsigned width() const {return w;}
    unsigned height() const {return h;}
    unsigned offset_x() const {return x;}
    unsigned offset_y() const {return y;}
    void set_width(unsigned v) {w=v;}
    void set_height(unsigned v) {h=v;}
    void set_offset_x(unsigned v) {x=v;}
    void set_offset_y(unsigned v) {y=v;}
    const auto& cells() const {return entries;}
    Cell* add_cells() {entries.emplace_back();return &entries.back();}
};
int main() {
    std::mt19937 rng(20261020);
    Map source, output;
    source.w=400;source.h=400;source.x=3;source.y=7;
    for (int i=0;i<160000;++i) source.entries.push_back({i,i%53==0 ? int(rng()%5000) : 0});
    source.entries.push_back({std::numeric_limits<int32_t>::min(),std::numeric_limits<int32_t>::max()});
    source.entries.push_back({std::numeric_limits<int32_t>::max(),-1});
    for (int frame=0;frame<20;++frame) {
        ore_snapshot::copy_positive(&output,source);
        assert(output.w==400 && output.h==400 && output.x==3 && output.y==7);
        size_t next=0;
        for (const auto& c:source.entries) if(c.value>0) {
            assert(next<output.entries.size());
            assert(output.entries[next].idx==c.idx && output.entries[next].value==c.value);
            ++next;
        }
        assert(next==output.entries.size());
        for (auto& c:source.entries) if(c.value>0)c.value=c.value>300 ? c.value-300 : 0;
    }
    source.entries.clear();
    ore_snapshot::copy_positive(&output,source);
    assert(output.entries.empty() && output.w==400);
}
