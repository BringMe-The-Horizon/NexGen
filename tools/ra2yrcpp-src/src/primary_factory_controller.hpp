#pragma once

// Included after sell_controller.hpp and the house-targeted Event helpers.
#include "primary_factory_policy.hpp"
#include "primary_factory_paths.hpp"
#include <cmath>

namespace nxprimary {
struct GroupState {
    int checked = -10000, switched = -10000, revision = -1;
    bool deferred = false;
};
static std::map<std::pair<DWORD, int>, GroupState> groups;
struct Setting {
    const char* key;
    Mode mode = Mode::Default;
    int revision = 0;
};
static Setting settings[2]{{"PrimaryFactoryMode"}, {"PrimaryAirFactoryMode"}};
inline const Setting& settingFor(int group) { return settings[group == 3 ? 1 : 0]; }
static FILETIME stamp{};
static bool haveStamp = false;
static int configFrame = -10000, lastFrame = -1, workFrame = -10000;

inline void readConfig(int now) {
    if (now >= configFrame && now - configFrame < 60) return;
    configFrame = now;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    const bool exists = GetFileAttributesExA(".\\NexGen.ini", GetFileExInfoStandard, &attr);
    if (exists) {
        if (haveStamp && CompareFileTime(&attr.ftLastWriteTime, &stamp) == 0) return;
        stamp = attr.ftLastWriteTime; haveStamp = true;
    } else haveStamp = false;
    for (auto& setting : settings) {
        Mode next = Mode::Default;
        if (exists) {
            char value[128]{};
            GetPrivateProfileStringA("FinishingTouches", setting.key, "Default",
                                    value, sizeof(value), ".\\NexGen.ini");
            if (!parseMode(value, next)) {
                nxlog("NPRIMARY invalid %s='%s'; keeping %s", setting.key, value, modeName(setting.mode));
                continue; // an invalid key must not block the other setting
            }
        }
        if (next != setting.mode || setting.revision == 0) {
            setting.mode = next; ++setting.revision;
            nxlog("NPRIMARY config %s=%s", setting.key, modeName(setting.mode));
        }
    }
}
inline AbstractType kind(ObjectClass* object) {
    using Fn = AbstractType (__thiscall*)(ObjectClass*);
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(object))[0x2C / 4])(object);
}
inline int category(BuildingClass* b) {
    if (!nxsellctl::completed(b) || b->Deactivated || b->EMPLockRemaining || b->BeingWarpedOut ||
        (b->Type->Powered && !b->HasPower)) return -1;
    if (b->Type->Factory == AbstractType::InfantryType) return 0;
    if (b->Type->Factory == AbstractType::UnitType) return b->Type->Naval ? 2 : 1;
    if (b->Type->Factory == AbstractType::AircraftType) return 3;
    return -1; // construction yards, cloning vats, refineries, etc.
}
inline bool enemy(TechnoClass* t, HouseClass* h) {
    if (!t || !t->IsAlive || t->Health <= 0 || t->InLimbo || !t->IsOnMap ||
        !t->Owner || t->Owner == h || t->Owner->Defeated || !t->Owner->Type ||
        t->Owner->Type->MultiplayPassive || t->Owner == HouseClass::Observer ||
        t->BeingWarpedOut)
        return false;
    // Match the bot's existing full-map perception. DiscoveredByComputer is
    // not updated by the external bot and is not a per-house visibility mask.
    using Fn = bool (__thiscall*)(HouseClass*, const HouseClass*);
    return !reinterpret_cast<Fn>(0x4F9A50)(h, t->Owner);
}

inline bool busy(HouseClass* h, int group) {
    auto* factories = FactoryClass::Array.get();
    if (!factories) return false;
    for (int i = 0; i < factories->Count; ++i) {
        auto* f = factories->Items[i];
        if (!f || f->Owner != h || !f->Object) continue;
        const auto type = kind(f->Object);
        if (group == 0 && type == AbstractType::Infantry) return true;
        if (group == 3 && type == AbstractType::Aircraft) return true;
        if ((group == 1 || group == 2) && type == AbstractType::Unit) {
            auto* unit = static_cast<UnitClass*>(f->Object);
            if (unit->Type && unit->Type->Naval == (group == 2)) return true;
        }
    }
    return false;
}

