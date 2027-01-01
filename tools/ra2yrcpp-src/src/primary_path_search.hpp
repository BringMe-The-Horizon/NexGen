#pragma once

#include "primary_factory_policy.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <queue>
#include <tuple>
#include <utility>

namespace nxprimary {
// The native graph charges 1000/1414 per axial/diagonal step. Tunnel edges
// charge every travelled step too. Distance to a rectangle containing a goal
// is therefore a consistent lower bound, including directed slopes and decks.
// It only changes search order; neither native edges nor distances change.
class FactoryGoalBound {
    int width_, cells_;
    std::vector<std::array<int, 4>> rectangles_;
public:
    FactoryGoalBound(int width, const std::vector<std::vector<int>>& factories)
        : width_(width), cells_(width * width) {
        for (const auto& nodes : factories) {
            if (nodes.empty()) continue;
            std::array<int, 4> box{width, width, -1, -1};
            for (int node : nodes) {
                const int cell = node % cells_, x = cell % width_, y = cell / width_;
                box[0] = std::min(box[0], x); box[1] = std::min(box[1], y);
                box[2] = std::max(box[2], x); box[3] = std::max(box[3], y);
            }
            rectangles_.push_back(box);
        }
    }
    int operator()(int node) const {
        const int cell = node % cells_, x = cell % width_, y = cell / width_;
        int best = Unreachable;
        for (const auto& box : rectangles_) {
            const int dx = std::max({box[0] - x, 0, x - box[2]});
            const int dy = std::max({box[1] - y, 0, y - box[3]});
            best = std::min(best, 1000 * std::max(dx, dy) + 414 * std::min(dx, dy));
        }
        return best == Unreachable ? 0 : best;
    }
};

struct FactorySearchCounts { unsigned settled = 0; };

// Reverse multi-source A*: every factory's first settled perimeter cell has
// its exact distance to the nearest enemy. The fixed bound is zero at every
// goal, including already-settled goals. No result is inferred from the bound.
template<class Passable, class Incoming>
std::vector<int> boundedFactoryDistances(int nodes, int width,
        const std::vector<int>& targets, const std::vector<std::vector<int>>& factories,
        Passable&& passable, Incoming&& incoming, FactorySearchCounts* counts = nullptr) {
    std::vector<int> result(factories.size(), Unreachable);
    if (targets.empty()) return result;
    std::map<int, std::vector<int>> goals;
    for (int i = 0; i < int(factories.size()); ++i)
        for (int node : factories[i]) goals[node].push_back(i);
    if (goals.empty()) return result;
    const FactoryGoalBound bound(width, factories);
    using Item = std::tuple<std::int64_t, int, int>; // lower bound, exact cost, node
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    std::vector<int> distance(nodes, Unreachable);
    for (int target : targets) if (passable(target) && distance[target] != 0) {
        distance[target] = 0;
        open.emplace(bound(target), 0, target);
    }
    // An empty perimeter is already known to be unreachable. It must not
    // keep the search alive after every actual goal has its exact distance.
    int pending = 0;
    for (const auto& factory : factories) if (!factory.empty()) ++pending;
    while (!open.empty() && pending) {
        const auto item = open.top(); open.pop();
        const int cost = std::get<1>(item), node = std::get<2>(item);
        if (distance[node] != cost) continue;
        if (counts) ++counts->settled;
        const auto goal = goals.find(node);
        if (goal != goals.end()) for (int i : goal->second)
            if (result[i] == Unreachable) { result[i] = cost; --pending; }
        if (!pending) break;
        incoming(node, [&](int previous, int added) {
            if (cost < Unreachable - added && cost + added < distance[previous]) {
                const int next = cost + added;
                distance[previous] = next;
                open.emplace(std::int64_t(next) + bound(previous), next, previous);
            }
        });
    }
    return result;
}
} // namespace nxprimary
