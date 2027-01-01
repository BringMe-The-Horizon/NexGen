#include "../src/cheat_damage_policy.hpp"
#include <cassert>
#include <iostream>
int main() {
    using namespace nxcheat;
    for (auto source : {Side::Other, Side::Human, Side::AI})
        for (auto target : {Side::Other, Side::Human, Side::AI}) {
            assert(adjustDamage(false, 37, source, target) == 37);
            assert(adjustDamage(true, 0, source, target) == 0);
            assert(adjustDamage(true, -37, source, target) == -37);
            const int expected = source == Side::Human && target == Side::AI ? 370 :
                                 source == Side::AI && target == Side::Human ? 0 : 37;
            assert(adjustDamage(true, 37, source, target) == expected);
        }
    assert(adjustDamage(true, INT_MAX, Side::Human, Side::AI) == INT_MAX);
    assert(adjustDamage(true, INT_MAX / 10, Side::Human, Side::AI) == INT_MAX / 10 * 10);
    std::cout << "PASS damage ownership, disabled mode, healing, overflow\n";
}