inline void evaluate(HouseClass* h, int group, const std::vector<BuildingClass*>& factories,
                     GroupState& state, int now) {
    const DWORD started = GetTickCount();
    const bool wasDeferred = state.deferred;
    state.deferred = false;
    const auto& setting = settingFor(group);
    const Mode mode = setting.mode;
    if (mode == Mode::Default) return;
    std::vector<TechnoClass*> enemies;
    auto* technos = TechnoClass::Array.get();
    if (!technos) return;
    for (int i = 0; i < technos->Count; ++i) {
        auto* t = technos->Items[i];
        if (!enemy(t, h)) continue;
        const auto type = kind(t);
        if (type == AbstractType::Building || type == AbstractType::Unit ||
            type == AbstractType::Infantry || type == AbstractType::Aircraft) enemies.push_back(t);
    }
    if (enemies.empty()) return;
    std::vector<int> distance(factories.size(), Unreachable);
    {
        // Airfields use the tracked ground route too: rank the building's
        // exposure to approaching enemies, not its aircraft's flight distance.
        Paths paths(h, group == 0, group == 2);
        std::vector<int> targets;
        for (auto* t : enemies) {
            if (kind(t) == AbstractType::Building) {
                auto edge = paths.perimeter(static_cast<BuildingClass*>(t));
                targets.insert(targets.end(), edge.begin(), edge.end());
            } else {
                const int x = t->Location.X / 256, y = t->Location.Y / 256;
                if (x < 0 || y < 0 || x >= Paths::Width || y >= Paths::Width) continue;
                const int node = y * Paths::Width + x + (t->OnBridge ? Paths::Cells : 0);
                if (paths.clear(node)) targets.push_back(node);
            }
        }
        std::vector<std::vector<int>> origins;
        for (auto* b : factories) origins.push_back(paths.perimeter(b));
        distance = paths.distances(targets, origins);
    }
    int current = -1;
    for (int i = 0; i < int(factories.size()); ++i) if (factories[i]->IsPrimaryFactory) { current = i; break; }
    const bool changed = state.revision != setting.revision || wasDeferred;
    state.revision = setting.revision;
    const int selected = choose(mode, distance, current, now - state.switched, changed);
    if (selected < 0) return;
    // AI HousePlace can lose an in-flight product if Primary changes while its
    // factory owns the object. Let that product finish at its original exit.
    // Re-evaluate at the delivery/new-order boundary, including same-frame IPC.
    if (busy(h, group)) {
        state.deferred = true;
        if (!wasDeferred) nxlog("NPRIMARY defer f=%d house=%d category=%d reason=production-in-flight", now, h->ArrayIndex, group);
        return;
    }
    auto* b = factories[selected];
    // The same Primary event as double-clicking: native clears only this
    // owner's same Factory/Naval category. In-flight production is deferred above.
    // Never call the misnamed 0x447E90 function in the RE archive.
    NxEventClass event{};
    event.Type = 17;
    event.HouseIndex = static_cast<int8_t>(h->ArrayIndex);
    game_TargetCtor(&event.Data.Mega.Whom, b);
    game_EventExecute(&event);
    if (b->IsPrimaryFactory) state.switched = now;
    nxlog("NPRIMARY select f=%d house=%d category=%d mode=%s old=%p new=%p type=%s distance=%d previous=%d applied=%d ms=%lu",
          now, h->ArrayIndex, group, modeName(mode), current < 0 ? nullptr : factories[current], b,
          b->Type->ID, distance[selected], current < 0 ? -1 : distance[current], int(b->IsPrimaryFactory),
          static_cast<unsigned long>(GetTickCount() - started));
}
inline void productionBoundary(HouseClass* h, int rtti, bool naval) {
    if (!g_ai_disabled || !nxsellctl::ai(h)) return;
    const int now = static_cast<int>(Unsorted::CurrentFrame);
    readConfig(now);
    const int group = rtti == int(AbstractType::InfantryType) ? 0 :
                      rtti == int(AbstractType::AircraftType) ? 3 :
                      rtti == int(AbstractType::UnitType) ? (naval ? 2 : 1) : -1;
    if (group < 0 || settingFor(group).mode == Mode::Default) return;
    auto found = groups.find({h->UniqueID, group});
    if (found == groups.end() || !found->second.deferred || busy(h, group)) return;
    std::vector<BuildingClass*> factories;
    for (int i = 0; i < h->Buildings.Count; ++i) {
        auto* b = h->Buildings.Items[i];
        if (b && b->Owner == h && category(b) == group) factories.push_back(b);
    }
    found->second.checked = now;
    evaluate(h, group, factories, found->second, now);
}
inline void tick() {
    const int now = static_cast<int>(Unsorted::CurrentFrame);
    if (now < lastFrame) {
        groups.clear(); configFrame = workFrame = -10000; haveStamp = false;
    }
    lastFrame = now;
    readConfig(now);
    if ((settings[0].mode == Mode::Default && settings[1].mode == Mode::Default) || now - workFrame < 8) return;
    auto* houses = HouseClass::Array.get();
    if (!houses) return;
    // At most one category query per eight simulation frames. Every group has
    // its own refresh/cooldown; the first AI cannot starve later houses.
    HouseClass* selectedHouse = nullptr;
    int selectedGroup = -1, oldest = now;
    std::vector<BuildingClass*> selectedBuildings;
    for (int i = 0; i < houses->Count; ++i) {
        auto* h = houses->Items[i];
        if (!nxsellctl::ai(h)) continue;
        std::vector<BuildingClass*> byKind[4];
        for (int j = 0; j < h->Buildings.Count; ++j) {
            auto* b = h->Buildings.Items[j];
            if (!b || b->Owner != h) continue;
            const int k = category(b);
            if (k >= 0) byKind[k].push_back(b);
        }
        for (int k = 0; k < 4; ++k) {
            const auto& setting = settingFor(k);
            if (setting.mode == Mode::Default || byKind[k].size() < 2) continue;
            auto& state = groups[{h->UniqueID, k}];
            if ((state.revision != setting.revision || now - state.checked >= CheckFrames) && state.checked < oldest) {
                oldest = state.checked; selectedHouse = h; selectedGroup = k; selectedBuildings = byKind[k];
            }
        }
    }
    workFrame = now;
    if (!selectedHouse) return;
    auto& state = groups[{selectedHouse->UniqueID, selectedGroup}];
    state.checked = now;
    // Consume revision even without an enemy, so absent enemies don't cause
    // continuous rescheduling. A later valid enemy uses the ordinary cooldown.
    evaluate(selectedHouse, selectedGroup, selectedBuildings, state, now);
    state.revision = settingFor(selectedGroup).revision;
}
} // namespace nxprimary
