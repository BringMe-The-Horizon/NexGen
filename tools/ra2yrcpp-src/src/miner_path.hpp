#pragma once

// Ground-harvester route queries. No unit is moved and no engine pathfinding
// scratch/global search state is touched. See docs/miner_path_research.md for
// the checked native ABIs, bridge layers and explicit tunnel transport edges.
#include "miner_core.hpp"
#include "miner_staging_order.hpp"
#include "nexgen_profile.hpp"
#include "ra2/yrpp_export.hpp"
#include <TerrainClass.h>
#include <TerrainTypeClass.h>
#include <set>

namespace nxminer {

class EnginePaths {
public:
    static constexpr int Width = 512;
    static constexpr int CellCount = Width * Width;
    static constexpr int NodeCount = CellCount * 2;

    explicit EnginePaths(UnitClass* unit)
        : unit_(unit), map_(MapClass::Instance), clear_(NodeCount, -1),
          usable_(CellCount, -1) {}

    bool valid() const {
        if (!unit_ || !map_ || !unit_->Type) return false;
        const SpeedType speed = unit_->Type->SpeedType;
        return speed == SpeedType::Track || speed == SpeedType::Wheel ||
               speed == SpeedType::Amphibious;
    }

    // A query owns its caches: discard it after the decision so construction,
    // destroyed bridges and terrain changes are reflected in the next query.
    CellClass* cell(int index) const {
        if (index < 0 || index >= CellCount) return nullptr;
        const CellStruct coords{static_cast<short>(index % Width),
                                static_cast<short>(index / Width)};
        auto* result = map_->TryGetCellAt(coords);
        return result && result->MapCoords == coords ? result : nullptr;
    }

    bool usable(int index) {
        if (index < 0 || index >= CellCount) return false;
        if (usable_[index] >= 0) return usable_[index] != 0;
        auto* value = cell(index);
        using Fn = bool (__thiscall*)(MapClass*, const CellStruct*, bool);
        const bool result = value && reinterpret_cast<Fn>(0x578460)(
            map_, &value->MapCoords, true);
        usable_[index] = result ? 1 : 0;
        return result;
    }

    int sourceNode() const {
        if (!valid() || unit_->TubeIndex >= 0) return -1;
        const int x = unit_->Location.X / 256;
        const int y = unit_->Location.Y / 256;
        if (x < 0 || y < 0 || x >= Width || y >= Width) return -1;
        const int index = y * Width + x;
        auto* here = cell(index);
        if (!here) return -1;
        return index + (unit_->OnBridge && here->ContainsBridge() ? CellCount : 0);
    }

    // Strict ore connectivity is ground -> ground. Ore under a bridge is not
    // joined to its deck, and a highway over the ore never makes it reachable.
    bool canStep(int fromCell, int toCell, int direction) {
        int destination = -1;
        return step(fromCell, toCell, direction, destination) && destination == toCell;
    }

    int fromDoorToOre(int door,int target,int limit) {
        if(!valid() || door<0 || target<0 || limit<=0)return Unreachable;
        RouteSearch search(NodeCount,door);
        return search.terminal({{target,0}},[&](int from,auto emit){neighbours(from,emit);},limit);
    }

    // Leave the docking lane even if the refinery belongs to a pocket
    // with no reachable ore. Prefer a clear cell several steps out.
    // A miner holding no reservation may be waiting on a neighbour's ore.
    // One passable step only, never through the approaching miner.
    int waitingExit(int from, int claimant, const std::set<int>& reserved) {
        if (!valid() || sourceNode() != from || from < 0 || from >= CellCount) return -1;
        const int fx = from % Width, fy = from / Width;
        int best = -1, bestScore = -1;
        for (int d = 0; d < 8; ++d) {
            const int x = fx + StepX[d], y = fy + StepY[d];
            if (x < 0 || x >= Width || y < 0 || y >= Width) continue;
            const int dot = StepX[d] * (fx - claimant % Width) + StepY[d] * (fy - claimant / Width);
            if (dot < 0) continue;
            const int next = y * Width + x;
            int dest = -1;
            if (reserved.count(next) || !waitingCellClear(next) ||
                !step(from,next,d,dest) || dest != next) continue;
            const int score = 2 * dot + (StepX[d] == 0 || StepY[d] == 0);
            if (score > bestScore) { best = next; bestScore = score; }
        }
        return best;
    }

