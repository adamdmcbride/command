// SPDX-License-Identifier: MIT
#if defined(COMMAND_EGL_TRACE_ONLY) || defined(REFERENCE)
#error Live reset checks may only be linked into the device test.
#endif
#include "linux_probe.hpp"

bool stage_checkpoint(unsigned stamp, unsigned phase) {
    static reset78::Guard guard;
    static bool stopped = false;
    if (stopped) return false;
    stopped = true;
    if (phase > 3 || !reset78::check(guard,stamp,static_cast<reset78::Stage>(phase)))
        return false;
    if (phase == 3) return guard.complete();
    stopped = false;
    return true;
}
