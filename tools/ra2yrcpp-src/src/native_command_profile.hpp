#pragma once
// Optional per-command evidence. Disabled during clean performance runs.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace native_command_profile {
using Clock=std::chrono::steady_clock;
inline bool enabled() {
    static const bool value=[] {
        const char* flag=std::getenv("RA2AI_PROFILE_NATIVE_COMMANDS");
        return flag && flag[0]=='1';
    }();
    return value;
}
struct Trace {
    FILE* file=nullptr;
    int nextFlush=0;
    Trace() {
        file=std::fopen("native_commands.csv","w");
        if(file) {
            std::setvbuf(file,nullptr,_IOFBF,65536);
            std::fputs("frame,type,milliseconds,error\n",file);
        }
    }
    ~Trace() {if(file)std::fclose(file);}
    void record(int frame,const std::string& type,double milliseconds,bool error) {
        if(!file)return;
        std::fprintf(file,"%d,\"",frame);
        for(char value:type) {
            if(value=='\"')std::fputc('"',file);
            std::fputc(value,file);
        }
        std::fprintf(file,"\",%.6f,%d\n",milliseconds,int(error));
        if(frame>=nextFlush){std::fflush(file);nextFlush=frame+300;}
    }
};
inline void record(int frame,const std::string& type,Clock::time_point start,bool error) {
    const double milliseconds=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    static Trace trace;
    trace.record(frame,type,milliseconds,error);
}
}
