// SPDX-License-Identifier: GPL-2.0
// The two includes are exact extractions of the kernel functions (see README).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>

struct clk_hw {};
static clk_hw *clk_xosc;
static unsigned long oscillator;
static unsigned long clk_hw_get_rate(clk_hw *) { return oscillator; }
using u32 = std::uint32_t;
using u64 = std::uint64_t;
#define ARRAY_SIZE(x) static_cast<int>(sizeof(x) / sizeof(*(x)))
namespace original {
#include "original.inc"
}
namespace revised {
extern "C" {
#include "revised.inc"
}
}

static void require(bool condition) {
    if (!condition) std::abort();
}

int main() {
    static_assert(sizeof(unsigned long) == 8);
    constexpr unsigned divisors[] = {
        2,3,4,5,6,7,8,9,10,12,14,15,16,18,20,21,24,25,28,30,35,36,42,49
    };
    unsigned cases = 0, invalid = 0;
    for (auto hz : {50000000UL, 40000000UL}) {
        oscillator = hz;
        std::set<unsigned long> targets{0, 1, 2400000000UL, 2400000001UL};
        for (auto p : divisors) {
            for (unsigned c = 1; c <= 256; ++c) {
                for (auto bound : {16 * hz, 2400000000UL}) {
                    auto edge = bound / (p * c);
                    targets.insert(edge - 1);
                    targets.insert(edge);
                    targets.insert(edge + 1);
                }
            }
        }
        // Audio sample-rate families with 16 to 512 bit clocks per frame.
        for (auto rate : {8000, 11025, 16000, 22050, 32000, 44100, 48000,
                          88200, 96000, 176400, 192000, 352800, 384000})
            for (auto width : {16, 32, 48, 64, 128, 256, 512})
                targets.insert(rate * width);

        for (auto target : targets) {
            int p = -1, c = -1, p2 = -2, c2 = -2;
            auto before = original::calc_core_pll_rate(nullptr, target, &p, &c);
            auto after = revised::calc_core_pll_rate(nullptr, target, &p2, &c2);
            if (before != after || p != p2 || c != c2) {
                std::fprintf(stderr, "Mismatch %lu %lu %lu/%d/%d vs %lu/%d/%d\n",
                             hz, target, before, p, c, after, p2, c2);
                return 1;
            }
            require(revised::calc_core_pll_rate(nullptr, target, nullptr, nullptr) == before);
            if (!before) ++invalid;
            unsigned tried = 0;
            for (auto primary : divisors) {
                for (unsigned clock = 1; clock <= 256; ++clock) {
                    ++tried;
                    if (target * primary * clock >= 16 * hz) break;
                }
            }
            if (hz == 50000000 && (target == 44100 * 64 || target == 48000 * 64)) {
                std::printf("I2S target=%lu original_pairs=%u bounded_max=24 "
                            "primary=%d clock=%d core=%lu\n", target, tried, p, c, before);
            }
            ++cases;
        }
    }
#ifdef CONFIG_COMMAND_RP1_AUDIO_DIVIDERS
    const auto solve = revised::command_rp1_audio_dividers;
    for (auto target : {0UL, 1UL, ~0UL}) {
        auto pair = solve(target, 800000000, 2400000000);
        require(pair.primary == 0 && pair.clock == 0);
    }
    require(solve(1000000, 0, 2400000000).primary == 0);
    require(solve(1000000, 800000000, 799999999).primary == 0);
    require(solve(1, UINT32_MAX, UINT32_MAX).primary == 0);
    require(solve(1, 1, UINT64_MAX).primary == 0);
#endif
    std::printf("PLL_PASS comparisons=%u invalid=%u\n", cases, invalid);
}
