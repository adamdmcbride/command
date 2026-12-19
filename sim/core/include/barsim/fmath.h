// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Deterministic float math. The simulation never calls libm transcendental
// functions: results must be identical on every machine that runs a match, so
// everything here is built from IEEE-754 add/sub/mul/div/sqrt only. Build with
// -ffp-contract=off and without fast-math (see sim/CMakeLists.txt).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace barsim {

constexpr int GAME_SPEED = 30;          // sim frames per second
constexpr int SQUARE_SIZE = 8;          // elmos per heightmap square
constexpr int MAX_HEADING = 32768;      // half circle, in heading units
constexpr int CIRCLE_DIVS = 65536;      // full circle, in heading units
constexpr int NUM_HEADINGS = 4096;      // heading->vector table size

constexpr float PI = 3.14159265358979323846f;
constexpr float HALFPI = PI * 0.5f;
constexpr float TWOPI = PI * 2.0f;
constexpr float INVPI = 1.0f / PI;
constexpr float INVPI2 = 1.0f / TWOPI;
constexpr float RAD_TO_DEG = 180.0f / PI;

struct Vec3 {
	float x = 0.0f, y = 0.0f, z = 0.0f;

	constexpr Vec3() = default;
	constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

	constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
	constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
	constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
	// Recoil divides a vector by multiplying with the reciprocal; keep that.
	constexpr Vec3 operator/(float s) const { return *this * (1.0f / s); }
	constexpr Vec3 operator-() const { return {-x, -y, -z}; }
	Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
	Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
	constexpr Vec3 Cross(const Vec3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }

	constexpr float Dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
	constexpr float SqLength() const { return x * x + y * y + z * z; }
	constexpr float SqLength2D() const { return x * x + z * z; }
	float Length() const;
	float Length2D() const;
	float Distance2D(const Vec3& o) const { return (*this - o).Length2D(); }
	constexpr float SqDistance2D(const Vec3& o) const { return (*this - o).SqLength2D(); }
	constexpr Vec3 Flat() const { return {x, 0.0f, z}; }
	// Recoil's v * XZVector: like Flat(), but y is y * 0, a zero with y's sign. Only
	// Recoil's sync checksum tells the two apart.
	constexpr Vec3 TimesXZ() const { return {x, y * 0.0f, z}; }
	// Recoil's float3::Normalize / SafeNormalize: scales by ISqrt of the squared
	// length, which is an approximation, so the result is only nearly unit
	// length. A vector shorter than 1e-6 is returned unchanged. Both facts are
	// part of the synced behaviour; do not "fix" them.
	Vec3 Normalized() const;
	Vec3 Normalized2D() const;          // drops y first
	constexpr float SqDistance(const Vec3& o) const { return (*this - o).SqLength(); }
	// Recoil's float3::operator==: equal within a relative epsilon of 1e-4.
	bool Equals(const Vec3& o) const;
	// Recoil's float3::same(): component-wise equality.
	constexpr bool Same(const Vec3& o) const { return x == o.x && y == o.y && z == o.z; }
};

inline float Sqrt(float v) { return std::sqrt(v); }   // correctly rounded on every IEEE target
// Recoil's math::isqrt: the "fast inverse square root" bit trick with two
// Newton steps (relative error up to about 5e-6). Integer and float
// operations only, so it is identical everywhere.
inline float ISqrt(float x) {
	const float xh = 0.5f * x;
	int32_t i;
	std::memcpy(&i, &x, sizeof i);
	// "magic number" first guess, then two Newton iterations
	i = 0x5f375a86 - (i >> 1);
	std::memcpy(&x, &i, sizeof x);
	x = x * (1.5f - xh * (x * x));
	x = x * (1.5f - xh * (x * x));
	return x;
}
float Sin(float v);                     // fdlibm single-precision port
float Cos(float v);
void SinCos(float v, float& sine, float& cosine);   // both at once, the same bits
float Acos(float v);                    // v clamped to [-1, 1]
float Cbrt(float v);                    // cube root, v >= 0
// streflop libm, as Recoil calls it (fmath_libm.cpp)
float LibmPow(float x, float y);
float LibmLog(float x);                 // streflop's logf (math::log)
float LibmAtan2(float y, float x);
float LibmAtan(float x);
float LibmHypot(float x, float y);
float LibmTan(float x);
float LibmAsin(float x);                // streflop's asinf / acosf (math::asin, math::acosf)
float LibmAcos(float x);