    // An apparently free bay next to the dock can be entirely enclosed
    // by buildings. Keep a normal exit if its component reaches ore or
    // leaves the existing clearance search area. Include bridges and
    // tunnels just as for the actual trip. Mobile traffic is not a wall.
    static constexpr int ClearanceRange = 4;
    template<class HasOre>
    bool enclosedExit(int door, int start, HasOre hasOre) {
        if (!valid() || start < 0 || start >= CellCount || !nodeClear(start)) return false;
        std::vector<int> pending{start};
        std::set<int> seen{start};
        while (!pending.empty()) {
            const int current = pending.back();
            pending.pop_back();
            const int index = current % CellCount;
            if (std::abs(index % Width - door % Width) > ClearanceRange ||
                std::abs(index / Width - door / Width) > ClearanceRange ||
                (current < CellCount && hasOre(index))) return false;
            neighbours(current, [&](int next, int) {
                if (seen.insert(next).second) pending.push_back(next);
            });
        }
        return true;
    }

    bool openStagingCell(int index) {
        return index >= 0 && index < CellCount && waitingCellClear(index);
    }

    int clearanceCell(int door) {
        int best=-1,passable=-1;
        for(int d=0;d<8;++d) {
            int from=door;
            for(int k=1;k<=ClearanceRange;++k) {
                const int x=from%Width+StepX[d],y=from/Width+StepY[d];
                if(x<0 || y<0 || x>=Width || y>=Width)break;
                const int next=y*Width+x;
                int dest=-1;
                if(!step(from,next,d,dest) || dest!=next)break;
                if(k>=2 || passable<0)passable=next;
                if(waitingCellClear(next)) {
                    best=next;
                    if(k>=3)return next;
                }
                from=next;
            }
        }
        return best>=0 ? best : passable;
    }

    Routes distancesFromUnit() {
        nxprofile::MinerScope profile(3,static_cast<int>(Unsorted::CurrentFrame));
        const int source = sourceNode();
        return graph_routes(NodeCount, source, [&](int from, auto emit) {
            neighbours(from,emit);
        });
    }

    Choice chooseInFieldFromUnit(const std::vector<int>& cells,
                                const std::vector<uint8_t>& kind,
                                const std::vector<int>& claimed,int gemExtraDistance) {
        nxprofile::MinerScope profile(3,static_cast<int>(Unsorted::CurrentFrame));
        return graph_choose_in_field(NodeCount,sourceNode(),cells,kind,claimed,
            [&](int from,auto emit){neighbours(from,emit);},gemExtraDistance);
    }

    Choice chooseFieldFromUnit(const Fields& fields,const std::vector<uint8_t>& kind,
                              const std::vector<int>& reservations,
                              const std::vector<int>& claimed,int cellsPerMiner,
                              int minimumCells,int gemExtraDistance,Routes* selectedRoutes,
                              int fromDoor = -1) {
        nxprofile::MinerScope profile(3,static_cast<int>(Unsorted::CurrentFrame));
        return graph_choose(NodeCount,fromDoor < 0 ? sourceNode() : fromDoor,fields,kind,reservations,claimed,
            [&](int from,auto emit){neighbours(from,emit);},
            cellsPerMiner,minimumCells,gemExtraDistance,selectedRoutes);
    }

    int distanceToCell(const Routes& routes, int index, bool bridge = false) const {
        if (index < 0 || index >= CellCount) return Unreachable;
        const int node = index + (bridge ? CellCount : 0);
        return node < static_cast<int>(routes.distance.size())
            ? routes.distance[node] : Unreachable;
    }

