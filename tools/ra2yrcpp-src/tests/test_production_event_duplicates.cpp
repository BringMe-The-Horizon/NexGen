// Real EventClass payloads and ring traversal, without a running game.
#include "ra2/event_list.hpp"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

EventClass produce(int house, int rtti, int heap, int naval = 0) {
  EventClass event(EventType::PRODUCE, false, char(house), 100);
  event.Data.Production = {rtti, heap, naval};
  return EventClass(event);
}
}

int main() {
  using ra2::EventListCtx;
  using ra2::EventListUtil;
  const auto tank = produce(0, 40, 3);
  const auto refinery = produce(0, 7, 15);
  const auto engineer = produce(0, 16, 27);
  require(!EventListUtil::matches(tank, refinery), "tank blocked refinery");
  require(!EventListUtil::matches(tank, engineer), "tank blocked engineer");
  require(!EventListUtil::matches(refinery, engineer), "refinery blocked engineer");
  require(EventListUtil::matches(tank, produce(0, 40, 3)), "same tank was not blocked");
  require(!EventListUtil::matches(tank, produce(0, 40, 17)), "different product was blocked");
  require(!EventListUtil::matches(tank, produce(0, 40, 3, 1)), "naval queue was merged");
  require(!EventListUtil::matches(tank, produce(1, 40, 3)), "different house was blocked");
  EventClass other_type(tank); other_type.Type = EventType::SUSPEND;
  require(!EventListUtil::matches(other_type, tank), "different event type was blocked");

  // Wrapped ring: an unrelated production at the head must not hide a later
  // exact duplicate. Preserve the first exact entry and its timing/index.
  std::array<EventClass, 4> entries{EventClass(engineer), EventClass(tank),
                                  EventClass(refinery), EventClass(refinery)};
  int times[]{10, 11, 12, 13};
  EventListCtx ring{3, 3, 2, entries.data(), times, 4};
  auto found = EventListUtil::find(&ring, tank);
  require(found.e == &entries[1] && found.timing == 11 && found.index == 2,
          "wrapped duplicate lookup changed");
  require(EventListUtil::find(&ring, produce(0, 3, 1)).e == nullptr,
          "absent aircraft order matched another queue");
  ring.count = 1;
  require(EventListUtil::find(&ring, tank).e == nullptr, "lookup read outside active ring");

  ring.count = 3;
  auto pending = EventListUtil::pending_production(&ring, tank);
  require(pending.e == &entries[1] && pending.timing == 11 && pending.index == 2,
          "actual queued production witness was not preserved");
  require(EventListUtil::pending_production(&ring, produce(1, 40, 3)).e == nullptr,
          "another house acknowledged this order");
  require(EventListUtil::pending_production(&ring, produce(0, 40, 3, 1)).e == nullptr,
          "another naval queue acknowledged this order");
  require(EventListUtil::pending_production(&ring, produce(0, 40, 17)).e == nullptr,
          "another product acknowledged this order");
  entries[1].IsExecuted = true;
  require(EventListUtil::pending_production(&ring, tank).e == nullptr,
          "executed production falsely acknowledged a fresh request");
  require(EventListUtil::find(&ring, tank).e == &entries[1],
          "legacy duplicate matching was changed");
  entries[3] = tank;
  entries[3].IsExecuted = true;
  entries[0] = tank;
  const auto original_count = ring.count;
  for (int retry = 0; retry < 1000; ++retry) {
    pending = EventListUtil::pending_production(&ring, tank);
    require(pending.e == &entries[0] && pending.timing == 10 && pending.index == 1,
            "executed head hid a later live pending request");
    require(ring.count == original_count && entries[0].Frame == tank.Frame &&
            !entries[0].IsExecuted, "retry modified or consumed the queued order");
  }
  ring.count = 1;
  require(EventListUtil::pending_production(&ring, tank).e == nullptr,
          "inactive ring slot falsely acknowledged production");
  ring.count = 3;

  // Non-production matching stays exactly as before.
  EventClass place(EventType::PLACE, false, 0, 100);
  place.Data.Place.RTTIType = AbstractType::BuildingType;
  place.Data.Place.HeapID = 9;
  EventClass same_place(place); same_place.Frame = 200;
  require(EventListUtil::matches(same_place, place), "place matching changed");
  same_place.Data.Place.HeapID = 15;
  require(!EventListUtil::matches(same_place, place), "place heap identity lost");
  EventClass sell(EventType::SELLCELL, false, 0, 100);
  sell.Data.SellCell.Cell = {4, 5};
  EventClass other_sell(sell); other_sell.Data.SellCell.Cell.X = 6;
  require(EventListUtil::matches(sell, sell), "same sell cell lost");
  require(!EventListUtil::matches(other_sell, sell), "different sell cell matched");
  EventClass repair(EventType::REPAIR, false, 0, 100);
  require(EventListUtil::matches(repair, repair), "ordinary event matching changed");
  require(EventListUtil::pending_production(&ring, repair).e == nullptr,
          "non-production event was treated as production acceptance");
  std::cout << "Production duplicate, pending acceptance, 1000 read-only retries, queue identity, wrapped ring and legacy event checks passed\n";
}
