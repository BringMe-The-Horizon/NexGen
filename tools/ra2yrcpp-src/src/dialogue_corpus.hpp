#pragma once
// Included inside nxdialogue, after the three immutable phrase catalogues.
static_assert(sizeof(leads)/sizeof(*leads)==Styles);
struct Corpus {
    static constexpr int Rows=LineCount+int(Styles)+int(Tails);
    std::string text[Rows][4];
    const char* get(int i,bool en,bool mild,const char* original) const {
        const auto& s=text[i][int(en)+2*int(mild)];
        return s.empty()?original:s.c_str();
    }
    template<class Visitor> static void each(Visitor visit) {
        int ids[Topics]{};
        for(int i=0;i<LineCount;++i) {
            const auto& l=lines[i];
            visit(i,names[l.topic],++ids[l.topic],l.zh,l.en,l.mildZh,l.mildEn);
        }
        for(int i=0;i<Styles;++i)visit(LineCount+i,"lead",i+1,leads[i].zh,leads[i].en,nullptr,nullptr);
        for(int i=0;i<Tails;++i)visit(LineCount+Styles+i,"tail",i+1,endings[i].zh,endings[i].en,nullptr,nullptr);
    }
    static bool valid(const std::string& v,const char* fallback) {
        if(!fallback || v.size()>360 || v.find_first_not_of(" \t")==std::string::npos ||
            v.find('\0')!=std::string::npos || v.find('\r')!=std::string::npos)return false;
        bool option=false;
        for(char ch:v) {
            if(ch=='['){if(option)return false;option=true;}
            if(ch==']'){if(!option)return false;option=false;}
        }
        for(const char* tag:{"{a}","{b}"})
            if((v.find(tag)!=std::string::npos)!=(std::strstr(fallback,tag)!=nullptr))return false;
        return !option;
    }
    int load(const std::string& data) {
        for(auto& row:text)for(auto& value:row)value.clear();
        if(data.empty() || data.size()>1024*1024)return 0;
        std::map<std::string,std::string> keys;
        std::istringstream in(data);
        std::string line,section;
        while(std::getline(in,line)) {
            if(!line.empty() && line.back()=='\r')line.pop_back();
            if(line.empty() || line[0]==';' || line[0]=='#')continue;
            if(line.front()=='[' && line.back()==']') {
                section=line.substr(1,line.size()-2);
                continue;
            }
            auto eq=line.find('=');
            if(eq!=std::string::npos && eq>0 && eq<40 && section.size()<48)
                keys[section+"."+line.substr(0,eq)]=line.substr(eq+1);
        }
        int count=0;
        each([&](int i,const char* topic,int id,const char* zh,const char* en,const char* softZh,const char* softEn){
            const char* originals[]={zh,en,softZh,softEn};
            const char* suffix[]={".zh",".en",".mildZh",".mildEn"};
            auto prefix=std::string(topic)+"."+std::to_string(id);
            for(int j=0;j<4;++j){
                auto it=keys.find(prefix+suffix[j]);
                if(it!=keys.end() && valid(it->second,originals[j])) {
                    text[i][j]=std::move(it->second);
                    ++count;
                }
            }
        });
        return count;
    }
};
inline Corpus corpus;
