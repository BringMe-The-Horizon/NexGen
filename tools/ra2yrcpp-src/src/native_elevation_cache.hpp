#pragma once
#include "native_elevation_signatures.hpp"
#include "native_elevation_memo.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <cstring>

namespace nxelevation {
static_assert(offsetof(ObjectClass,Location)==0x9C);
static_assert(offsetof(RulesClass,ElevationIncrement)==0x1838);
static_assert(offsetof(RulesClass,ElevationIncrementBonus)==0x1840);
static_assert(offsetof(RulesClass,ElevationBonusCap)==0x1848);
using Bonus=int (__thiscall*)(TechnoClass*,AbstractClass*);
using Floor=bool (__thiscall*)(TechnoClass*);
using Cell=CellClass* (__thiscall*)(MapClass*,const CellStruct*);
using Level=int (__thiscall*)(CellClass*);
inline bool stockObject(TechnoClass* unit) {
    auto** table=*reinterpret_cast<void***>(unit);
    return table[0x48/4]==reinterpret_cast<void*>(0x5F65A0) &&
           table[0x50/4]==reinterpret_cast<void*>(0x5F6B60) &&
           table[0x1C8/4]==reinterpret_cast<void*>(0x5F5F40);
}
inline int level(const CoordStruct& point) {
    // Match native signed division and narrowing, including negative coords.
    const CellStruct tile{short(point.X/256),short(point.Y/256)};
    auto* cell=reinterpret_cast<Cell>(0x5657A0)(MapClass::Instance.get(),&tile);
    return reinterpret_cast<Level>(0x487D50)(cell);
}
struct RulesKey {
    const void* rules=nullptr;
    std::array<unsigned char,24> values{};
    int height=0;
    unsigned short x87Control=0;
    std::uint32_t mxcsr=0;
    static RulesKey read() {
        RulesKey key;key.rules=RulesClass::Instance.get();
        if(key.rules)std::memcpy(key.values.data(),static_cast<const char*>(key.rules)+0x1838,key.values.size());
        key.height=*reinterpret_cast<const int*>(0xB0EB34);
        // The native helpers use the caller's floating-point environment.
        // Keep precision/rounding/exception controls, excluding status flags.
        __asm__ __volatile__("fnstcw %0" : "=m"(key.x87Control));
        __asm__ __volatile__("stmxcsr %0" : "=m"(key.mxcsr));
        key.mxcsr&=~std::uint32_t(63);
        return key;
    }
    bool operator==(const RulesKey& other) const {
        return rules==other.rules && values==other.values && height==other.height &&
            x87Control==other.x87Control && mxcsr==other.mxcsr;
    }
};

// Lifetime: exactly one synchronous, read-only acquisition scan, ending before
// any selected target/order is committed. Never retained between frames/units.
// Only the source's floor/level facts are prepared. Targets are checked live.
struct Pass {
    TechnoClass* source=nullptr;
    CoordStruct origin{};
    mutable RulesKey rules;
    mutable int sourceLevel=0;
    mutable bool initialized=false,enabled=false,onFloor=false;
    mutable Memo memo;
    void prepare(TechnoClass* unit,const CoordStruct& point) {
        source=unit;origin=point;
    }
    void initialize() const {
        if(initialized)return;
        initialized=true;
        // Nearby-only scans never pay for elevation preparation.
        if(!stockObject(source) || !stockCode())return;
        rules=RulesKey::read();
        if(!rules.rules)return;
        onFloor=reinterpret_cast<Floor>(0x5F6B60)(source);
        if(onFloor)sourceLevel=level(origin);
        enabled=true;
    }
    int value(TechnoClass* target,const CoordStruct& point,bool arcing) const {
        initialize();
        const auto native=reinterpret_cast<Bonus>(arcing ? 0x6F70E0 : 0x6F6F60);
        bool hit=false;
        auto actual=[&] {
            nxprofile::acquisitionCount(7);
            return native(source,target);
        };
        int result;
        const auto& now=source->Location;
        if(!enabled || !stockObject(target) || now.X!=origin.X || now.Y!=origin.Y ||
           now.Z!=origin.Z || !(rules==RulesKey::read())) {
            result=actual();
        } else if(!onFloor || !reinterpret_cast<Floor>(0x5F6B60)(target)) {
            // These are the original helper's first two guards.
            hit=true;result=0;
        } else {
            const int difference=std::max(0,sourceLevel-level(point));
            if(memo.get(difference,arcing,result))hit=true;
            else {result=actual();memo.put(difference,arcing,result);}
        }
        if(hit)nxprofile::acquisitionCount(6);
        static const bool verify=[] {
            const auto* flag=std::getenv("RA2AI_VERIFY_ELEVATION_CACHE");
            return flag && flag[0]=='1';
        }();
        if(verify) {
            const int expected=actual();
            static unsigned long long comparisons=0,hits=0,mismatches=0;
            static int nextLog=0;
            ++comparisons;hits+=hit;
            if(result!=expected) {
                ++mismatches;
                nxlog("NELEVATION mismatch frame=%d source=%u target=%u arcing=%d prepared=%d native=%d",
                    int(Unsorted::CurrentFrame),source->UniqueID,target->UniqueID,int(arcing),result,expected);
                memo.clear();
            }
            if(int(Unsorted::CurrentFrame)>=nextLog) {
                nxlog("NELEVATION parity comparisons=%llu hits=%llu mismatches=%llu",comparisons,hits,mismatches);
                comparisons=hits=mismatches=0;nextLog=int(Unsorted::CurrentFrame)+300;
            }
            return expected;
        }
        return result;
    }
};
}
