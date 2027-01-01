#pragma once

// Runs in the simulation loop, independently of Python's placement searches.
// Included after sell_controller.hpp; reuse its validated AI/placed predicates.
namespace nxrepairctl {
struct Config {
    bool enabled = true;
    int cash1 = 500, cash2 = 1000;
    std::set<std::string> hit, first, second;
};
struct Tracked {
    DWORD id = 0;
    HouseClass* owner = nullptr;
    int seen = -1, retry = -1;
};
static Config config;
static std::map<uintptr_t, Tracked> tracked;
static FILETIME configStamp{};
static bool haveStamp = false;
static int configFrame = -10000, lastFrame = -1;

inline std::string value(const char* key, const char* fallback) {
    char text[8192]{};
    GetPrivateProfileStringA("RepairMechanism", key, fallback, text, sizeof(text), ".\\NexGen.ini");
    std::string s = nxsellctl::upper(text);
    s.resize(s.find(';') == std::string::npos ? s.size() : s.find(';'));
    const auto first = s.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}
inline std::set<std::string> list(const char* key) {
    std::set<std::string> result;
    std::string token;
    for (char ch : value(key, "") + ",") {
        if (ch == ',' || std::isspace(static_cast<unsigned char>(ch))) {
            if (!token.empty()) { result.insert(token); token.clear(); }
        } else token.push_back(ch);
    }
    return result;
}
inline void readConfig(int now) {
    if (now >= configFrame && now - configFrame < 60) return;
    configFrame = now;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExA(".\\NexGen.ini", GetFileExInfoStandard, &attr)) {
        config = Config{}; config.enabled = false; haveStamp = false; return;
    }
    if (haveStamp && CompareFileTime(&attr.ftLastWriteTime, &configStamp) == 0) return;
    Config next;
    const auto enabled = value("Enabled", "yes");
    next.enabled = enabled == "YES" || enabled == "TRUE" || enabled == "1" || enabled == "ON";
    next.cash1 = std::max(0, std::atoi(value("CashLimit1", "500").c_str()));
    next.cash2 = std::max(0, std::atoi(value("CashLimit2", "1000").c_str()));
    next.hit = list("HitRepairList");
    next.first = list("CashRepairList1");
    next.second = list("CashRepairList2");
    config = next; configStamp = attr.ftLastWriteTime; haveStamp = true;
    nxlog("NREPAIR config enabled=%d hit=%u cash1=%d/%u cash2=%d/%u",
          config.enabled, unsigned(config.hit.size()), config.cash1, unsigned(config.first.size()),
          config.cash2, unsigned(config.second.size()));
}
inline int tier(const char* id) {
    const auto name = nxsellctl::upper(id);
    if (config.hit.count(name)) return 0;
    if (config.first.count(name)) return 1;
    if (config.second.count(name)) return 2;
    return -1;
}
inline void tick() {
    const int now = static_cast<int>(Unsorted::CurrentFrame);
    if (now == lastFrame) return;
    if (now < lastFrame) { tracked.clear(); configFrame = -10000; haveStamp = false; }
    lastFrame = now;
    readConfig(now);
    // Advertise only from the installed frame hook, even when INI disables repair.
    if (g_shm) g_shm->capabilities |= 2U;
    auto* buildings = BuildingClass::Array.get();
    if (!buildings) return;
    for (int i = 0; i < buildings->Count; ++i) {
        auto* b = buildings->Items[i];
        if (!nxsellctl::completed(b)) continue;
        const auto ptr = reinterpret_cast<uintptr_t>(b);
        auto found = tracked.find(ptr);
        if (found != tracked.end() && (found->second.id != b->UniqueID || found->second.owner != b->Owner)) {
            tracked.erase(found); found = tracked.end();
        }
        const int category = tier(b->Type->ID);
        if (category < 0 && found == tracked.end()) continue;
        auto& state = tracked[ptr];
        state.id = b->UniqueID; state.owner = b->Owner; state.seen = now;
        const int money = b->Owner->Balance; // Same cash source as the bot snapshot.
        const bool allowed = config.enabled && category >= 0
            && (category == 0 || money >= (category == 1 ? config.cash1 : config.cash2));
        if (!allowed) {
            if (b->IsBeingRepaired) {
                game_SetRepairState(b, 0);
                nxlog("NREPAIR stop f=%d ptr=%08lX type=%s house=%d cash=%d tier=%d",
                      now, static_cast<unsigned long>(ptr), b->Type->ID, b->Owner->ArrayIndex, money, category);
            }
            state.retry = -1;
            continue;
        }
        // Any missing HP is damage. Read the actual engine flag, not a sent-command latch.
        if (b->Type->Strength <= 0 || b->Health >= b->Type->Strength) { state.retry = -1; continue; }
        if (b->IsBeingRepaired || now < state.retry) continue;
        game_SetRepairState(b, 1);
        state.retry = b->IsBeingRepaired ? -1 : now + 15;
        if (b->IsBeingRepaired) nxlog("NREPAIR start f=%d ptr=%08lX type=%s house=%d hp=%d/%d cash=%d tier=%d",
            now, static_cast<unsigned long>(ptr), b->Type->ID, b->Owner->ArrayIndex,
            b->Health, b->Type->Strength, money, category);
    }
    for (auto it = tracked.begin(); it != tracked.end();) {
        if (it->second.seen != now) it = tracked.erase(it); else ++it;
    }
}
} // namespace nxrepairctl
