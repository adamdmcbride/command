// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <cstdint>
#include <vector>

namespace haswell {
using Words = std::vector<std::uint32_t>;

// For validated Vulkan 1.2 scalar half-precision tests. On failure or no
// recognized comparison the caller's module remains unchanged.
enum class Fold { invalid, unchanged, changed };
Fold fold_half_infinity(Words &module);

// For compute descriptors with in-bounds, zero-based buffer indexing.
// Pass the maximum storage buffer range in bytes. Physical addresses and
// arithmetic on 64-bit values are deliberately excluded.
Fold fold_buffer_indices(Words &module, std::uint64_t max_range);

// Minimize descriptor work only for validated compute modules that
// declare no resources or only use set zero. Otherwise retain full binding.
enum class ComputeSets { full, none, first };
ComputeSets compute_sets(const Words &module);

// A positive result proves a bound for a narrow class of structured
// fragment loops only. No claims about memory accesses or GPU capabilities.
struct LoopProof {
    unsigned loops = 0;
    unsigned max_iterations = 0;
};
LoopProof prove_counted_loops(const Words &module);
}
