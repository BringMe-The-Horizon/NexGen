#pragma once
// Cache a position, never the lifetime of the pointed-to engine object.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace nxlive {
template<class T> class ArrayLookup {
    std::unordered_map<std::uintptr_t, int> positions;
public:
    static T* linear(T* const* items, int count, std::uintptr_t pointer) {
        if (!pointer || !items) return nullptr;
        for (int i=0; i<count; ++i)
            if (items[i] && reinterpret_cast<std::uintptr_t>(items[i])==pointer)
                return items[i];
        return nullptr;
    }

    T* find(T* const* items, int count, std::uintptr_t pointer) {
        if (!pointer || !items || count<=0) return nullptr;
        const auto found=positions.find(pointer);
        if (found!=positions.end()) {
            const int index=found->second;
            // Read the CURRENT array on every call before any dereference of
            // the object. Same-frame death, swaps and address reuse are safe.
            if (index>=0 && index<count &&
                reinterpret_cast<std::uintptr_t>(items[index])==pointer)
                return items[index];
        }
        for (int i=0; i<count; ++i) {
            if (items[i] && reinterpret_cast<std::uintptr_t>(items[i])==pointer) {
                // Dead addresses that are never queried again must not make
                // this bookkeeping grow throughout a long game.
                if (positions.size()>=(std::max)(std::size_t(64),std::size_t(count)*2))
                    positions.clear();
                // Bookkeeping allocation failure must not turn a valid live
                // engine object into a failed command or escape a game hook.
                try { positions[pointer]=i; } catch (...) {}
                return items[i];
            }
        }
        positions.erase(pointer);
        return nullptr;
    }

    std::size_t size() const { return positions.size(); }
};
}