    // Native refinery docks can be inside their foundation (NAREFN's dock is
    // origin + (3, 1)). Only this final docking region may ignore its refinery;
    // the ordinary ore-route graph and its cached clearance remain unchanged.
    int distanceToDock(const Routes& routes, BuildingClass* refinery, int index) {
        if (!valid() || !refinery || refinery->InLimbo ||
            !usable(index) || !nodeClear(index, refinery)) return Unreachable;
        return terminal_distance(routes, index,
            [&](int node) { return containsBuilding(node, refinery); },
            [&](int current, auto emit) {
                const int currentIndex = current % CellCount;
                const int x = currentIndex % Width, y = currentIndex / Width;
                for (int direction = 0; direction < 8; ++direction) {
                    const int px = x - StepX[direction], py = y - StepY[direction];
                    if (px < 0 || py < 0 || px >= Width || py >= Width) continue;
                    const int previousIndex = py * Width + px;
                    for (int layer = 0; layer < 2; ++layer) {
                        const int previous = previousIndex + layer * CellCount;
                        if (!nodeClear(previous, refinery)) continue;
                        int destination = -1;
                        if (stepImpl(previous, currentIndex, direction,
                                     destination, refinery) && destination == current)
                            emit(previous, StepCost[direction]);
                    }
                }
            });
    }

    int distanceToDockFromUnit(BuildingClass* refinery,int index) {
        nxprofile::MinerScope profile(3,static_cast<int>(Unsorted::CurrentFrame));
        const auto entries=dockEntries(refinery,index);
        return graph_terminal_distance(NodeCount,sourceNode(),entries,
            [&](int from,auto emit){neighbours(from,emit);});
    }

    int distanceToDock(RouteSearch& search,BuildingClass* refinery,int index,int limit=Unreachable) {
        nxprofile::MinerScope profile(3,static_cast<int>(Unsorted::CurrentFrame));
        return search.terminal(dockEntries(refinery,index),
            [&](int from,auto emit){neighbours(from,emit);},limit);
    }

    std::map<int,int> dockEntries(BuildingClass* refinery,int index) {
        if(!valid() || !refinery || refinery->InLimbo ||
           !usable(index) || !nodeClear(index,refinery))return {};
        return terminal_entries(NodeCount,index,
            [&](int node){return containsBuilding(node,refinery);},
            [&](int current,auto emit) {
                const int currentIndex=current%CellCount;
                const int x=currentIndex%Width,y=currentIndex/Width;
                for(int direction=0;direction<8;++direction) {
                    const int px=x-StepX[direction],py=y-StepY[direction];
                    if(px<0 || py<0 || px>=Width || py>=Width)continue;
                    for(int layer=0;layer<2;++layer) {
                        const int previous=py*Width+px+layer*CellCount;
                        if(!nodeClear(previous,refinery))continue;
                        int destination=-1;
                        if(stepImpl(previous,currentIndex,direction,destination,refinery) &&
                           destination==current)emit(previous,StepCost[direction]);
                    }
                }
            });
    }

    struct StagingCell {
        int cell;
        int distance;      // This vehicle's complete route to the waiting cell.
        int doorDistance;  // Local directed route from waiting cell to dock.
    };

    // Default refinery waiting apron. Preserve the complete turning area,
    // east entrance lane and north departure lane; actual partial_04 recording
    // enters via dock+(2,1), dock+(1,1), and leaves via dock+(0,-1/-2).
    static bool stagingOffsetSafe(int dx, int dy) {
        const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        if (std::max(ax, ay) > 6 || std::max(ax, ay) < 3) return false;
        if (dx >= 0 && ay <= 1) return false;
        if (dy < 0 && ax <= 1) return false;
        return true;
    }

    // This is a parking query only; it neither reserves a dock nor changes
    // field assignments, normal clearance or the ordinary route graph. Pass
    // previously allocated waiting cells (or extra active entrance-path cells)
    // in reservedCells; the returned choices leave one cell of separation.
    std::vector<StagingCell> stagingCandidates(const Routes& routes,
            BuildingClass* refinery, int dockCell,
            const std::vector<int>& reservedCells = {}, int maxCandidates = 12) {
        return stagingCandidatesWith([&](int index){return distanceToCell(routes,index);},
            refinery,dockCell,reservedCells,maxCandidates);
    }

