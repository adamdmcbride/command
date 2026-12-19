// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <cstdint>

// Collect diagnostics from the Mesa builder, without a second sort pipeline.
namespace order {
inline std::atomic_uint64_t sorts{},dispatches{};
inline std::atomic_uint32_t first{};
inline void observed(uint32_t count,uint32_t groups) {
    if(++sorts==1)first=count;
    dispatches+=groups;
}
}
