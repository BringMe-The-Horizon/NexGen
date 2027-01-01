#pragma once

#include "miner_core.hpp"
#include "primary_path_search.hpp"
#include "ra2/yrpp_export.hpp"
#include <TerrainClass.h>
#include <TerrainTypeClass.h>
#include <set>
#include <array>
#include <chrono>
#include <cstdlib>
#include <memory>

namespace nxprimary {
// Read-only movement profiles for a factory category, even before its first
// unit exists. No dummy engine unit, RNG, mission or native search scratch.
// Native helper ABIs: docs/miner_path_research.md. 0x4D9C60 does not read ECX
// for non-null source/destination cells (also checked by the binary test).
class Paths {
public:
    static constexpr int Width = 512, Cells = Width * Width, Nodes = Cells * 2;
    Paths(HouseClass* owner, bool infantry, bool naval)
        : owner_(owner), naval_(naval), speed_(naval ? SpeedType::Float :
          infantry ? SpeedType::Foot : SpeedType::Track),
          zone_(naval ? MovementZone::Water : infantry ? MovementZone::Infantry : MovementZone::Normal),
          clear_(Nodes, -1), usable_(Cells, -1) {}

    CellClass* cell(int index) const {
        if (index < 0 || index >= Cells) return nullptr;
        CellStruct xy{short(index % Width), short(index / Width)};
        auto* c = MapClass::Instance->TryGetCellAt(xy);
        return c && c->MapCoords == xy ? c : nullptr;
    }
    bool usable(int index) {
        if (index < 0 || index >= Cells) return false;
        if (usable_[index] >= 0) return usable_[index] != 0;
        auto* c = cell(index);
        using Fn = bool (__thiscall*)(MapClass*, const CellStruct*, bool);
        return (usable_[index] = c && reinterpret_cast<Fn>(0x578460)(
            MapClass::Instance, &c->MapCoords, true)) != 0;
    }
    bool clear(int node) {
        if (node < 0 || node >= Nodes) return false;
        if (clear_[node] >= 0) return clear_[node] != 0;
        const bool deck = node >= Cells;
        auto* c = cell(node % Cells);
        bool ok = usable(node % Cells) && c && (!deck || (!naval_ && c->ContainsBridge()));
        if (ok) {
            using Fn = bool (__thiscall*)(CellClass*, SpeedType, bool, bool, int, MovementZone, int, bool);
            const int level = int(static_cast<signed char>(c->Level)) + (deck ? CellClass::BridgeLevels : 0);
            ok = reinterpret_cast<Fn>(0x4834A0)(c, speed_, true, true, -1, zone_, level, true);
        }
        // Ignore temporary traffic, but restore static obstacles masked by the
        // native ignore-infantry/vehicle flags. Conservative: do not crush trees.
        for (auto* o = ok ? (deck ? c->AltObject : c->FirstObject) : nullptr; o; o = o->NextObject) {
            if (o->InLimbo) continue;
            using Fn = AbstractType (__thiscall*)(ObjectClass*);
            const auto type = reinterpret_cast<Fn>((*reinterpret_cast<void***>(o))[0x2C / 4])(o);
            if (type == AbstractType::Terrain) { ok = false; break; }
            if (type == AbstractType::Building) {
                auto* b = static_cast<BuildingClass*>(o);
                if (b->Type && b->Type->InvisibleInGame) continue;
                using Ally = bool (__thiscall*)(HouseClass*, const HouseClass*);
                if (b->Type && b->Type->Gate && b->Owner &&
                    reinterpret_cast<Ally>(0x4F9A50)(owner_, b->Owner)) continue;
                ok = false; break;
            }
        }
        clear_[node] = ok;
        return ok;
    }

    // Explicit tunnel connections retain their travelled segment lengths.
    struct Tube {
        unsigned char abstract[0x24]; CellStruct enter, exit;
        int facing, faces[100], count;
    };
    static_assert(offsetof(Tube, faces) == 0x30 && offsetof(Tube, count) == 0x1C0, "tube ABI");
    const Tube* tube(CellClass* c) const {
        if (naval_ || !c || c->TubeIndex < 0 || c->TubeIndex > 127) return nullptr;
        using Fn = const Tube* (__thiscall*)(CellClass*);
        return reinterpret_cast<Fn>(0x484F20)(c);
    }

    bool step(int from, int toIndex, int direction, int& destination) {
        if (!clear(from) || !usable(toIndex)) return false;
        auto* a = cell(from % Cells); auto* b = cell(toIndex);
        const auto* ta = tube(a); const auto* tb = tube(b);
        if ((ta && !nxminer::tunnel_mouth_allows((direction + 4) % 8, ta->facing)) ||
            (tb && !nxminer::tunnel_mouth_allows(direction, tb->facing))) return false;
        int level = int(static_cast<signed char>(a->Level)) + (from >= Cells ? CellClass::BridgeLevels : 0);
        int delta = level - int(static_cast<signed char>(b->Level));
        bool deck = !naval_ && b->ContainsBridge() && (delta > 1 || delta < -1);
        using Fn = Move (__thiscall*)(void*, CellClass*, int, int*, bool*, CellClass*);
        if (reinterpret_cast<Fn>(0x4D9C60)(nullptr, b, direction, &level, &deck, a) == Move::No)
            return false;
        destination = toIndex + (deck ? Cells : 0);
        return clear(destination);
    }

