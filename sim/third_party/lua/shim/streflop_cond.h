// BAR native simulation: stand-in for Recoil's lib/streflop/streflop_cond.h (GPL v2 or later).
//
// Recoil compiles its Lua with streflop (SSE on x86-64, NEON on arm64): Lua's
// math is then streflop's libm for single precision (glibc 2.4 / fdlibm
// flt-32) on plain IEEE floats. This header gives the vendored Lua sources the
// same `math::` names, bound to the verbatim copies of those libm files in
// ../streflop_libm.
#ifndef BARSIM_STREFLOP_COND_H
#define BARSIM_STREFLOP_COND_H

#define STREFLOP_ENABLED 1

#ifdef __GNUC__
	#define _const __attribute__((const))
	#define _pure __attribute__((pure))
	#define _warn_unused_result __attribute__((warn_unused_result))
#else
	#define _const
	#define _pure
	#define _warn_unused_result
#endif

#include <cmath>

namespace streflop_libm {
	extern float __fabsf(float x);
	extern float __atanf(float x);
	extern int __isinff(float x);
	extern int __isnanf(float x);
	extern float __cosf(float x);
	extern float __sinf(float x);
	extern float __tanf(float x);
	extern float __tanhf(float x);
	extern float __floorf(float x);
	extern float __ceilf(float x);
	extern float __frexpf(float x, int* eptr);
	extern float __ldexpf(float value, int exp);
	extern float __ieee754_acosf(float);
	extern float __ieee754_logf(float);
	extern float __ieee754_asinf(float);
	extern float __ieee754_atan2f(float, float);
	extern float __ieee754_expf(float);
	extern float __ieee754_coshf(float);
	extern float __ieee754_fmodf(float, float);
	extern float __ieee754_powf(float, float);
	extern float __ieee754_log10f(float);
	extern float __ieee754_sinhf(float);
	extern float __ieee754_hypotf(float, float);
	extern float __erff(float);
}

namespace streflop {
	typedef float Simple;
	typedef double Double;
	template<typename T> void streflop_init() {}
}

namespace math {
	static constexpr float PI = 3.14159265358979323846f;
	static constexpr float TWOPI = PI * 2.0f;
	static constexpr float RAD_TO_DEG = 57.29577951308232f;
	static constexpr float DEG_TO_RAD = 0.017453292519943295f;
	// streflop: Simple(1.0f) / SimpleZero
	static const float SimplePositiveInfinity = HUGE_VALF;

	inline float fabs(float x) { return streflop_libm::__fabsf(x); }
	inline float sin(float x) { return streflop_libm::__sinf(x); }
	inline float cos(float x) { return streflop_libm::__cosf(x); }
	inline float tan(float x) { return streflop_libm::__tanf(x); }
	inline float asin(float x) { return streflop_libm::__ieee754_asinf(x); }
	inline float acos(float x) { return streflop_libm::__ieee754_acosf(x); }
	inline float atan(float x) { return streflop_libm::__atanf(x); }
	inline float atan2(float y, float x) { return streflop_libm::__ieee754_atan2f(y, x); }
	inline float sinh(float x) { return streflop_libm::__ieee754_sinhf(x); }
	inline float cosh(float x) { return streflop_libm::__ieee754_coshf(x); }
	inline float tanh(float x) { return streflop_libm::__tanhf(x); }
	inline float pow(float x, float y) { return streflop_libm::__ieee754_powf(x, y); }
	inline float exp(float x) { return streflop_libm::__ieee754_expf(x); }
	inline float log(float x) { return streflop_libm::__ieee754_logf(x); }
	inline float log10(float x) { return streflop_libm::__ieee754_log10f(x); }
	inline float floor(float x) { return streflop_libm::__floorf(x); }
	inline float ceil(float x) { return streflop_libm::__ceilf(x); }
	inline float hypot(float x, float y) { return streflop_libm::__ieee754_hypotf(x, y); }
	inline float erf(float x) { return streflop_libm::__erff(x); }
	inline float fmod(float x, float y) { return streflop_libm::__ieee754_fmodf(x, y); }
	inline float frexp(float x, int* e) { return streflop_libm::__frexpf(x, e); }
	inline float ldexp(float x, int e) { return streflop_libm::__ldexpf(x, e); }
	inline int isnan(float x) { return streflop_libm::__isnanf(x); }
	inline int isinf(float x) { return streflop_libm::__isinff(x); }
	inline int isfinite(float x) { return !(isnan(x) || isinf(x)); }
	// Recoil: FastMath.h's math::sqrt is fastmath::sqrt_sse (_mm_sqrt_ss), the
	// correctly rounded IEEE square root. std::sqrt(float) is the same
	// operation on every IEEE target.
	inline float sqrt(float x) { return std::sqrt(x); }
}

#endif
