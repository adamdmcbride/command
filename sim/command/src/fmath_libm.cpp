// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// pow, atan2 and atan as Recoil computes them (streflop's libm, single
// precision). The routines are the verbatim streflop files vendored under
// third_party/lua/streflop_libm (LGPL); core/src/libm/ compiles the ones the
// core needs a second time, in a namespace of the core's own
// (commandsim_core_libm), so the core links without the Lua VM.
#include "commandsim/fmath.h"

namespace commandsim_core_libm {
float __ieee754_powf(float x, float y);
float __ieee754_logf(float x);
float __ieee754_atan2f(float y, float x);
float __atanf(float x);
float __ieee754_asinf(float x);
float __ieee754_acosf(float x);
float __ieee754_hypotf(float x, float y);
float __tanf(float x);
float __cbrtf(float x);
}  // namespace commandsim_core_libm

namespace commandsim {

float LibmLog(float x) { return commandsim_core_libm::__ieee754_logf(x); }
float LibmPow(float x, float y) { return commandsim_core_libm::__ieee754_powf(x, y); }
float LibmAtan2(float y, float x) { return commandsim_core_libm::__ieee754_atan2f(y, x); }
float LibmAtan(float x) { return commandsim_core_libm::__atanf(x); }
float LibmAsin(float x) { return commandsim_core_libm::__ieee754_asinf(x); }
float LibmHypot(float x, float y) { return commandsim_core_libm::__ieee754_hypotf(x, y); }
float Cbrt(float x) { return commandsim_core_libm::__cbrtf(x); }
float LibmTan(float x) { return commandsim_core_libm::__tanf(x); }
float LibmAcos(float x) { return commandsim_core_libm::__ieee754_acosf(x); }

}  // namespace commandsim