    std::vector<StagingCell> stagingCandidates(RouteSearch& search,
            BuildingClass* refinery,int dockCell,
            const std::vector<int>& reservedCells={},int maxCandidates=12) {
        nxprofile::MinerScope profile(3,static_cast<int>(Unsorted::CurrentFrame));
        return stagingCandidatesWith([&](int index) {
            return search.cell(index,[&](int from,auto emit){neighbours(from,emit);});
        },refinery,dockCell,reservedCells,maxCandidates);
    }

    template<class Distance>
    std::vector<StagingCell> stagingCandidatesWith(Distance distance,
            BuildingClass* refinery,int dockCell,
            const std::vector<int>& reservedCells,int maxCandidates) {
        std::vector<StagingCell> result;
        if (!valid() || !refinery || refinery->InLimbo || !refinery->IsAlive ||
            !usable(dockCell) || !nodeClear(dockCell, refinery) || maxCandidates <= 0)
            return result;
        const int dockX = dockCell % Width, dockY = dockCell / Width;

        // Reverse search around the refinery gives a real local approach
        // distance. Once outside the terminal foundation, do not enter it
        // again: it cannot become a shortcut between outside waiting cells.
        using Node = std::pair<int, int>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        std::map<int, int> nearDoor;
        nearDoor.emplace(dockCell, 0);
        open.push({0, dockCell});
        while (!open.empty()) {
            const Node item = open.top(); open.pop();
            const int distance = item.first, current = item.second;
            if (nearDoor[current] != distance) continue;
            const int index = current % CellCount;
            const int x = index % Width, y = index / Width;
            const bool inside = containsBuilding(current, refinery);
            BuildingClass* ignored = inside ? refinery : nullptr;
            for (int direction = 0; direction < 8; ++direction) {
                const int px = x - StepX[direction], py = y - StepY[direction];
                if (px < 0 || py < 0 || px >= Width || py >= Width ||
                    px < dockX - 8 || px > dockX + 8 ||
                    py < dockY - 8 || py > dockY + 8) continue;
                const int nextDistance = distance + StepCost[direction];
                if (nextDistance > 12000) continue;
                const int previousIndex = py * Width + px;
                for (int layer = 0; layer < 2; ++layer) {
                    const int previous = previousIndex + layer * CellCount;
                    if ((!inside && containsBuilding(previous, refinery)) ||
                        !nodeClear(previous, ignored)) continue;
                    int destination = -1;
                    if (!stepImpl(previous, index, direction, destination, ignored) ||
                        destination != current) continue;
                    const auto found = nearDoor.find(previous);
                    if (found != nearDoor.end() && found->second <= nextDistance) continue;
                    nearDoor[previous] = nextDistance;
                    open.push({nextDistance, previous});
                }
            }
        }

        auto eligible = [&](int index) {
            if (index >= CellCount) return false; // never park on bridge decks
            const int x = index % Width, y = index / Width;
            if (!stagingOffsetSafe(x - dockX, y - dockY)) return false;
            if (!waitingCellClear(index)) return false;
            bool reserved = false;
            for (int other : reservedCells) {
                if (other < 0 || other >= CellCount) continue;
                const int dx = x - other % Width, dy = y - other / Width;
                if (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1) {
                    reserved = true;
                    break;
                }
            }
            if (reserved) return false;

            // Keep narrow one-cell passages available for traffic. A parking
            // cell needs several traversable exits, including axial exits.
            int exits = 0, axialExits = 0;
            for (int direction = 0; direction < 8; ++direction) {
                const int nx = x + StepX[direction], ny = y + StepY[direction];
                if (nx < 0 || ny < 0 || nx >= Width || ny >= Width) continue;
                int destination = -1;
                if (step(index, ny * Width + nx, direction, destination) &&
                    destination < CellCount) {
                    ++exits;
                    if (direction % 2 == 0) ++axialExits;
                }
            }
            return exits >= 4 && axialExits >= 2;
        };
        return rank_staging<StagingCell>(nearDoor, maxCandidates, Unreachable, eligible, distance);
    }

