// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <stddef.h>

// Search once from a rotating cursor. The owner updates the table only
// after validating both the slot and the sequence in the acknowledgment.
// A return of count means every slot remains leased.
static inline size_t xeAvailable(const unsigned *pending, size_t count,
                                 unsigned empty, size_t cursor) {
    if (!pending || cursor >= count) return count;
    for (size_t j = 0; j < count; j++) {
        if (pending[cursor] == empty) return cursor;
        if (++cursor == count) cursor = 0;
    }
    return count;
}
