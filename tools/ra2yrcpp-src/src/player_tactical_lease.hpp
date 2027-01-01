#pragma once
#include <cstdint>

namespace nxplayer {
// Explicit WATCH ownership. Wall time also expires while the simulation pauses;
// counter subtraction keeps the lease correct across GetTickCount wraparound.
struct Lease {
    static constexpr std::uint32_t LifetimeMs=5000;
    std::uintptr_t house=0;
    int frame=0;
    std::uint32_t renewed=0;
    void clear() {house=0;}
    void grant(std::uintptr_t owner,int currentFrame,std::uint32_t now) {
        house=owner;frame=currentFrame;renewed=now;
    }
    bool active(std::uintptr_t current,int currentFrame,std::uint32_t now) const {
        return house && house==current && currentFrame>=frame &&
            std::uint32_t(now-renewed)<LifetimeMs;
    }
};
}
