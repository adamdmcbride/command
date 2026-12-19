// BAR native simulation: the vendored Lua's user hooks (GPL v2 or later).
//
// Replaces Recoil's lib/lua/include/LuaUser.cpp, which is tied to the engine
// (its allocator pools, handle registry and logging). Kept from it, line for
// line: spring_lua_ftoa and spring_lua_format, the sync-safe number printing
// behind tostring() and string.format("%f"), since printed numbers are synced
// state in gadgets (string keys, messages).
#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "lua.h"
#include "lauxlib.h"
#include "LuaUser.h"

///////////////////////////////////////////////////////////////////////////
// Unsynced random numbers: math.random as luaopen_math installs it. A synced
// state replaces it (LuaHandleSynced: SyncedRandom); this one is fixed-seed so
// that a state that forgot to cannot pull in the wall clock.

static std::uint64_t lguState = 0x853c49e6748fea9bULL;

static float UnsyncedNextFloat() {
	lguState = lguState * 6364136223846793005ULL + 1442695040888963407ULL;
	const std::uint32_t x = std::uint32_t(lguState >> 40);  // 24 bits
	return float(x) / 16777216.0f;
}

int spring_lua_unsynced_rand(lua_State* L) {
	const lua_Number r = UnsyncedNextFloat();

	switch (lua_gettop(L)) {
		case 0: {
			lua_pushnumber(L, r);
		} break;
		case 1: {
			const int l = 1;
			const int u = luaL_checkint(L, 1);

			luaL_argcheck(L, 1 <= u, 1, "[spring_lua_unsynced_rand(1, upper)] empty interval");
			lua_pushnumber(L, std::floor(r * (u - l + 1)) + l);
		} break;
		case 2: {
			const int l = luaL_checkint(L, 1);
			const int u = luaL_checkint(L, 2);

			luaL_argcheck(L, l <= u, 2, "[spring_lua_unsynced_rand(lower, upper)] empty interval");
			lua_pushnumber(L, std::floor(r * (u - l + 1)) + l);
		} break;
		default: {
			return luaL_error(L, "[spring_lua_unsynced_rand] wrong number of arguments");
		} break;
	}

	return 1;
}

int spring_lua_unsynced_srand(lua_State* L) {
	lguState = std::uint64_t(luaL_checkint(L, 1)) * 2 + 1;
	return 0;
}

///////////////////////////////////////////////////////////////////////////
// No locking: one state, one thread.

void LuaCreateMutex(lua_State*) {}
void LuaDestroyMutex(lua_State*) {}
void LuaLinkMutex(lua_State*, lua_State*) {}
void LuaMutexLock(lua_State*) {}
void LuaMutexUnlock(lua_State*) {}
void LuaMutexYield(lua_State*) {}

const char* spring_lua_get_handle_name(lua_State*) { return "barsim"; }

///////////////////////////////////////////////////////////////////////////
// Allocation: the C allocator. Nothing synced may depend on addresses (Lua
// hashes table, function and userdata keys by address; see README.md).

void* spring_lua_alloc(void*, void* ptr, size_t, size_t nsize)
{
	if (nsize == 0) {
		std::free(ptr);
		return nullptr;
	}
	return std::realloc(ptr, nsize);
}

void spring_lua_alloc_get_stats(SLuaAllocState*) {}
bool spring_lua_alloc_get_error(SLuaAllocError*) { return false; }
bool spring_lua_alloc_skip_gc(float) { return false; }
void spring_lua_alloc_update_stats(int) {}

///////////////////////////////////////////////////////////////////////////
// Number printing, from Recoil's LuaUser.cpp unchanged but for mix() written
// out, the C library's log10 and pow replaced by tables (below) and the FPU mode
// switches dropped (plain IEEE doubles here, as in
// Recoil's SSE and NEON builds).

static inline int sprintf64(char* dst, long int x)      { return sprintf(dst, "%ld", x); }
static inline int sprintf64(char* dst, long long int x) { return sprintf(dst, "%lld", x); }

static constexpr auto SPRING_INT64_MAX = std::numeric_limits<std::int64_t>::max();

