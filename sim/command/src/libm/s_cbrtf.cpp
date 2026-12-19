// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The cube root as Recoil computes it (math::cbrtf is streflop's __cbrtf):
// the polynomial and one iteration of streflop's flt-32/s_cbrtf.cpp (from the
// GNU C Library, LGPL v2.1 or later, by Dirk Alboth and Ulrich Drepper), which
// is not correctly rounded.
#include <cmath>

namespace commandsim_core_libm {

namespace {
constexpr float CBRT2 = 1.2599210498948731648f;        // 2^(1/3)
constexpr float SQR_CBRT2 = 1.5874010519681994748f;    // 2^(2/3)
constexpr float factor[5] = {1.0f / SQR_CBRT2, 1.0f / CBRT2, 1.0f, CBRT2, SQR_CBRT2};
}  // namespace

float __cbrtf(float x) {
	int xe = 0;
	if (x == 0.0f || !(x - x == 0.0f)) return x + x;   // zero, infinite, NaN
	// reduce x: xm is in [0.5, 1) (frexp and ldexp are exact)
	const float xm = std::frexp(x < 0.0f ? -x : x, &xe);
	const float u = (0.492659620528969547f + (0.697570460207922770f - 0.191502161678719066f * xm) * xm);
	const float t2 = u * u * u;
	const float ym = u * (t2 + 2.0f * xm) / (2.0f * t2 + xm) * factor[2 + xe % 3];
	return std::ldexp(x > 0.0f ? ym : -ym, xe / 3);
}

}  // namespace commandsim_core_libm
