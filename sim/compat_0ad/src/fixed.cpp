// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
// Port of Pyrogenesis source/maths/Fixed.cpp (see fixed.h).
#include "zeroad/fixed.h"

#include <cstdlib>

namespace zeroad {

Fixed Fixed::FromString(std::string_view s) {
	Fixed r;
	if (s.empty()) return r;
	size_t i = 0;
	bool neg = false;
	if (s[i] == '-') { neg = true; ++i; }
	else if (s[i] == '+') { ++i; }

	// whole part: r = r * 10 + digit, wrapping like the 32-bit original
	uint32_t whole = 0;
	while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
		whole = whole * 10u + (static_cast<uint32_t>(s[i] - '0') << kFractBits);
		++i;
	}
	r.value = static_cast<int32_t>(whole);

	if (i < s.size() && s[i] == '.') {
		++i;
		uint32_t frac = 0;
		uint32_t div = 1;
		while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
			if (div >= 100000) break;
			frac = frac * 10u + static_cast<uint32_t>(s[i] - '0');
			div *= 10u;
			++i;
		}
		r.value = static_cast<int32_t>(static_cast<uint32_t>(r.value) +
			static_cast<uint32_t>((static_cast<uint64_t>(frac) << kFractBits) / div));
	}
	if (neg) r.value = static_cast<int32_t>(0u - static_cast<uint32_t>(r.value));
	return r;
}

std::string Fixed::ToString() const {
	std::string out;
	const uint32_t pos = value < 0 ? 0u - static_cast<uint32_t>(value) : static_cast<uint32_t>(value);
	if (value < 0) out += '-';
	out += std::to_string(pos >> kFractBits);
	const uint32_t fraction = pos & (static_cast<uint32_t>(kOne) - 1u);
	if (fraction) {
		out += '.';
		uint32_t frac = 0;
		uint32_t div = 1;
		// Pyrogenesis's loop has no bound; five digits always end it (1e-5 < 2^-16),
		// the guard only stops a broken build from spinning.
		for (int guard = 0; guard < 12; ++guard) {
			frac *= 10u;
			div *= 10u;
			const uint32_t digit = static_cast<uint32_t>(((static_cast<uint64_t>(fraction) * div) >> kFractBits) - frac);
			frac += digit;
			if (((static_cast<uint64_t>(frac) << kFractBits) / div) == fraction) { out += static_cast<char>('0' + digit); break; }
			if (digit <= 8 && (((static_cast<uint64_t>(frac) + 1) << kFractBits) / div) == fraction) { out += static_cast<char>('0' + digit + 1); break; }
			out += static_cast<char>('0' + digit);
		}
	}
	return out;
}

Fixed Fixed::Multiply(Fixed n) const {
	int64_t t = static_cast<int64_t>(value) * static_cast<int64_t>(n.value);
	t >>= kFractBits;  // arithmetic shift on every compiler this builds with (C++20)
	return FromRaw(static_cast<int32_t>(t));
}

}  // namespace zeroad