// Recoil asks the C library for log10f and pow here, whose last bits are each
// library's own business. The answers are tables instead, worked out with exact
// arithmetic, the same on every machine:
//   kLog10Floor[k + 44]  the bits of the smallest float whose log10f, rounded to
//                        the nearest float, is at least k
//   kPow10d[e + 38]      10^e, a double: std::pow(float, int) is one
//   kRoundLimit[d]       the bits of 1 - 0.1f^d / 2, rounded to the nearest float
static const std::uint32_t kLog10Floor[83] = {
	0x00000008u, 0x00000048u, 0x000002cau, 0x00001be1u, 0x000116c3u, 0x000ae395u, 0x006ce3d0u, 0x02081cc3u,
	0x03aa23f4u, 0x0554acf1u, 0x0704ec17u, 0x08a6271cu, 0x0a4fb0e3u, 0x0c01cea1u, 0x0da24249u, 0x0f4ad2dbu,
	0x10fd8792u, 0x129e74bbu, 0x144611eau, 0x15f79665u, 0x179abdffu, 0x19416d7fu, 0x1af1c8deu, 0x1c971d8bu,
	0x1e3ce4eeu, 0x1fec1e29u, 0x219392dau, 0x23387790u, 0x24e69574u, 0x26901d73u, 0x283424d0u, 0x29e12e04u,
	0x2b8cbcc2u, 0x2d2febf3u, 0x2edbe6efu, 0x30897056u, 0x322bcc6bu, 0x33d6bf8eu, 0x358637b9u, 0x3727c5a7u,
	0x38d1b710u, 0x3a83126du, 0x3c23d708u, 0x3dcccccbu, 0x3f800000u, 0x41200000u, 0x42c7ffffu, 0x4479fffcu,
	0x461c3ffeu, 0x47c34ff9u, 0x497423f8u, 0x4b18967bu, 0x4cbebc1au, 0x4e6e6b17u, 0x501502efu, 0x51ba43aau,
	0x5368d495u, 0x551184ddu, 0x56b5e614u, 0x58635f99u, 0x5a0e1bc0u, 0x5bb1a2a3u, 0x5d5e0b4cu, 0x5f0ac710u,
	0x60ad78d3u, 0x6258d708u, 0x64078665u, 0x65a967feu, 0x6753c1feu, 0x6904593fu, 0x6aa56f8eu, 0x6c4ecb72u,
	0x6e013f27u, 0x6fa18ef1u, 0x7149f2adu, 0x72fc6f58u, 0x749dc597u, 0x764536e1u, 0x77f68499u, 0x799a12e0u,
	0x7b409798u, 0x7cf0bd7du, 0x7e96766fu,
};
static const double kPow10d[84] = {
	1e-38, 1e-37, 1e-36, 1e-35, 1e-34, 1e-33, 1e-32, 1e-31, 1e-30, 1e-29, 1e-28, 1e-27,
	1e-26, 1e-25, 1e-24, 1e-23, 1e-22, 1e-21, 1e-20, 1e-19, 1e-18, 1e-17, 1e-16, 1e-15,
	1e-14, 1e-13, 1e-12, 1e-11, 1e-10, 1e-9, 1e-8, 1e-7, 1e-6, 1e-5, 1e-4, 1e-3,
	1e-2, 1e-1, 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9,
	1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21,
	1e22, 1e23, 1e24, 1e25, 1e26, 1e27, 1e28, 1e29, 1e30, 1e31, 1e32, 1e33,
	1e34, 1e35, 1e36, 1e37, 1e38, 1e39, 1e40, 1e41, 1e42, 1e43, 1e44, 1e45,
};
static const std::uint32_t kRoundLimit[16] = {
	0x3f000000u, 0x3f733333u, 0x3f7eb852u, 0x3f7fdf3bu, 0x3f7ffcb9u, 0x3f7fffacu, 0x3f7ffff8u, 0x3f7fffffu,
	0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u,
};

static inline float BitsToFloat(std::uint32_t b)
{
	float f;
	std::memcpy(&f, &b, sizeof f);
	return f;
}

static constexpr std::array<double, 16> v = {
	{1, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15}
};

static inline double Pow10d(unsigned i)
{
	return v[std::min<std::size_t>(i, v.size() - 1)];
}

// floor(log10(f)), f > 0 and finite
static inline int FloorLog10(float f)
{
	const std::uint32_t* end = kLog10Floor + 83;
	std::uint32_t b;
	std::memcpy(&b, &f, sizeof b);
	return int(std::upper_bound(kLog10Floor, end, b) - kLog10Floor) - 45;
}

// 10^e, e = -(floor(log10) of a float)
static inline double Pow10(int e) { return kPow10d[e + 38]; }

static inline int FastLog10(const float f)
{
	assert(f != 0.0f); // log10(0) = -inf

	if (f < 1.0f || f >= (SPRING_INT64_MAX >> 1))
		return FloorLog10(f);

	const std::int64_t i = f;
	      std::int64_t n = 10;

	int log10 = 0;
	while (i >= n) {
		++log10;
		n *= 10;
	}

	return log10;
}

static constexpr inline int GetDigitsInStdNotation(const int log10)
{
	return (log10 >= 0) ? (log10 + 1) : (-log10 + 2);
}

static inline int PrintIntPart(char* buf, float f, const bool roundingCarryBit = false)
{
	if (f < (SPRING_INT64_MAX - roundingCarryBit))
		return sprintf64(buf, std::int64_t(f) + roundingCarryBit); // much faster than printing a float!

	return sprintf(buf, "%1.0f", f + roundingCarryBit);
}

