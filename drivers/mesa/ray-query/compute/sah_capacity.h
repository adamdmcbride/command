// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

namespace command_order {
// Reserve empty slots on large, trace-optimized BLASes so more surface-area
// splits fit in the balanced heap. Sizing and recording must agree, even if
// the counts passed to the size query are only upper bounds.
constexpr uint32_t traceCapacity(uint32_t count, uint32_t capacity, unsigned levels) {
    constexpr uint32_t maximum = 1u << 20;
    if (count < 4096 || capacity >= maximum) return capacity;
    while (levels && capacity < maximum) {
        capacity *= 2;
        --levels;
    }
    return capacity;
}
}
