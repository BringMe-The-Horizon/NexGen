#pragma once
#include <fstream>
#include <iterator>
#include <string>
#include <cctype>

// Windows' profile API silently loses the first section of UTF-8 BOM files.
// Identifiers may be UTF-8, including the user-facing recognition section.
namespace nxini {
inline std::string trim(std::string s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}
inline std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
inline std::string decode(std::string s) {
    if (s.compare(0, 3, "\xEF\xBB\xBF") == 0) return s.substr(3);
    const bool le = s.compare(0, 2, "\xFF\xFE") == 0;
    const bool be = s.compare(0, 2, "\xFE\xFF") == 0;
    if (!le && !be) return s;
    std::string out;
    for (size_t i = 2; i + 1 < s.size(); i += 2) {
        const auto lo = static_cast<unsigned char>(s[i + (be ? 1 : 0)]);
        const auto hi = static_cast<unsigned char>(s[i + (le ? 1 : 0)]);
        unsigned cp=(unsigned(hi)<<8)|lo;
        if(cp>=0xD800 && cp<=0xDBFF && i+3<s.size()) {
            const unsigned tail=(static_cast<unsigned char>(s[i+2+(le?1:0)])<<8)|static_cast<unsigned char>(s[i+2+(be?1:0)]);
            if(tail>=0xDC00 && tail<=0xDFFF) {cp=0x10000+((cp-0xD800)<<10)+(tail-0xDC00);i+=2;}
        }
        if(cp<0x80)out+=char(cp);
        else if(cp<0x800){out+=char(0xC0|(cp>>6));out+=char(0x80|(cp&63));}
        else if(cp<0x10000){out+=char(0xE0|(cp>>12));out+=char(0x80|((cp>>6)&63));out+=char(0x80|(cp&63));}
        else {out+=char(0xF0|(cp>>18));out+=char(0x80|((cp>>12)&63));out+=char(0x80|((cp>>6)&63));out+=char(0x80|(cp&63));}
    }
    return out;
}
inline std::string value(const std::string& text, const char* section, const char* key, const char* fallback) {
    bool inside = false;
    size_t start = 0;
    while (start < text.size()) {
        const auto end = text.find('\n', start);
        auto line = trim(text.substr(start, end == std::string::npos ? end : end - start));
        start = end == std::string::npos ? text.size() : end + 1;
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            const auto close = line.find(']');
            inside = close != std::string::npos && lower(trim(line.substr(1, close - 1))) == lower(section);
        } else if (inside) {
            const auto equal = line.find('=');
            if (equal == std::string::npos || lower(trim(line.substr(0, equal))) != lower(key)) continue;
            auto v = trim(line.substr(equal + 1));
            v = trim(v.substr(0, v.find(';')));
            if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
            return v;
        }
    }
    return fallback;
}
inline std::string read(const char* section, const char* key, const char* fallback, const char* path = ".\\NexGen.ini") {
    std::ifstream file(path, std::ios::binary);
    if (!file) return fallback;
    return value(decode(std::string(std::istreambuf_iterator<char>(file), {})), section, key, fallback);
}
}

// Read once in each game process. No disk or profile API calls per unit.
// Registration IDs in game data, orders and Excel files stay unchanged.
#include <map>
#include <sstream>
namespace nxroles {
struct Policy {
    std::map<std::string,std::string,std::less<>> aliases;
    std::string psychic;
    Policy(){
        std::ifstream file(".\\UnitRoles.ini",std::ios::binary);
        const auto content=nxini::decode(std::string(std::istreambuf_iterator<char>(file),{}));
        psychic=nxini::value(content,"Control","PsychicCountries","YuriCountry");
        std::istringstream rows(content);std::string text;bool active=false;
        while(std::getline(rows,text)){
            text=nxini::trim(text.substr(0,text.find(';')));
            if(text.empty())continue;
            if(text[0]=='['){active=text=="[Aliases]";continue;}
            if(!active)continue;
            const auto sep=text.find('=');
            if(sep==std::string::npos)continue;
            auto k=nxini::trim(text.substr(0,sep)),v=nxini::trim(text.substr(sep+1));
            if(!k.empty()&&!v.empty())aliases[k]=v;
        }
    }
};
inline const Policy& policy(){static const Policy p;return p;}
inline bool is(const char* actual,const char* behavior){
    if(!actual)return false;
    const auto& a=policy().aliases;
    auto it=a.find(actual);
    return it==a.end()?!std::strcmp(actual,behavior):it->second==behavior;
}
inline bool controller(const char* id){
    if(!id)return false;
    std::istringstream stream(policy().psychic);std::string item;
    while(std::getline(stream,item,','))if(nxini::trim(item)==id)return true;
    return false;
}
}
