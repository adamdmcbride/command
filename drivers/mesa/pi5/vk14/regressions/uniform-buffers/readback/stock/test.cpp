// SPDX-License-Identifier: MIT
#include "single.hpp"
#include <cassert>
using namespace donor;

static bool replay(int at, int fault, bool idle = false) {
    Single role;
    Guard steps;
    for (int i = 0; i < 33; ++i) {
        Client c{5, 24, {5, 6}};
        Sample s{24, 0, 0, 0, U(i*2 + 1), U(i*2 + 2)};
        U ns = idle || i < 3 ? 8 : 8 + i;
        unsigned index = i;
        if (i == at) switch (fault) {
            case 0: ++s.global_before; break;
            case 1: ++s.global_after; break;
            case 2: ++s.attributed; break;
            case 3: s.client = 0; break;
            case 4: ++s.client; break;
            case 5: c.aliases.clear(); break;
            case 6: c.aliases.push_back(6); break;
            case 7: c.aliases = {5, 9, 7}; break;
            case 8: ++c.fd; break;
            case 9: s.begin_us = 0; break;
            case 10: s.end_us = s.begin_us - 1; break;
            case 11: ++index; break;
            case 12: c.number = ++s.client; break;
            case 13: c.aliases.pop_back(); break;
            case 14: c.aliases.push_back(8); break;
            case 15: c.aliases[1] = 8; break;
            case 16: ns = 7; break;
            case 17: ++ns; break;
        }
        if (!role.accept(index, s, c, ns)) {
            assert(i == at && role.failed && !role.accept(index, s, c, ns));
            return false;
        }
        if (i >= 2) {
            unsigned step = i - 2;
            assert(steps.accept(i == 32 ? 10 : step/3 + 1,
                                i == 32 ? Stage::closed : Stage(step%3), s));
        }
    }
    assert(steps.complete() && role.next == 33);
    return true;
}

int main() {
    assert(provider(version(1,3,354), 109060104, bytes));
    assert(!provider(version(1,4,370), 109060104, bytes));
    assert(!provider(version(1,3,354), 109060105, bytes));
    assert(!provider(version(1,3,354), 109060104, bytes+1));
    assert(replay(-1, -1));
    unsigned bad = 0;
    for (int i = 0; i < 33; ++i) {
        for (int fault = 0; fault < 18; ++fault) {
            if ((!i && fault >= 12) || (fault == 17 && i > 2)) continue;
            assert(!replay(i, fault));
            ++bad;
        }
    }
    assert(!replay(32, -1, true));
    Selection files;
    assert(files.add(5, 24) && files.add(6, 24) && files.complete());
    assert(!files.add(7, 25));
    physical = Client{5, 24, {5, 6}};
    assert(!replay(0, -1));
    std::printf("SINGLE_PASS observations=33 checkpoints=31 rejected=%u\n", bad+6);
}
