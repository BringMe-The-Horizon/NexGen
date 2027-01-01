// Policy regression checks for the independent waiting-apron query.
#include "../src/miner_path.hpp"
#include <cassert>
#include <iostream>

int main() {
    using Paths = nxminer::EnginePaths;
    // Recorded NAREFN entrance and exit cells, relative to dock (67,18).
    const std::pair<int, int> workingLane[] = {
        {0,0}, {1,1}, {2,1}, {1,0}, {2,0}, {3,0}, {4,1},
        {0,-1}, {0,-2}, {0,-3}, {0,-4}, {-1,-4}, {1,-4}
    };
    for (const auto& point : workingLane)
        assert(!Paths::stagingOffsetSafe(point.first, point.second));
    // Side spaces remain available for distinct waiting cars. Actual terrain,
    // building, traffic, reservation and directed-path checks run separately.
    assert(Paths::stagingOffsetSafe(3,2));
    assert(Paths::stagingOffsetSafe(2,3));
    assert(Paths::stagingOffsetSafe(-2,3));
    assert(Paths::stagingOffsetSafe(-3,-3));
    for (int x = -8; x <= 8; ++x)
        for (int y = -8; y <= 8; ++y) {
            if (!Paths::stagingOffsetSafe(x, y)) continue;
            const int radius = std::max(std::abs(x), std::abs(y));
            assert(radius >= 3 && radius <= 6);
            assert(!(x >= 0 && std::abs(y) <= 1));
            assert(!(y < 0 && std::abs(x) <= 1));
        }
    std::cout << "PASS staging apron preserves recorded dock approach/departure\n";
}
