// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

namespace command_pacing {
// Deadlines follow the desired presentation phase, not the most recent
// wakeup. Repay at most a quarter interval of overshoot on the next put.
struct PreviewPhase {
    int64_t last = 0, next = 0;
    uint32_t rate = 0, fraction = 0;
    // Estimate a safe sleep before waiting on the readback fence. Only
    // the final put advances the phase. A changed or inactive graph must
    // not inherit a wait from a previous output.
    int64_t beforeFence(int64_t now, uint32_t hz, uint32_t minimumMs) const {
        if (!last || now < last || !hz || hz != rate || hz > 1000)
            return now;
        auto planned = *this;
        return planned.deadline(now, hz, minimumMs);
    }
    int64_t deadline(int64_t now, uint32_t hz, uint32_t minimumMs = 0) {
        if (!hz || hz > 1000) {
            *this = {};
            return now;
        }
        const int64_t interval = 1000000000LL / hz;
        if (hz != rate || now < last || now >= next + interval) {
            rate = hz;
            fraction = 0;
            next = now;
        } else if (next < last + interval * 3 / 4) {
            next = last + interval * 3 / 4;
        }
        // Anchor cooling to the last actual put. A delayed frame cannot
        // borrow time from the next thermal interval. Rebase the graph's
        // phase as well, so removing the floor never repays cooling time.
        if (minimumMs && last && now >= last) {
            const int64_t floor = last + int64_t(minimumMs) * 1000000;
            if (next < floor) {
                next = floor;
                fraction = 0;
            }
        }
        const auto wake = now < next ? next : now;
        fraction += 1000000000u % hz;
        next += interval + fraction / hz;
        fraction %= hz;
        return wake;
    }
    void posted(int64_t now) { last = now; }
};

// Native WSI can block inside present. Charge that time against the wait
// before admitting another frame. An inactive graph uses normal queue pacing.
struct NativePhase {
    PreviewPhase phase;
    int64_t releaseAt(int64_t returned, uint32_t hz, uint32_t minimumMs, int64_t previous) {
        if (!hz || hz > 1000 || !previous || returned < previous) {
            phase = {};
            return 0;
        }
        if (phase.rate != hz) phase.deadline(previous, hz);
        phase.posted(previous);
        return phase.deadline(returned, hz, minimumMs);
    }
};
} // namespace command_pacing