    std::vector<int> groundDistances(const Routes& routes) const {
        std::vector<int> result(CellCount, Unreachable);
        const int count = std::min(CellCount, static_cast<int>(routes.distance.size()));
        std::copy_n(routes.distance.begin(), count, result.begin());
        return result;
    }

    // Output is a layer-specific node. sourceLevel is the hypothetical path
    // node's level, never the vehicle's real current level for a remote edge.
    // Bind only the assignment query of a harvester that has just
    // finished unloading. No shared path state or occupancy is changed.
    bool departing(BuildingClass* refinery,const CellStruct* body) {
        const int source=sourceNode();
        if(!refinery || !body || source<0 || source>=CellCount ||
           !refinery->Type || !refinery->Type->Refinery ||
           refinery->Owner!=unit_->Owner || !containsBuilding(source,refinery))return false;
        std::vector<int> cells;
        for(int i=0;i<256;++i){
            if(body[i].X==0x7fff && body[i].Y==0x7fff){
                if(std::find(cells.begin(),cells.end(),source)==cells.end())return false;
                departure_=refinery;
                departureCells_=std::move(cells);
                return true;
            }
            const int x=refinery->Location.X/256+body[i].X;
            const int y=refinery->Location.Y/256+body[i].Y;
            if(x<0 || x>=Width || y<0 || y>=Width)return false;
            cells.push_back(y*Width+x);
        }
        return false;
    }

    bool step(int fromNode, int toIndex, int direction, int& destination) {
        // Only an interior edge can ignore this one refinery. After
        // leaving it, re-entry and crossing it as a shortcut are illegal.
        if(departure_ && fromNode<CellCount &&
           std::find(departureCells_.begin(),departureCells_.end(),fromNode)!=departureCells_.end() &&
           std::find(departureCells_.begin(),departureCells_.end(),toIndex)!=departureCells_.end()){
            return stepImpl(fromNode,toIndex,direction,destination,departure_) && destination==toIndex;
        }
        return stepImpl(fromNode, toIndex, direction, destination, nullptr);
    }

private:
    template<class Emit>
    void neighbours(int from,Emit emit) {
        const int index=from%CellCount;
        const int x=index%Width,y=index/Width;
        for(int direction=0;direction<8;++direction) {
            const int nx=x+StepX[direction],ny=y+StepY[direction];
            if(nx<0 || ny<0 || nx>=Width || ny>=Width)continue;
            int destination=-1;
            if(step(from,ny*Width+nx,direction,destination))
                emit(destination,StepCost[direction]);
        }
        int destination=-1,cost=0;
        if(tunnelEdge(from,destination,cost))emit(destination,cost);
    }

    bool waitingCellClear(int index) {
        auto* value = cell(index);
        if (!value || !nodeClear(index) || value->ContainsBridge() || value->TubeIndex >= 0)
            return false;
        if (value->OverlayTypeIndex >= 0) {
            auto* overlays = OverlayTypeClass::Array.get();
            if (!overlays || value->OverlayTypeIndex >= overlays->Count) return false;
            auto* overlay = overlays->Items[value->OverlayTypeIndex];
            if (overlay && overlay->Tiberium) return false;
        }
        for (ObjectClass* object = value->FirstObject; object; object = object->NextObject) {
            if (object == unit_ || object->InLimbo || !object->IsAlive) continue;
            using TypeFn = AbstractType (__thiscall*)(ObjectClass const*);
            const auto vtable = *reinterpret_cast<void***>(object);
            const auto type = reinterpret_cast<TypeFn>(vtable[0x2C / sizeof(void*)])(object);
            if (type == AbstractType::Unit || type == AbstractType::Infantry ||
                type == AbstractType::Building || type == AbstractType::Terrain)
                return false;
        }
        return true;
    }