inline float Vec3::Length() const { return Sqrt(SqLength()); }
inline float Vec3::Length2D() const { return Sqrt(SqLength2D()); }
inline Vec3 Vec3::Normalized() const {
	const float sq = SqLength();
	if (sq > 1e-12f) return *this * ISqrt(sq);
	return *this;
}
inline Vec3 Vec3::Normalized2D() const { return Vec3(x, 0.0f, z).Normalized(); }

inline float Square(float v) { return v * v; }
// Recoil's mix(): a + (b - a) * t, also when t is exactly 0 or 1. The result
// for t = 1 can differ from b in the last bit, and the engine relies on the
// same arithmetic, so never replace it with a select.
inline float Mix(float a, float b, float t) { return a + (b - a) * t; }
inline Vec3 Mix(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
inline bool EpsEqual(float a, float b, float eps) {
	const float m = (a < 0.0f ? -a : a) > (b < 0.0f ? -b : b) ? (a < 0.0f ? -a : a) : (b < 0.0f ? -b : b);
	const float d = a - b;
	return (d < 0.0f ? -d : d) <= eps * (m > 1.0f ? m : 1.0f);
}
inline bool Vec3::Equals(const Vec3& o) const {
	return EpsEqual(x, o.x, 1e-4f) && EpsEqual(y, o.y, 1e-4f) && EpsEqual(z, o.z, 1e-4f);
}
inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float Fabs(float v) { return v < 0.0f ? -v : v; }
inline int Sign(int v) { return (v > 0) - (v < 0); }

// A float out of an integer's range (or NaN) is undefined when cast, and
// processors differ: arm64 saturates and makes 0 of a NaN, x86-64 (cvttss2si)
// answers the smallest integer. x86-64's answer on every machine, for what a
// script or an order can make any number of.
inline int32_t ToInt(float v) { return (v >= -2147483648.0f && v < 2147483648.0f) ? int32_t(v) : INT32_MIN; }
inline int32_t ToInt(double v) { return (v > -2147483649.0 && v < 2147483648.0) ? int32_t(v) : INT32_MIN; }
// A coordinate in squares: what is out of range, or no number, is far off the map
// (as -2^31 is, but with room to add a footprint).
inline int32_t ToSquare(float v) { return (v >= -1073741824.0f && v < 1073741824.0f) ? int32_t(v) : -1073741824; }
inline int64_t ToInt64(double v) { return (v >= -9223372036854775808.0 && v < 9223372036854775808.0) ? int64_t(v) : INT64_MIN; }

inline uint32_t FloatBits(float v) { uint32_t b; std::memcpy(&b, &v, sizeof b); return b; }
// The same for a hash: every NaN is one (an invalid operation makes 7fc00000 on
// arm64 and ffc00000 on x86-64, and nothing else tells them apart).
inline uint32_t HashBits(float v) { return (v == v) ? FloatBits(v) : 0x7fc00000u; }

// Headings are 16-bit: 0 faces +Z (south), 16384 faces +X (east), wrapping at
// +-32768. These three functions mirror Recoil's SpringMath helpers.
void InitHeadingTable();                // idempotent; Sim calls it
uint32_t HeadingTableChecksum();        // Recoil's value for 4096 entries: 0x3d51b476
// `signedOffset`: UPSTREAM-SYNC d1353cc54 (2026.11.06): the division keeps dz
// away from 0 by a sign-preserving 1e-6 (and |dz| <= 1e-6 counts as 0); before,
// by 1e-6 * (2dz - 1). It belongs to a Sim's engine version
// (Sim::HeadingSignedOffset), so it is passed, not kept: two Sims of different
// versions can share a process. Inside the Sim, Sim::HeadingFromVector(dx, dz)
// passes its own.
int16_t HeadingFromVector(float dx, float dz, bool signedOffset);
float HeadingFromVectorF(float dx, float dz, bool signedOffset);   // GetHeadingFromVectorF: radians
// the division at the heart of both (shared with the builder's copy)
bool HeadingDivide(float dx, float dz, float* d, bool signedOffset);
float ClampRadiansPi(float f);                      // into [-pi, pi)
Vec3 VectorFromHeading(int16_t heading);

}  // namespace barsim
