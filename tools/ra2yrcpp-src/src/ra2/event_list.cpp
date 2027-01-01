#include "ra2/event_list.hpp"

#include "ra2/yrpp_export.hpp"
#include "utility/serialize.hpp"

#include <stdexcept>

using namespace ra2;

void EventListUtil::elist_apply(EventListCtx* C,
                                std::function<bool(const EventEntry& e)> fn) {
  for (auto i = 0; i < C->count; i++) {
    auto e = get_event(C, i);
    if (fn(e)) {
      break;
    }
  }
}

EventListCtx EventListUtil::from_eventlist(EventListType t) {
  switch (t) {
    case OUT_LIST:
      return EventListCtx::out_list();
    case DO_LIST:
      return EventListCtx::do_list();
    case MEGAMISSION_LIST:
      return EventListCtx::megamission_list();
    default:
      throw std::runtime_error("Invalid EventList type");
  }
}

bool EventListUtil::matches(const EventClass& candidate, const EventClass& E) {
    if (candidate.HouseIndex == E.HouseIndex && candidate.Type == E.Type) {
      if (E.Type == EventType::SELLCELL) {
        return serialize::bytes_equal(&E.Data.SellCell, &candidate.Data.SellCell);
      } else if (E.Type == EventType::PLACE) {
        return E.Data.Place.RTTIType == candidate.Data.Place.RTTIType &&
               E.Data.Place.HeapID == candidate.Data.Place.HeapID;
      } else if (E.Type == EventType::PRODUCE) {
        // Distinct production queues may start in the same network window.
        // A queued tank must not reject a refinery or an engineer order.
        // Keep rejection of the same pending product, including its naval bit.
        return E.Data.Production.RTTI_ID == candidate.Data.Production.RTTI_ID &&
               E.Data.Production.Heap_ID == candidate.Data.Production.Heap_ID &&
               E.Data.Production.IsNaval == candidate.Data.Production.IsNaval;
      } else {
        return true;
      }
    }
    return false;
}

EventEntry EventListUtil::find(EventListCtx* context, const EventClass& E) {
  EventEntry res{};
  auto fn = [&](const EventEntry& e) {
    if (!matches(*e.e, E)) return false;
    res = e;
    return true;
  };
  elist_apply(context, fn);
  return res;
}

EventEntry EventListUtil::find(EventListType t, const EventClass& E) {
  auto context = EventListUtil::from_eventlist(t);
  return find(&context, E);
}

EventEntry EventListUtil::pending_production(EventListCtx* context, const EventClass& query) {
  EventEntry result{};
  if (query.Type != EventType::PRODUCE) return result;
  elist_apply(context, [&](const EventEntry& entry) {
    if (entry.e->IsExecuted || !matches(*entry.e, query)) return false;
    result = entry;
    return true;
  });
  return result;
}

EventEntry EventListUtil::pending_production(EventListType t, const EventClass& query) {
  auto context = from_eventlist(t);
  return pending_production(&context, query);
}
