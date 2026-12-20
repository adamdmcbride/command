// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

namespace command_order {
constexpr bool leafShortcut(uint32_t link, uint32_t a, uint32_t b) {
    // A shortcut must repeat the only active leaf link in the next box.
    // The full heap stays available for backtracking via a deferred sibling.
    return link != UINT32_MAX && ((link & 3u) == 0 || (link & 3u) == 3) &&
           ((a == UINT32_MAX && b == link) || (b == UINT32_MAX && a == link));
}
constexpr bool orderedShortcut(uint32_t link, uint32_t a, uint32_t b) {
#ifdef COMMAND_UNARY_JUMP
    // Validators also check each underlying box. An interior shortcut
    // must equal its only live child's already-validated link.
    if ((link & 63u) == 1u && link >= 65u)
        return (a == UINT32_MAX && b == link) || (b == UINT32_MAX && a == link);
#endif
    return leafShortcut(link, a, b);
}
}
