// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

// Packed reply flags: bit 0 for a CPU fallback, bit 1 for front-facing,
// bits 2..5 for event count. The layer appends the arena index in bits 6..31.
namespace relay_layout {
constexpr uint32_t magic = 0x43514531u;
constexpr uint32_t maxEvents = 15;
constexpr uint32_t eventLimit = 1u << 18;
constexpr uint32_t replyWords = 8 + 16 * maxEvents;
static_assert(maxEvents <= 15 && eventLimit <= (1u << 26));
}