    // Exterior cells, using the real (possibly nonrectangular) foundation.
    // Enemy buildings are approached from outside, never routed through.
    std::vector<int> perimeter(BuildingClass* b) {
        std::set<int> footprint, edge;
        const int x = b->Location.X / 256, y = b->Location.Y / 256;
        const auto* f = game_GetFoundation(b->Type, false);
        if (!f) return {};
        for (int i = 0; i < 256 && f[i].X != 0x7FFF && f[i].Y != 0x7FFF; ++i) {
            int fx = x + f[i].X, fy = y + f[i].Y;
            if (fx >= 0 && fy >= 0 && fx < Width && fy < Width) footprint.insert(fy * Width + fx);
        }
        for (int p : footprint) for (int d = 0; d < 8; ++d) {
            int ex = p % Width + nxminer::StepX[d], ey = p / Width + nxminer::StepY[d];
            if (ex < 0 || ey < 0 || ex >= Width || ey >= Width) continue;
            int e = ey * Width + ex;
            if (!footprint.count(e) && clear(e)) edge.insert(e);
        }
        return {edge.begin(), edge.end()};
    }

    std::vector<int> distances(const std::vector<int>& targets, const std::vector<std::vector<int>>& factories) {
        static const bool verify = [] {
            const char* flag = std::getenv("RA2AI_VERIFY_PRIMARY_PATHS");
            return flag && flag[0] == '1';
        }();
        static const bool profile = [] {
            const char* flag = std::getenv("RA2AI_PROFILE_PRIMARY_PATHS");
            return flag && flag[0] == '1';
        }();
        using Clock = std::chrono::steady_clock;
        std::unique_ptr<Paths> reference;
        if (verify) reference.reset(new Paths(*this));
        const auto started = (verify || profile) ? Clock::now() : Clock::time_point{};
        if (targets.empty()) return std::vector<int>(factories.size(), Unreachable);
        std::map<int, std::vector<std::pair<int, int>>> tunnelIncoming;
        if (!naval_) for (int i = 0; i < Cells; ++i) {
            auto* c = cell(i); const auto* t = tube(c);
            if (!t || t->enter != c->MapCoords || !clear(i)) continue;
            const int ex = t->exit.X, ey = t->exit.Y;
            if (ex < 0 || ey < 0 || ex >= Width || ey >= Width) continue;
            const int dest = ey * Width + ex;
            const auto* out = tube(cell(dest));
            int cost = nxminer::tunnel_distance(t->enter.X, t->enter.Y, ex, ey, t->faces, t->count);
            if (out && out->enter == t->exit && (out->exit.X || out->exit.Y) && clear(dest) && cost != Unreachable)
                tunnelIncoming[dest].push_back({i, cost});
        }
        FactorySearchCounts counts;
        auto result = boundedFactoryDistances(Nodes, Width, targets, factories,
            [&](int node) { return clear(node); },
            [&](int node, auto&& emit) {
            const int index = node % Cells;
            for (int d = 0; d < 8; ++d) {
                const int x = index % Width - nxminer::StepX[d], y = index / Width - nxminer::StepY[d];
                if (x < 0 || y < 0 || x >= Width || y >= Width) continue;
                for (int layer = 0; layer < (naval_ ? 1 : 2); ++layer) {
                    const int previous = y * Width + x + layer * Cells;
                    int destination = -1;
                    if (step(previous, index, d, destination) && destination == node)
                        emit(previous, nxminer::StepCost[d]);
                }
            }
            const auto tunnel = tunnelIncoming.find(node);
            if (tunnel != tunnelIncoming.end()) for (auto e : tunnel->second) emit(e.first, e.second);
            }, (verify || profile) ? &counts : nullptr);
        const double elapsed = (verify || profile)
            ? std::chrono::duration<double, std::milli>(Clock::now() - started).count() : 0.;
        if (profile) nxlog("NPRIMARYBOUND f=%d house=%d infantry=%d naval=%d targets=%u factories=%u settled=%u ms=%.6f",
            int(Unsorted::CurrentFrame), owner_ ? owner_->ArrayIndex : -1,
            int(speed_ == SpeedType::Foot), int(naval_), unsigned(targets.size()),
            unsigned(factories.size()), counts.settled, elapsed);
        if (verify) {
            const auto before = Clock::now();
            const auto expected = reference->distancesReference(targets, factories);
            const double oldMs = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
            const bool same = result == expected;
            nxlog("NPRIMARYORACLE f=%d house=%d infantry=%d naval=%d factories=%u match=%d old_ms=%.6f new_ms=%.6f",
                int(Unsorted::CurrentFrame), owner_ ? owner_->ArrayIndex : -1,
                int(speed_ == SpeedType::Foot), int(naval_), unsigned(factories.size()), int(same), oldMs, elapsed);
            if (!same) {
                for (size_t i = 0; i < result.size(); ++i)
                    if (result[i] != expected[i]) nxlog("NPRIMARYMISMATCH f=%d house=%d factory=%u old=%d new=%d",
                        int(Unsorted::CurrentFrame), owner_ ? owner_->ArrayIndex : -1,
                        unsigned(i), expected[i], result[i]);
                return expected; // diagnostic fail-safe; still reported as a failed oracle
            }
        }
        return result;
    }

