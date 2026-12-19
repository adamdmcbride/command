// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
//
// 0 A.D.'s fixed-point number (Pyrogenesis CFixed_15_16, source/maths/Fixed.*):
// a 32-bit signed value with 16 fraction bits. Every number the 0 A.D.
// simulation reads from a template goes through FromString, and template
// arithmetic (op="add" | "mul" | "mul_round") writes back through ToString, so
// both are ported digit for digit. Ported from the GitHub mirror's master
// (Fixed.cpp 2010, Fixed.h 2022); to be re-checked against the 0.27.0 tag.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace zeroad {

struct Fixed {
	static constexpr int kFractBits = 16;
	static constexpr int32_t kOne = 1 << kFractBits;

	int32_t value = 0;

	static constexpr Fixed FromRaw(int32_t raw) { Fixed f; f.value = raw; return f; }
	// A plain shift, as in Pyrogenesis: integer parts above 32767 wrap.
	static constexpr Fixed FromInt(int32_t n) { return FromRaw(static_cast<int32_t>(static_cast<uint32_t>(n) << kFractBits)); }

	// [-+]?\d*(\.\d*)? ; at most 5 fraction digits are read, the fraction is
	// truncated, leading whitespace is not skipped and anything else ends the parse.
	static Fixed FromString(std::string_view s);
	std::string ToString() const;

	// (a * b) >> 16 with an arithmetic shift: floor, not nearest.
	Fixed Multiply(Fixed n) const;
	// (value + 0.5) >> 16: halves go towards +infinity.
	int32_t ToIntRoundToNearest() const { return (value + kOne / 2) >> kFractBits; }

	Fixed operator+(Fixed o) const { return FromRaw(static_cast<int32_t>(static_cast<uint32_t>(value) + static_cast<uint32_t>(o.value))); }
	bool operator==(const Fixed&) const = default;
};

}  // namespace zeroad
