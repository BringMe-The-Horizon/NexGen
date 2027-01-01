#pragma once
#include <cstdint>

namespace nxsurrender {
struct Assets {
    int producers = 0;
    std::int64_t combatValue = 0;
    bool inCombat = false;
};
inline bool shouldSurrender(const Assets& assets, int threshold, bool enabled = true) {
    return assets.producers == 0 && !assets.inCombat &&
           (!enabled || assets.combatValue <= threshold);
}
}
