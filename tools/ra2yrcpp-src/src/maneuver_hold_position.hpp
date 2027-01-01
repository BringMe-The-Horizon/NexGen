#pragma once

namespace nxhold {
constexpr int PositionMarker = 0x484F4C44;
struct Point { int x, y; };

// Preserve absolute movement requests. Only an identity-checked, untargeted,
// explicitly marked controller hold binds its endpoint on the game thread.
inline Point resolve(bool controlled_move, int unique_id, unsigned target, int marker,
                     Point requested, Point current) {
    if (controlled_move && unique_id && !target && marker == PositionMarker)
        return current;
    return requested;
}
} // namespace nxhold
