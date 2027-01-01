#include "primary_path_search.hpp"
#include <cassert>
#include <iostream>
#include <random>

using namespace nxprimary;
using Edges = std::vector<std::vector<std::pair<int, int>>>;

// Independent exhaustive Dijkstra, no heuristic and no early exit at goals.
std::vector<int> reference(const Edges& incoming, const std::vector<bool>& passable,
        const std::vector<int>& targets, const std::vector<std::vector<int>>& factories) {
    using Item = std::pair<int, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    std::vector<int> d(incoming.size(), Unreachable);
    for (int node : targets) if (passable[node] && d[node] != 0) {
        d[node] = 0; open.push({0, node});
    }
    while (!open.empty()) {
        auto item = open.top(); open.pop();
        if (d[item.second] != item.first) continue;
        for (auto edge : incoming[item.second])
            if (item.first < Unreachable - edge.second && item.first + edge.second < d[edge.first]) {
                d[edge.first] = item.first + edge.second;
                open.push({d[edge.first], edge.first});
            }
    }
    std::vector<int> result;
    for (const auto& group : factories) {
        int best = Unreachable;
        for (int node : group) best = std::min(best, d[node]);
        result.push_back(best);
    }
    return result;
}

std::vector<int> check(int width, const Edges& edges, const std::vector<bool>& passable,
        const std::vector<int>& targets, const std::vector<std::vector<int>>& factories) {
    const FactoryGoalBound h(width, factories);
    for (const auto& goal : factories) for (int node : goal) assert(h(node) == 0);
    for (int node = 0; node < int(edges.size()); ++node) for (auto edge : edges[node])
        assert(std::int64_t(h(node)) <= std::int64_t(edge.second) + h(edge.first));
    const auto actual = boundedFactoryDistances(int(edges.size()), width, targets, factories,
        [&](int node) { return passable[node]; },
        [&](int node, auto&& emit) { for (auto edge : edges[node]) emit(edge.first, edge.second); });
    assert(actual == reference(edges, passable, targets, factories));
    return actual;
}

int main() {
    {
        Edges incoming(32);
        incoming[1].push_back({0, 1000});
        incoming[2].push_back({1, 1000});
        incoming[3].push_back({2, 1000});
        incoming[19].push_back({3, 0}); // same projected cell, different deck
        incoming[31].push_back({19, 7000}); // directed, longer travelled tunnel
        const std::vector<bool> passable(32, true);
        assert((check(4, incoming, passable, {31, 31}, {{0}, {2, 3}, {19}, {7}, {}})
            == std::vector<int>{10000, 7000, 7000, Unreachable, Unreachable}));
        assert((check(4, incoming, passable, {0}, {{31}, {3}, {0, 0}})
            == std::vector<int>{Unreachable, Unreachable, 0}));
        check(4, incoming, passable, {}, {{0}, {3}});
        check(4, incoming, passable, {0}, {{}, {}});
        check(4, incoming, passable, {0}, {});
        auto blocked = passable; blocked[31] = false;
        check(4, incoming, blocked, {31}, {{0}, {2}});
        assert((check(4, incoming, passable, {31}, {{19}, {}})
            == std::vector<int>{7000, Unreachable}));
        FactorySearchCounts counts;
        boundedFactoryDistances(32, 4, {31}, {{19}, {}},
            [&](int node) { return passable[node]; },
            [&](int node, auto&& emit) { for (auto edge : incoming[node]) emit(edge.first, edge.second); }, &counts);
        assert(counts.settled < 6); // do not exhaust the six reachable nodes for an empty goal
    }
    {
        Edges incoming(16);
        incoming[15].push_back({1, Unreachable - 11000});
        incoming[15].push_back({2, Unreachable - 10}); // dead end: cost + bound exceeds INT_MAX
        incoming[1].push_back({0, 1000});
        assert((check(4, incoming, std::vector<bool>(16, true), {15}, {{0}, {1}})
            == std::vector<int>{Unreachable - 10000, Unreachable - 11000}));
    }
    std::mt19937 random(20261026);
    constexpr int width = 24, cells = width * width, nodes = cells * 2;
    constexpr int dx[] = {0, 1, 1, 1, 0, -1, -1, -1};
    constexpr int dy[] = {-1, -1, 0, 1, 1, 1, 0, -1};
    for (int trial = 0; trial < 200; ++trial) {
        Edges incoming(nodes);
        std::vector<bool> passable(nodes);
        for (int node = 0; node < nodes; ++node) passable[node] = random() % 5 != 0;
        for (int from = 0; from < nodes; ++from) if (passable[from]) {
            const int cell = from % cells, layer = from / cells;
            for (int dir = 0; dir < 8; ++dir) {
                const int x = cell % width + dx[dir], y = cell / width + dy[dir];
                if (x < 0 || y < 0 || x >= width || y >= width) continue;
                const int deck = random() % 25 == 0 ? 1 - layer : layer;
                const int to = deck * cells + y * width + x;
                if (passable[to] && random() % 4) incoming[to].push_back({from, dir % 2 ? 1414 : 1000});
            }
        }
        // Directed tunnel detours have at least their projected octile length.
        for (int t = 0; t < 15; ++t) {
            const int a = random() % nodes, b = random() % nodes;
            if (!passable[a] || !passable[b]) continue;
            const int x = std::abs(a % width - b % width);
            const int y = std::abs((a % cells) / width - (b % cells) / width);
            incoming[b].push_back({a, 1000 * std::max(x, y) + 414 * std::min(x, y) + 4000});
        }
        std::vector<int> targets;
        for (int i = 0; i < 1 + trial % 70; ++i) targets.push_back(random() % nodes);
        std::vector<std::vector<int>> factories(1 + trial % 9);
        for (auto& group : factories) for (int j = 0; j < trial % 8; ++j)
            group.push_back(random() % nodes);
        check(width, incoming, passable, targets, factories);
    }
    std::cout << "208 primary path cases passed (exact distances, directed edges, decks, tunnels, unreachable and overflow)\n";
}
