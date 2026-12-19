// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <stdbool.h>
#include <stdint.h>

// Only the receiving thread mutates these leases. The producer must
// finish all writes before sending and wait for the exact acknowledgment.
typedef struct {
    uint64_t sequence;
    bool pending, observed;
} XeLease;

static inline bool xeAcquire(XeLease *lease, uint64_t sequence, bool busy) {
    if (lease->pending || busy) return false;
    *lease = XeLease{sequence, true, false};
    return true;
}

static inline bool xeRetire(XeLease *lease, uint64_t sequence,
                            bool current, bool busy) {
    if (!lease->pending || sequence != lease->sequence) return false;
    if (busy) lease->observed = true;
    if (current || busy || !lease->observed) return false;
    lease->pending = false;
    return true;
}