    // Checked against the original TubeClass constructor, GetTunnel and
    // UnitClass::UpdateTube. This is a read-only view, not an engine object.
    struct Tube {
        unsigned char abstract[0x24];
        CellStruct enter, exit;
        int facing;
        int faces[100];
        int faceCount;
    };
    static_assert(offsetof(Tube, enter) == 0x24 && offsetof(Tube, exit) == 0x28 &&
                  offsetof(Tube, faces) == 0x30 && offsetof(Tube, faceCount) == 0x1C0,
                  "Native TubeClass layout mismatch");

    const Tube* tube(CellClass* value) const {
        if (!value || value->TubeIndex < 0) return nullptr;
        using Fn = const Tube* (__thiscall*)(CellClass const*);
        // Native function validates TubeIndex against the live array count.
        return reinterpret_cast<Fn>(0x484F20)(value);
    }

    bool tunnelEdge(int fromNode, int& destination, int& cost) {
        if (fromNode < 0 || fromNode >= CellCount) return false;
        auto* from = cell(fromNode);
        // Actual movement stores the index in signed char Unit::TubeIndex.
        if (!from || from->TubeIndex < 0 || from->TubeIndex > 127) return false;
        auto cached = tunnels_.find(fromNode);
        if (cached == tunnels_.end()) {
            std::pair<int, int> edge{-1, Unreachable};
            const auto* value = tube(from);
            if (value && value->enter == from->MapCoords &&
                value->exit.X >= 0 && value->exit.Y >= 0 &&
                value->exit.X < Width && value->exit.Y < Width &&
                tunnel_mouth_allows(value->facing, value->facing)) {
                const int target = value->exit.Y * Width + value->exit.X;
                const auto* exitTube = tube(cell(target));
                const int length = tunnel_distance(value->enter.X, value->enter.Y,
                    value->exit.X, value->exit.Y, value->faces, value->faceCount);
                // Native IsCellOccupied(direction=8) requires a valid tube at
                // the destination with a nonempty exit. Static blockers there
                // remain obstacles; temporary traffic can clear the exit.
                if (exitTube && exitTube->enter == value->exit &&
                    (exitTube->exit.X != 0 || exitTube->exit.Y != 0) &&
                    length != Unreachable && usable(target) && nodeClear(target))
                    edge = {target, length};
            }
            cached = tunnels_.emplace(fromNode, edge).first;
        }
        destination = cached->second.first;
        cost = cached->second.second;
        return destination >= 0 && cost != Unreachable;
    }

    bool stepImpl(int fromNode, int toIndex, int direction, int& destination,
                  BuildingClass* dockingRefinery) {
        if (!valid() || fromNode < 0 || fromNode >= NodeCount ||
            toIndex < 0 || toIndex >= CellCount || direction < 0 || direction >= 8)
            return false;
        const int fromIndex = fromNode % CellCount;
        if (!usable(fromIndex) || !usable(toIndex)) return false;
        if (toIndex % Width != fromIndex % Width + StepX[direction] ||
            toIndex / Width != fromIndex / Width + StepY[direction]) return false;
        auto* from = cell(fromIndex);
        auto* to = cell(toIndex);
        const bool sourceBridge = fromNode >= CellCount;
        if (sourceBridge && !from->ContainsBridge()) return false;
        // Match native Unit::IsCellOccupied's mouth-facing cones before its
        // height check. The underground connection itself is a separate edge.
        const auto* fromTube = tube(from);
        const auto* toTube = tube(to);
        if ((toTube && !tunnel_mouth_allows(direction, toTube->facing)) ||
            (fromTube && !tunnel_mouth_allows((direction + 4) % 8, fromTube->facing)))
            return false;

        int level = static_cast<signed char>(from->Level) +
                    (sourceBridge ? CellClass::BridgeLevels : 0);
        const int difference = level - static_cast<signed char>(to->Level);
        bool targetBridge = to->ContainsBridge() &&
                            (difference > 1 || difference < -1);
        using TransitionFn = Move (__thiscall*)(UnitClass*, CellClass*, int,
                                                int*, bool*, CellClass*);
        const Move transition = reinterpret_cast<TransitionFn>(0x4D9C60)(
            unit_, to, direction, &level, &targetBridge, from);
        if (transition == Move::No) return false;
        destination = toIndex + (targetBridge ? CellCount : 0);
        return nodeClear(destination, dockingRefinery);
    }

