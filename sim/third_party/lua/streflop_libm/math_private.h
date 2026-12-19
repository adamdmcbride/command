// BAR native simulation: bridge for the vendored streflop libm files (GPL v2 or later).
//
// Stands in for streflop's libm/headers/math_private.h and
// libm/streflop_libm_bridge.h, cut down to plain IEEE single precision
// (streflop's SSE and NEON modes: Simple is float). The flt-32 files next to
// this header are verbatim copies; only this bridge is new.
#ifndef BARSIM_STREFLOP_LIBM_BRIDGE_H
#define BARSIM_STREFLOP_LIBM_BRIDGE_H

#include <cstdint>
#include <cstring>

#ifndef __STDC__
#define __STDC__ 1
#endif

typedef float Simple;
typedef std::uint32_t u_int32_t;
using std::int32_t;
using std::uint32_t;

#define weak_alias(x, y)
#define strong_alias(x, y)
#define hidden_def(x)
#define libm_hidden_def(x)
#define INTDEF(x)
#define __set_errno(x) do {} while (0)
#define _IEEE_LIBM 1

#define __sqrtf __ieee754_sqrtf
#define fabsf __fabsf
#define copysignf __copysignf

// Same bits as streflop's reinterpret_cast forms, without the aliasing.
#define GET_FLOAT_WORD(i, d) \
do { \
	Simple gf_f = (d); \
	std::uint32_t gf_u; \
	std::memcpy(&gf_u, &gf_f, sizeof gf_u); \
	(i) = gf_u; \
} while (0)

#define SET_FLOAT_WORD(d, i) \
do { \
	std::uint32_t sf_u = (std::uint32_t)(i); \
	Simple sf_f; \
	std::memcpy(&sf_f, &sf_u, sizeof sf_f); \
	(d) = sf_f; \
} while (0)

namespace streflop_libm {

inline int abs(int x) { return x < 0 ? -x : x; }

extern Simple __fabsf(Simple x);
extern Simple __atanf(Simple x);
extern Simple __expm1f(Simple x);
extern int __isinff(Simple x);
extern int __isnanf(Simple x);
extern Simple __cosf(Simple x);
extern Simple __sinf(Simple x);
extern Simple __tanf(Simple x);
extern Simple __tanhf(Simple x);
extern Simple __floorf(Simple x);
extern Simple __ceilf(Simple x);
extern Simple __scalbnf(Simple x, int n);
extern Simple __frexpf(Simple x, int* eptr);
extern Simple __ldexpf(Simple value, int exp);
extern int __finitef(Simple x);
extern Simple __copysignf(Simple x, Simple y);

extern Simple __ieee754_sqrtf(Simple);
extern Simple __ieee754_acosf(Simple);
extern Simple __ieee754_logf(Simple);
extern Simple __ieee754_asinf(Simple);
extern Simple __ieee754_atan2f(Simple, Simple);
extern Simple __ieee754_expf(Simple);
extern Simple __ieee754_coshf(Simple);
extern Simple __ieee754_fmodf(Simple, Simple);
extern Simple __ieee754_powf(Simple, Simple);
extern Simple __ieee754_log10f(Simple);
extern Simple __ieee754_sinhf(Simple);
extern Simple __ieee754_hypotf(Simple, Simple);
extern Simple __erff(Simple);
extern int32_t __ieee754_rem_pio2f(Simple, Simple*);

extern Simple __kernel_sinf(Simple, Simple, int);
extern Simple __kernel_cosf(Simple, Simple);
extern Simple __kernel_tanf(Simple, Simple, int);
extern int __kernel_rem_pio2f(Simple*, Simple*, int, int, int, const int32_t*);

inline int isnan(Simple x) { return __isnanf(x); }
inline int isinf(Simple x) { return __isinff(x); }
inline int isfinite(Simple x) { return !(isnan(x) || isinf(x)); }

}  // namespace streflop_libm

#endif
