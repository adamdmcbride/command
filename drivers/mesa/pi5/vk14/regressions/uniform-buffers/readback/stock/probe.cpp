// SPDX-License-Identifier: MIT
#if defined(COMMAND_EGL_TRACE_ONLY) || defined(REFERENCE)
#error Stock hardware checks require the protected client
#endif
#include "single.hpp"

namespace {
using namespace donor;
Single role;
Guard guard;

bool observe(unsigned index, unsigned stamp, unsigned phase) {
    Kernel k;
    auto s = sample(k);
    if (!s || !k.before || !live(*k.before, k.why)) return false;
    const Client &c = *k.before;
    std::ifstream file("/proc/thread-self/fdinfo/" + std::to_string(c.fd));
    auto ns = clear_observer::read_compute(file, c.number);
    if (!ns || !live(c, k.why) || !role.accept(index, *s, c, *ns)) return false;
    if (index < 2) return true;
    return checkpoint(guard, stamp, static_cast<Stage>(phase), s) &&
           (index != 32 || guard.complete());
}
}

bool bind_physical() { return observe(0, 0, 0); }
bool bind_logical() { return observe(1, 0, 0); }
bool stage_checkpoint(unsigned stamp, unsigned phase) {
    if (!stamp || stamp > 10 || phase > 3 || (phase == 3 && stamp != 10)) return false;
    return observe(2 + (stamp - 1) * 3 + phase, stamp, phase);
}
