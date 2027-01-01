#pragma once
// Read-only, opt-in per-frame accounting of the existing per-house hook.
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace nxprofile {
using Clock=std::chrono::steady_clock;
struct Trace {
    FILE* file=nullptr;
    int frame=-1,calls=0;
    std::array<double,5> sums{};
    std::array<double,6> detail{};
    std::array<int,6> detailCalls{};
    std::array<double,12> frameDetail{};
    bool acquisitionEnabled=false;
    std::array<double,6> acquisition{};
    std::array<unsigned long long,8> acquisitionCounts{};
    Trace() {
        const char* enabled=std::getenv("RA2AI_PERF_TRACE");
        const char* acquisitionFlag=std::getenv("RA2AI_PROFILE_ACQUISITION");
        acquisitionEnabled=acquisitionFlag && acquisitionFlag[0]=='1';
        if (enabled && enabled[0]=='1') {
            file=std::fopen("nexgen_runtime.csv","w");
            if (file) {
                std::setvbuf(file,nullptr,_IOFBF,65536);
                std::fputs("frame,calls,commands_ms,miners_ms,trace_ms,metadata_ms,maintenance_ms",file);
                for(const char* label:{"assign","next_cell","snapshot","routes","returns","resources"})
                    std::fprintf(file,",%s_ms,%s_calls",label,label);
                for(const char* label:{"frame_init","run_fire","control","sentry","maneuver",
                                      "super","sell","repair","primary","toy","disguise","surrender"})
                    std::fprintf(file,",%s_ms",label);
                if(acquisitionEnabled) {
                    for(const char* label:{"control_current","control_bound","control_scan",
                                          "sentry_current","sentry_bound","sentry_scan"})
                        std::fprintf(file,",%s_ms",label);
                    for(const char* label:{"control_candidates","sentry_candidates","range_tests",
                                          "range_pruned","linear_bonus","arcing_bonus",
                                          "elevation_cached","elevation_native"})
                        std::fprintf(file,",%s_count",label);
                }
                std::fputc('\n',file);
            }
        }
    }
    void flush() {
        if (!file || frame<0) return;
        std::fprintf(file,"%d,%d,%.6f,%.6f,%.6f,%.6f,%.6f",
            frame,calls,sums[0],sums[1],sums[2],sums[3],sums[4]);
        for(size_t i=0;i<detail.size();++i)
            std::fprintf(file,",%.6f,%d",detail[i],detailCalls[i]);
        for(double value:frameDetail)std::fprintf(file,",%.6f",value);
        if(acquisitionEnabled) {
            for(double value:acquisition)std::fprintf(file,",%.6f",value);
            for(auto value:acquisitionCounts)std::fprintf(file,",%llu",value);
        }
        std::fputc('\n',file);
        if (frame%300==0) std::fflush(file);
    }
    void advance(int current) {
        if (current!=frame) {
            flush();frame=current;calls=0;sums.fill(0.);detail.fill(0.);detailCalls.fill(0);
            frameDetail.fill(0.);
            acquisition.fill(0.);acquisitionCounts.fill(0);
        }
    }
    ~Trace() {flush();if(file) std::fclose(file);}
};
inline Trace& trace() {static Trace value;return value;}
// Optional detailed acquisition accounting. The timers surround entire scans
// or source preparation, never every source/target pair. Nested scan columns
// are inclusive and must not be added to the outer control/sentry columns.
struct AcquisitionScope {
    Trace& data;
    Clock::time_point start{};
    unsigned section;
    explicit AcquisitionScope(unsigned part):data(trace()),section(part) {
        if(data.file && data.acquisitionEnabled)start=Clock::now();
    }
    ~AcquisitionScope() {
        if(data.file && data.acquisitionEnabled)
            data.acquisition[section]+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    }
};
inline void acquisitionCount(unsigned part) {
    auto& data=trace();
    if(data.file && data.acquisitionEnabled)++data.acquisitionCounts[part];
}
// The per-simulation-frame controllers run outside the House AI hook above.
// Account for them separately; previously they were absent from this trace.
struct FrameScope {
    Trace& data;
    Clock::time_point start{};
    size_t section=0;
    explicit FrameScope(int frame):data(trace()) {
        if(data.file){data.advance(frame);start=Clock::now();}
    }
    void next() {
        if(!data.file)return;
        const auto now=Clock::now();
        if(section<data.frameDetail.size())
            data.frameDetail[section]+=std::chrono::duration<double,std::milli>(now-start).count();
        ++section;start=now;
    }
};
struct Scope {
    Trace& data;
    Clock::time_point start{};
    int section=0;
    explicit Scope(int frame):data(trace()) {
        if(data.file) {data.advance(frame);++data.calls;start=Clock::now();}
    }
    void next() {
        if(!data.file) return;
        const auto now=Clock::now();
        data.sums[section]+=std::chrono::duration<double,std::milli>(now-start).count();
        start=now;
        ++section;
    }
    ~Scope() {if(section<5) next();}
};
// Inclusive nested timings; these columns must not be summed together.
struct MinerScope {
    Trace& data;
    Clock::time_point start{};
    unsigned section;
    MinerScope(unsigned part,int frame):data(trace()),section(part) {
        if(data.file) {data.advance(frame);++data.detailCalls[section];start=Clock::now();}
    }
    ~MinerScope() {
        if(data.file)
            data.detail[section]+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    }
};
}
