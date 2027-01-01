#pragma once
// HarvesterMicro registration names, shared by the truck and slave controllers.
struct MinerTypes {
    std::vector<std::string> ids;
    void read(const char* key,const char* fallback) {
        ids.clear();
        const std::string raw=nxini::read("HarvesterMicro",key,fallback);
        for(size_t start=0;start<raw.size();) {
            const auto end=raw.find(',',start);
            auto id=nxini::trim(raw.substr(start,end-start));
            if(!id.empty())ids.push_back(id);
            if(end==std::string::npos)break;
            start=end+1;
        }
    }
    bool has(const char* id) const {
        for(auto& reg:ids)if(!_stricmp(reg.c_str(),id))return true;
        return false;
    }
};
static MinerTypes standardTypes,chronoTypes,slaveTypes;
static bool standardEscape=true,chronoEscape=true,chronoShortcut=true;
static std::string standardThreat,chronoThreat;

inline bool chronoTruck(UnitClass* u) {
    return chronoTypes.has(u->Type->ID) && !standardTypes.has(u->Type->ID);
}
inline bool canTeleport(UnitClass* u) {
    return u->Type->Teleporter && chronoTruck(u);
}
