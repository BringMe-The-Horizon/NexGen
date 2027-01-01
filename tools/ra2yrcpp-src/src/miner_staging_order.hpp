#pragma once
#include <algorithm>
#include <utility>
#include <vector>

namespace nxminer {

// The primary sort key is the exact reverse route from this cell to the door.
// Every cell at the last admitted distance must still compete on travel and ID.
template<class Cell, class DoorDistances, class Eligible, class Distance>
std::vector<Cell> rank_staging(const DoorDistances& nearDoor, int limit, int unreachable,
                               Eligible eligible, Distance travel) {
    std::vector<Cell> result;
    if (limit <= 0) return result;
    std::vector<std::pair<int,int>> byDoor;
    byDoor.reserve(nearDoor.size());
    for (const auto& entry : nearDoor) byDoor.emplace_back(entry.second, entry.first);
    std::sort(byDoor.begin(), byDoor.end());
    int cutoff = unreachable;
    for (const auto& [doorDistance, index] : byDoor) {
        if (doorDistance > cutoff) break;
        if (!eligible(index)) continue;
        const int distance = travel(index);
        if (distance == unreachable) continue;
        result.push_back({index, distance, doorDistance});
        if (result.size() == static_cast<std::size_t>(limit)) cutoff = doorDistance;
    }
    std::sort(result.begin(), result.end(), [](const Cell& a, const Cell& b) {
        if (a.doorDistance != b.doorDistance) return a.doorDistance < b.doorDistance;
        if (a.distance != b.distance) return a.distance < b.distance;
        return a.cell < b.cell;
    });
    if (result.size() > static_cast<std::size_t>(limit)) result.resize(limit);
    return result;
}
} // namespace nxminer