    bool containsBuilding(int node, BuildingClass* building) const {
        if (node < 0 || node >= NodeCount) return false;
        auto* value = cell(node % CellCount);
        if (!value) return false;
        for (ObjectClass* object = node >= CellCount ? value->AltObject : value->FirstObject;
             object; object = object->NextObject)
            if (object == building && !object->InLimbo) return true;
        return false;
    }

    bool nodeClear(int node, BuildingClass* dockingRefinery = nullptr) {
        if (node < 0 || node >= NodeCount) return false;
        if (!dockingRefinery && clear_[node] >= 0) return clear_[node] != 0;
        const bool bridge = node >= CellCount;
        auto* value = cell(node % CellCount);
        bool result = value && (!bridge || value->ContainsBridge());
        if (result) {
            using ClearFn = bool (__thiscall*)(CellClass*, SpeedType, bool, bool,
                                               int, MovementZone, int, bool);
            const int level = static_cast<signed char>(value->Level) +
                              (bridge ? CellClass::BridgeLevels : 0);
            // Last argument permits bridge cells; explicit level selects the
            // correct surface. -1 would silently prefer the bridge deck.
            result = reinterpret_cast<ClearFn>(0x4834A0)(
                value, unit_->Type->SpeedType, true, true, -1,
                unit_->Type->MovementZone, level, true);
        }
        if (result && !bridge &&
            static_cast<int>(unit_->Type->MovementRestrictedTo) >= 0 &&
            value->LandType != unit_->Type->MovementRestrictedTo)
            result = false;

        // IsClearToMove's ignore flags also mask static occupation bits. Put
        // those back by inspecting the actual static contents on this layer.
        // Moving/stationary units and infantry deliberately reserve no route
        // obstacle, including our own refinery queue and newly produced cows.
        for (ObjectClass* object = result ? (bridge ? value->AltObject : value->FirstObject)
                                          : nullptr;
             object; object = object->NextObject) {
            if (object->InLimbo || object == unit_ || object == dockingRefinery) continue;
            using TypeFn = AbstractType (__thiscall*)(ObjectClass const*);
            const auto vtable = *reinterpret_cast<void***>(object);
            const auto type = reinterpret_cast<TypeFn>(vtable[0x2C / sizeof(void*)])(object);
            if (type == AbstractType::Building) {
                auto* building = static_cast<BuildingClass*>(object);
                if (building->Type && building->Type->InvisibleInGame) continue;
                if (building->Type && building->Type->Gate &&
                    building->Owner && unit_->Owner) {
                    using AlliedFn = bool (__thiscall*)(HouseClass*, HouseClass const*);
                    if (reinterpret_cast<AlliedFn>(0x4F9A50)(building->Owner, unit_->Owner))
                        continue;
                }
                result = false;
                break;
            }
            if (type == AbstractType::Terrain) {
                const auto* terrain = static_cast<TerrainClass*>(object);
                if (terrain->Type && terrain->Type->Crushable && unit_->Type->Crusher)
                    continue;
                result = false;
                break;
            }
        }
        if (!dockingRefinery) clear_[node] = result ? 1 : 0;
        return result;
    }

    BuildingClass* departure_=nullptr;
    std::vector<int> departureCells_;
    UnitClass* unit_;
    MapClass* map_;
    std::vector<signed char> clear_;
    std::vector<signed char> usable_;
    std::map<int, std::pair<int, int>> tunnels_;
};

} // namespace nxminer
