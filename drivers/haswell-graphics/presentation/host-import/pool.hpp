// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <cstddef>
#include <cstdint>
namespace xe {
// One private provider per process. The kernel owns the global pin budget.
// Callers serialize this table and retain storage until the GPU releases it.
class ImportedRanges {
    struct Span {
        uintptr_t begin = 0, end = 0;
    };
    Span ranges[4]{};

  public:
    static constexpr size_t page = 4096, maxBytes = page * 4096;
    bool reserve(uintptr_t start, size_t bytes) {
        if (!start || !bytes || bytes > maxBytes || ((start | bytes) & (page - 1)) ||
            bytes > UINTPTR_MAX - start)
            return false;
        Span *slot = nullptr;
        for (auto &r : ranges) {
            if (!r.begin)
                slot = &r;
            else if (start < r.end && r.begin < start + bytes)
                return false;
        }
        if (!slot)
            return false;
        *slot = {start, start + bytes};
        return true;
    }
    bool retire(uintptr_t start, size_t bytes) {
        for (auto &r : ranges) {
            if (start && r.begin == start && r.end - start == bytes) {
                r = {};
                return true;
            }
        }
        return false;
    }
};
} // namespace xe
