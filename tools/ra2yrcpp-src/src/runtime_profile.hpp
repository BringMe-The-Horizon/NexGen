#pragma once
// Opt-in diagnostics only; the production loop never writes this trace unless
// its isolated test process inherits RA2AI_PERF_TRACE=1.
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace runtime_profile {
using Clock = std::chrono::steady_clock;
inline double milliseconds(Clock::time_point start, Clock::time_point end=Clock::now()) {
  return std::chrono::duration<double,std::milli>(end-start).count();
}
struct Profile {
  FILE* file = nullptr;
  unsigned commands = 0;
  double longest = 0.;
  Clock::time_point previous{};
  Profile() {
    const char* enabled = std::getenv("RA2AI_PERF_TRACE");
    if (enabled && enabled[0]=='1') {
      file = std::fopen("runtime_frames.csv","w");
      if (file) {
        std::setvbuf(file,nullptr,_IOFBF,65536);
        std::fputs("frame,interval_ms,lock_ms,state_ms,commands_ms,commands,longest_command_ms\n",file);
      }
    }
  }
  ~Profile() { if (file) std::fclose(file); }
  void record(int frame,Clock::time_point entered,Clock::time_point locked,Clock::time_point saved) {
    if (!file) return;
    const double interval=previous==Clock::time_point{} ? 0. : milliseconds(previous,entered);
    previous=entered;
    std::fprintf(file,"%d,%.6f,%.6f,%.6f,%.6f,%u,%.6f\n",frame,interval,
        milliseconds(entered,locked),milliseconds(locked,saved),milliseconds(saved),commands,longest);
    if (frame%300==0) std::fflush(file);
  }
};
inline Profile& get() { static Profile instance; return instance; }
}
