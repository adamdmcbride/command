// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "barsim/fmath.h"

#include <cmath>

namespace barsim_core_libm { int32_t __ieee754_rem_pio2f(float x, float* y); }

namespace barsim {

namespace {

float FromBits(uint32_t b) { float v; std::memcpy(&v, &b, sizeof v); return v; }

// ---- fdlibm single-precision sin/cos (Sun Microsystems, freely distributable).
// Recoil's synced math (streflop) uses the same algorithm, so a faithful port
// reproduces its heading table bit for bit; HeadingTableChecksum() tests that.

float KernelSin(float x, float y, int iy) {
	constexpr float half = 5.0000000000e-01f;
	constexpr float S1 = -1.6666667163e-01f, S2 = 8.3333337680e-03f, S3 = -1.9841270114e-04f;
	constexpr float S4 = 2.7557314297e-06f, S5 = -2.5050759689e-08f, S6 = 1.5896910177e-10f;
	const uint32_t ix = FloatBits(x) & 0x7fffffffu;
	if (ix < 0x32000000u) {            // |x| < 2^-27
		if (int(x) == 0) return x;
	}
	const float z = x * x;
	const float v = z * x;
	const float r = S2 + z * (S3 + z * (S4 + z * (S5 + z * S6)));
	if (iy == 0) return x + v * (S1 + z * r);
	return x - ((z * (half * y - v * r) - y) - v * S1);
}

float KernelCos(float x, float y) {
	constexpr float one = 1.0f;
	constexpr float C1 = 4.1666667908e-02f, C2 = -1.3888889225e-03f, C3 = 2.4801587642e-05f;
	constexpr float C4 = -2.7557314297e-07f, C5 = 2.0875723372e-09f, C6 = -1.1359647598e-11f;
	const uint32_t ix = FloatBits(x) & 0x7fffffffu;
	if (ix < 0x32000000u) {            // |x| < 2^-27
		if (int(x) == 0) return one;
	}
	const float z = x * x;
	const float r = z * (C1 + z * (C2 + z * (C3 + z * (C4 + z * (C5 + z * C6)))));
	if (ix < 0x3e99999au) return one - (0.5f * z - (z * r - x * y));
	const float qx = (ix > 0x3f480000u) ? 0.28125f : FromBits(ix - 0x01000000u);
	const float hz = 0.5f * z - qx;
	const float a = one - qx;
	return a - (hz - (z * r - x * y));
}

// Reduces x to y[0]+y[1] in [-pi/4, pi/4]; returns the quadrant count n.
// The medium range, |x| <= 2^7 * pi/2, is written out here; |x| is finite.
int RemPio2(float x, float* y) {
	constexpr float half = 5.0000000000e-01f;
	constexpr float invpio2 = 6.3661980629e-01f;
	constexpr float pio2_1 = 1.5707855225e+00f, pio2_1t = 1.0804334124e-05f;
	constexpr float pio2_2 = 1.0804273188e-05f, pio2_2t = 6.0770999344e-11f;
	constexpr float pio2_3 = 6.0770943833e-11f, pio2_3t = 6.1232342629e-17f;
	static const uint32_t npio2_hw[32] = {
		0x3fc90f00, 0x40490f00, 0x4096cb00, 0x40c90f00, 0x40fb5300, 0x4116cb00,
		0x412fed00, 0x41490f00, 0x41623100, 0x417b5300, 0x418a3a00, 0x4196cb00,
		0x41a35c00, 0x41afed00, 0x41bc7e00, 0x41c90f00, 0x41d5a000, 0x41e23100,
		0x41eec200, 0x41fb5300, 0x4203f200, 0x420a3a00, 0x42108300, 0x4216cb00,
		0x421d1400, 0x42235c00, 0x4229a500, 0x422fed00, 0x42363600, 0x423c7e00,
		0x4242c700, 0x42490f00,
	};

	const uint32_t hx = FloatBits(x);
	const uint32_t ix = hx & 0x7fffffffu;
	const bool negative = (hx >> 31) != 0;

	if (ix <= 0x3f490fd8u) {           // |x| <= pi/4
		y[0] = x; y[1] = 0.0f;
		return 0;
	}
	if (ix < 0x4016cbe4u) {            // |x| < 3pi/4: n = +-1
		if (!negative) {
			float z = x - pio2_1;
			if ((ix & 0xfffffff0u) != 0x3fc90fd0u) {
				y[0] = z - pio2_1t;
				y[1] = (z - y[0]) - pio2_1t;
			} else {                   // near pi/2: use more bits of pi
				z -= pio2_2;
				y[0] = z - pio2_2t;
				y[1] = (z - y[0]) - pio2_2t;
			}
			return 1;
		}
		float z = x + pio2_1;
		if ((ix & 0xfffffff0u) != 0x3fc90fd0u) {
			y[0] = z + pio2_1t;
			y[1] = (z - y[0]) + pio2_1t;
		} else {
			z += pio2_2;
			y[0] = z + pio2_2t;
			y[1] = (z - y[0]) + pio2_2t;
		}
		return -1;
	}

	float t = negative ? -x : x;
	// beyond the medium range: the exact bits of 2/pi (streflop's, as Recoil)
	if (ix > 0x43490f80u) return barsim_core_libm::__ieee754_rem_pio2f(x, y);

	const int n = int(t * invpio2 + half);
	const float fn = float(n);
	float r = t - fn * pio2_1;
	float w = fn * pio2_1t;            // first round, good to 40 bits
	if (n < 32 && (ix & 0xffffff00u) != npio2_hw[n - 1]) {
		y[0] = r - w;                  // quick check: no cancellation
	} else {
		const int j = int(ix >> 23);
		y[0] = r - w;
		int i = j - int((FloatBits(y[0]) >> 23) & 0xffu);
		if (i > 8) {                   // second iteration, good to 57 bits
			t = r;
			w = fn * pio2_2;
			r = t - w;
			w = fn * pio2_2t - ((t - r) - w);
			y[0] = r - w;
			i = j - int((FloatBits(y[0]) >> 23) & 0xffu);
			if (i > 25) {              // third iteration, 74 bits
				t = r;
				w = fn * pio2_3;
				r = t - w;
				w = fn * pio2_3t - ((t - r) - w);
				y[0] = r - w;
			}
		}
	}
	y[1] = (r - y[0]) - w;
	if (negative) { y[0] = -y[0]; y[1] = -y[1]; return -n; }
	return n;
}

// atan on [0, +inf) in double, built from exact operations only.
double AtanPositive(double x) {
	constexpr double halfPi = 1.5707963267948966192313216916398;
	constexpr double sixthPi = 0.52359877559829887307710723054658;
	constexpr double sqrt3 = 1.7320508075688772935274463415059;
	constexpr double tanTwelfthPi = 0.26794919243112270647255365849413;
	bool invert = false, shift = false;
	if (x > 1.0) { x = 1.0 / x; invert = true; }
	if (x > tanTwelfthPi) { x = (x * sqrt3 - 1.0) / (sqrt3 + x); shift = true; }
	const double x2 = x * x;
	// |x| <= tan(pi/12): the alternating series converges to ~1e-17 by x^25.
	double sum = 0.0;
	for (int k = 12; k >= 0; --k) {
		const double term = ((k & 1) ? -1.0 : 1.0) / double(2 * k + 1);
		sum = term + x2 * sum;
	}
	double r = x * sum;
	if (shift) r += sixthPi;
	if (invert) r = halfPi - r;
	return r;
}

float gHeadingTable[NUM_HEADINGS][2];
bool gHeadingTableReady = false;

}  // namespace


float Sin(float x) {
	const uint32_t ix = FloatBits(x) & 0x7fffffffu;
	if (ix <= 0x3f490fd8u) return KernelSin(x, 0.0f, 0);
	if (ix >= 0x7f800000u) return x - x;   // NaN for inf/NaN, as libm does
	float y[2];
	const int n = RemPio2(x, y);
	switch (n & 3) {
		case 0: return KernelSin(y[0], y[1], 1);
		case 1: return KernelCos(y[0], y[1]);
		case 2: return -KernelSin(y[0], y[1], 1);
		default: return -KernelCos(y[0], y[1]);
	}
}

float Cos(float x) {
	const uint32_t ix = FloatBits(x) & 0x7fffffffu;
	if (ix <= 0x3f490fd8u) return KernelCos(x, 0.0f);
	if (ix >= 0x7f800000u) return x - x;
	float y[2];
	const int n = RemPio2(x, y);
	switch (n & 3) {
		case 0: return KernelCos(y[0], y[1]);
		case 1: return -KernelSin(y[0], y[1], 1);
		case 2: return -KernelCos(y[0], y[1]);
		default: return KernelSin(y[0], y[1], 1);
	}
}

void SinCos(float x, float& sine, float& cosine) {
	const uint32_t ix = FloatBits(x) & 0x7fffffffu;
	if (ix <= 0x3f490fd8u) { sine = KernelSin(x, 0.0f, 0); cosine = KernelCos(x, 0.0f); return; }
	if (ix >= 0x7f800000u) { sine = cosine = x - x; return; }
	float y[2];
	const int n = RemPio2(x, y);
	const float s = KernelSin(y[0], y[1], 1), c = KernelCos(y[0], y[1]);
	switch (n & 3) {
		case 0: sine = s; cosine = c; break;
		case 1: sine = c; cosine = -s; break;
		case 2: sine = -s; cosine = -c; break;
		default: sine = -c; cosine = s; break;
	}
}

float Acos(float v) {
	constexpr double pi = 3.1415926535897932384626433832795;
	const double x = double(Clamp(v, -1.0f, 1.0f));
	const double s = std::sqrt(1.0 - x * x);   // sqrt is exact in IEEE
	if (x == 0.0) return float(pi * 0.5);
	const double a = AtanPositive(s / (x < 0.0 ? -x : x));
	return float(x > 0.0 ? a : pi - a);
}

void InitHeadingTable() {
	if (gHeadingTableReady) return;
	for (int a = 0; a < NUM_HEADINGS; ++a) {
		const float ang = float(a - (NUM_HEADINGS / 2)) * TWOPI / float(NUM_HEADINGS);
		gHeadingTable[a][0] = Sin(ang);
		gHeadingTable[a][1] = Cos(ang);
	}
	gHeadingTableReady = true;
}

uint32_t HeadingTableChecksum() {
	InitHeadingTable();
	uint32_t checksum = 0;
	for (int a = 0; a < NUM_HEADINGS; ++a) {
		checksum = 33u * checksum + FloatBits(gHeadingTable[a][0]);
		checksum *= 33u;
		checksum = 33u * checksum + FloatBits(gHeadingTable[a][1]);
	}
	return checksum;
}

bool HeadingDivide(float dx, float dz, float* d, bool signedOffset) {
	if (signedOffset) {
		constexpr float SPRING_HEADING_EPSILON = 0.000001f;
		if (!(std::fabs(dz) > SPRING_HEADING_EPSILON)) return false;
		*d = dx / (dz + std::copysign(SPRING_HEADING_EPSILON, dz));
		return true;
	}
	if (dz == 0.0f) return false;
	// ensure a minimum distance between dz and 0 such that
	// sqr(dx/dz) never exceeds abs(num_limits<float>::max)
	const float sz = dz * 2.0f - 1.0f;
	*d = dx / (dz + 0.000001f * sz);
	return true;
}

// GetHeadingFromVectorF (System/SpringMath.inl)
float HeadingFromVectorF(float dx, float dz, bool signedOffset) {
	float h = 0.0f;
	if (float d; HeadingDivide(dx, dz, &d, signedOffset)) {
		const float dd = d * d;
		if (Fabs(d) > 1.0f) {
			h = (std::signbit(d) ? -1.0f : 1.0f) * HALFPI - d / (dd + 0.28f);
		} else {
			h = d / (1.0f + 0.28f * dd);
		}
		// add PI (if dx > 0) or -PI (if dx < 0) when dz < 0
		h += ((PI * (float(dx > 0.0f) * 2.0f - 1.0f)) * float(dz < 0.0f));
	} else {
		h = HALFPI * (float(dx > 0.0f) * 2.0f - 1.0f);
	}
	return h;
}

// ClampRadPi (System/SpringMath.inl)
float ClampRadiansPi(float f) {
	// first wrap to [0, 2pi)
	f = f - TWOPI * std::floor(f / TWOPI);
	// now shift to [-pi, pi)
	if (f >= PI) f -= TWOPI;
	// Precaution: turn -0.0f into +0.0f
	f += 0.0f;
	return f;
}

int16_t HeadingFromVector(float dx, float dz, bool signedOffset) {
	float h = 0.0f;
	if (float d; HeadingDivide(dx, dz, &d, signedOffset)) {
		const float dd = d * d;
		if (Fabs(d) > 1.0f) {
			h = (d < 0.0f ? -1.0f : 1.0f) * HALFPI - d / (dd + 0.28f);
		} else {
			h = d / (1.0f + 0.28f * dd);
		}
		// add PI (dx > 0) or -PI (dx <= 0) when dz < 0
		h += (PI * (float(dx > 0.0f) * 2.0f - 1.0f)) * float(dz < 0.0f);
	} else {
		h = HALFPI * (float(dx > 0.0f) * 2.0f - 1.0f);
	}

	constexpr float s = float(MAX_HEADING) * INVPI;
	int ih = ToInt(h * s);   // (no number of a direction that is none)
	// due north would wrap from -32768 to 0 (due south) below, so nudge it
	ih += (ih == -MAX_HEADING);
	ih %= MAX_HEADING;
	return int16_t(ih);
}

Vec3 VectorFromHeading(int16_t heading) {
	InitHeadingTable();
	constexpr int div = (MAX_HEADING / NUM_HEADINGS) * 2;
	const int idx = heading / div + NUM_HEADINGS / 2;
	return {gHeadingTable[idx][0], 0.0f, gHeadingTable[idx][1]};
}

}  // namespace barsim
