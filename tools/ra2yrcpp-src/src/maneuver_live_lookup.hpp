#pragma once
// Positions are hints only: validate against the current live array before
// dereferencing any object, including after same-frame death and slot reuse.
#include "live_array_lookup.hpp"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace maneuverlive {
inline bool verifying() {
    static const bool enabled = [] {
        const auto* flag = std::getenv("RA2AI_VERIFY_MANEUVER_LOOKUP");
        return flag && flag[0] == '1';
    }();
    return enabled;
}
inline FILE* trace() {
    static FILE* file = [] {
        FILE* output = std::fopen("maneuver_lookup.csv", "w");
        if (output) std::fprintf(output, "frame,kind,decisions,mismatches\n");
        return output;
    }();
    return file;
}
template<class T> T* find(T* const* items, int count, unsigned pointer, const char* kind, int now) {
    static nxlive::ArrayLookup<T> lookup;
    auto* result = lookup.find(items, count, pointer);
    if (verifying()) {
        const auto* expected = nxlive::ArrayLookup<T>::linear(items, count, pointer);
        static unsigned long long decisions = 0, mismatches = 0;
        static int nextLog = 0;
        ++decisions;
        if (result != expected) ++mismatches;
        if (now >= nextLog || result != expected) {
            if (auto* file = trace()) {
                std::fprintf(file, "%d,%s,%llu,%llu\n", now, kind, decisions, mismatches);
                std::fflush(file);
            }
            nextLog = now + 300;
        }
        if (result != expected) throw std::runtime_error("Maneuver live-array lookup differs from full current-array scan");
    }
    return result;
}
}
