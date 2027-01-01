#pragma once
#include <climits>

namespace nxcheat {
enum class Side { Other, Human, AI };
inline int adjustDamage(bool enabled, int damage, Side source, Side target) {
    if (!enabled || damage <= 0) return damage;
    if (source == Side::AI && target == Side::Human) return 0;
    if (source == Side::Human && target == Side::AI)
        return damage > INT_MAX / 10 ? INT_MAX : damage * 10;
    return damage;
}
}