static inline int PrintFractPart(char* buf, float f, int digits, int precision)
{
	const char* old = buf;
	char s[16];

	assert(digits <= 15);
	assert(digits <= std::numeric_limits<std::int64_t>::digits10);

	const std::int64_t i = double(f) * Pow10d(digits) + 0.5;
	const int len = sprintf64(s, i);

	if (len < digits) {
		memset(buf, '0', digits - len);
		buf += digits - len;
	}

	memcpy(buf, s, len);
	buf += len;

	// removing trailing zeros
	precision = std::max(1, precision);
	while (buf[-1] == '0' && (buf - old) > precision)
		--buf;
	buf[0] = '\0';

	assert((buf - old) >= 1);
	return (buf - old);
}

static inline bool HandleRounding(float* fractF, int log10, int charsInStdNotation, int nDigits, int precision, bool useScientificNot)
{
	const int iDigits = (!useScientificNot && log10 >= 0) ? charsInStdNotation : 1;
	const int fDigits = (precision >= 0) ? precision : std::max(0, nDigits - (iDigits + 1));

	const float roundLimit = BitsToFloat(kRoundLimit[std::min(fDigits, 15)]);

	if (*fractF >= roundLimit) {
		*fractF = 0.0f;
		return true;
	}

	return false;
}

void spring_lua_ftoa(float f, char* buf, int precision)
{
	static constexpr int MAX_DIGITS = 10;
	static_assert(MAX_DIGITS > 6, "must have enough room for at least 1.0e+23");

	// get rid of integers
	// (Recoil converts unconditionally; out of int range that is undefined in
	// C++ and INT_MIN on x86. Guarded here so the answer is the same
	// everywhere: such a float never equals float(x) on x86 either, except
	// -2^31 itself, which prints the same both ways.)
	if (f >= -2147483648.0f && f < 2147483648.0f) {
		int x = f;
		if (float(x) == f) {
			*std::to_chars(buf, buf + 12, x).ptr = '\0';     // (Recoil: sprintf "%i", the same)

			if (precision > 0) {
				char* endBuf = strchr(buf, '\0');
				*endBuf = '.';
				++endBuf;
				memset(endBuf, '0', precision);
				endBuf[precision] = '\0';
			}

			return;
		}
	}

	int nDigits = MAX_DIGITS;

	if (std::signbit(f)) { // use signbit() cause < doesn't work with nans
		f = -f;
		buf[0] = '-';
		++buf;
		--nDigits;
	}

	if (std::isinf(f)) {
		strcpy(buf, "inf");
		return;
	}
	if (std::isnan(f)) {
		strcpy(buf, "nan");
		return;
	}

	int e10 = 0;
	const int log10 = FastLog10(f);
	const int charsInStdNotation = GetDigitsInStdNotation(log10);

	if ((charsInStdNotation > nDigits) && (precision == -1)) {
		nDigits -= 4; // space needed for "e+01"
		f *= Pow10(-(e10 = log10));
	}

	float truncF;
	float fractF = std::modf(f, &truncF);

	const bool useScientificNot = (e10 != 0);
	const bool roundingCarryBit = HandleRounding(&fractF, log10, charsInStdNotation, nDigits, precision, useScientificNot);

	int iDigits = PrintIntPart(buf, truncF, roundingCarryBit);

	if (useScientificNot) {
		assert(iDigits != 2 || fractF == 0.0f);

		e10 += (iDigits == 2);
		iDigits = (iDigits == 2) ? 1 : iDigits;

		assert(iDigits == 1);
	}

	nDigits -= iDigits;
	nDigits = (precision >= 0) ? (precision + 1) : nDigits; // add 1 for dot if precision is positive
	buf += iDigits;

	if ((nDigits > 1) && (useScientificNot || fractF != 0 || precision > 0)) {
		buf[0] = '.';

		++buf;
		--nDigits;

		buf += PrintFractPart(buf, fractF, nDigits, precision);
	}

	if (!useScientificNot)
		return;

	sprintf(buf, "e%+02d", e10);
}

void spring_lua_format(float f, const char* fmt, char* buf)
{
	if (fmt[0] == '\0')
		return spring_lua_ftoa(f, buf);

	// handles `%(sign)(width)(.precision)f`, i.e. %+10.2f
	char bufC[128];
	char* buf2 = bufC;

	// insert sign; f might be NaN so check with signbit()
	if (fmt[0] == '+' || fmt[0] == ' ') {
		if (!std::signbit(f)) {
			buf2[0] = fmt[0];
			++buf2;
		}
		++fmt;
	}

	// width
	const int width = atoi(fmt);

	// precision
	int precision = -1;
	const char* dotPos = strchr(fmt, '.');

	if (dotPos != nullptr)
		precision = std::clamp(atoi(fmt = dotPos + 1), 0, 15);

	// convert the float
	spring_lua_ftoa(f, buf2, precision);

	// right align the number when `width` is given
	const int len = strlen(bufC);
	if (len < width) {
		memset(buf, ' ', width - len);
		buf += (width - len);
	}

	// copy the float string into dst
	memcpy(buf, bufC, len + 1);
}