    // Independent pre-optimization Dijkstra retained for opt-in same-frame checks.
    std::vector<int> distancesReference(const std::vector<int>& targets, const std::vector<std::vector<int>>& factories) {
        std::vector<int> result(factories.size(), Unreachable);
        if (targets.empty()) return result;
        static const bool profiling = [] {
            const char* value = std::getenv("RA2AI_PROFILE_PRIMARY_PATHS");
            return value && value[0] == '1';
        }();
        using Clock = std::chrono::steady_clock;
        auto started = profiling ? Clock::now() : Clock::time_point{};
        std::array<double, 4> elapsed{};
        auto mark = [&](int section) {
            if (!profiling) return;
            const auto now = Clock::now();
            elapsed[section] = std::chrono::duration<double, std::milli>(now - started).count();
            started = now;
        };
        unsigned settled = 0;
        std::map<int, std::vector<int>> goals;
        for (int i = 0; i < int(factories.size()); ++i)
            for (int node : factories[i]) goals[node].push_back(i);
        if (goals.empty()) return result;
        mark(0);
        std::map<int, std::vector<std::pair<int, int>>> tunnelIncoming;
        if (!naval_) for (int i = 0; i < Cells; ++i) {
            auto* c = cell(i); const auto* t = tube(c);
            if (!t || t->enter != c->MapCoords || !clear(i)) continue;
            const int ex = t->exit.X, ey = t->exit.Y;
            if (ex < 0 || ey < 0 || ex >= Width || ey >= Width) continue;
            const int dest = ey * Width + ex;
            const auto* out = tube(cell(dest));
            int cost = nxminer::tunnel_distance(t->enter.X, t->enter.Y, ex, ey, t->faces, t->count);
            if (out && out->enter == t->exit && (out->exit.X || out->exit.Y) && clear(dest) && cost != Unreachable)
                tunnelIncoming[dest].push_back({i, cost});
        }
        mark(1);
        using Item = std::pair<int, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
        std::vector<int> distance(Nodes, Unreachable);
        for (int t : targets) if (clear(t) && distance[t] != 0) { distance[t] = 0; open.push({0, t}); }
        mark(2);
        int pending = int(factories.size());
        while (!open.empty() && pending) {
            const auto item = open.top(); open.pop();
            const int cost = item.first, node = item.second;
            if (distance[node] != cost) continue;
            if (profiling) ++settled;
            auto goal = goals.find(node);
            if (goal != goals.end()) for (int i : goal->second)
                if (result[i] == Unreachable) { result[i] = cost; --pending; }
            auto emit = [&](int previous, int added) {
                if (cost < Unreachable - added && cost + added < distance[previous]) {
                    distance[previous] = cost + added; open.push({cost + added, previous});
                }
            };
            const int index = node % Cells;
            for (int d = 0; d < 8; ++d) {
                const int x = index % Width - nxminer::StepX[d], y = index / Width - nxminer::StepY[d];
                if (x < 0 || y < 0 || x >= Width || y >= Width) continue;
                for (int layer = 0; layer < (naval_ ? 1 : 2); ++layer) {
                    const int previous = y * Width + x + layer * Cells;
                    int destination = -1;
                    if (step(previous, index, d, destination) && destination == node)
                        emit(previous, nxminer::StepCost[d]);
                }
            }
            const auto tunnel = tunnelIncoming.find(node);
            if (tunnel != tunnelIncoming.end()) for (auto e : tunnel->second) emit(e.first, e.second);
        }
        mark(3);
        if (profiling) nxlog("NPRIMARYPATH f=%d house=%d infantry=%d naval=%d targets=%u factories=%u goals=%u tunnels=%u settled=%u goals_ms=%.6f tunnels_ms=%.6f seed_ms=%.6f search_ms=%.6f",
            int(Unsorted::CurrentFrame), owner_ ? owner_->ArrayIndex : -1,
            int(speed_ == SpeedType::Foot), int(naval_), unsigned(targets.size()), unsigned(factories.size()),
            unsigned(goals.size()), unsigned(tunnelIncoming.size()), settled,
            elapsed[0], elapsed[1], elapsed[2], elapsed[3]);
        return result;
    }
private:
    HouseClass* owner_; bool naval_; SpeedType speed_; MovementZone zone_;
    std::vector<signed char> clear_, usable_;
};
} // namespace nxprimary
