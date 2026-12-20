// SPDX-License-Identifier: MIT
#pragma once
#include "../observer.hpp"

namespace donor {
using namespace reset78;
constexpr U bytes = 12400560;
constexpr unsigned version(unsigned major, unsigned minor, unsigned patch) {
    return (major << 22) | (minor << 12) | patch;
}
static_assert(version(26, 2, 8) == 109060104);
inline bool provider(unsigned api, unsigned driver, U length) {
    return api == version(1, 3, 354) && driver == version(26, 2, 8) && length == bytes;
}

// Stock V3DV shares the physical render file with the logical device.
// Keep reset78::physical unset so discover() rejects any second identity.
struct Single {
    Client pinned;
    unsigned next = 0;
    U baseline = 0, last = 0, end = 0;
    bool failed = false;

    bool accept(unsigned index, const Sample &s, const Client &c, U ns) {
        if (failed) return false;
        failed = true;
        if (physical || index != next || index > 32 || !s.client || s.client != c.number ||
            s.global_before || s.attributed || s.global_after ||
            !s.begin_us || s.begin_us < end || s.end_us < s.begin_us ||
            c.fd < 0 || c.aliases.empty() || c.aliases.front() != c.fd ||
            !std::is_sorted(c.aliases.begin(), c.aliases.end()) ||
            std::adjacent_find(c.aliases.begin(), c.aliases.end()) != c.aliases.end())
            return false;
        if (!index) {
            pinned = c;
            baseline = ns;
        } else if (c.number != pinned.number || c.aliases != pinned.aliases ||
                   ns < last || (index <= 2 && ns != baseline) ||
                   (index == 32 && ns <= baseline)) {
            return false;
        }
        last = ns;
        end = s.end_us;
        ++next;
        failed = false;
        return true;
    }
};
} // namespace donor
