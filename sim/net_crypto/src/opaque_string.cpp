#include "net_crypto/opaque_string.h"

#include "net_crypto/cpace.h"

namespace net_crypto {
namespace {

struct Range {
	char32_t first, last;
};

// RFC 8264 FreeformClass: what it excludes and can be told without tables that
// change with Unicode (controls, Default_Ignorable_Code_Point, noncharacters,
// surrogates, conjoining jamo, RFC 5892 2.6 exceptions that are DISALLOWED).
constexpr Range kRefused[] = {
	{0x0000, 0x001f}, {0x007f, 0x009f}, {0x00ad, 0x00ad}, {0x034f, 0x034f}, {0x061c, 0x061c}, {0x0640, 0x0640},
	{0x07fa, 0x07fa}, {0x1100, 0x11ff}, {0x17b4, 0x17b5}, {0x180b, 0x180f}, {0x200b, 0x200f}, {0x202a, 0x202e},
	{0x2028, 0x2029}, {0x2060, 0x206f}, {0x302e, 0x302f}, {0x3031, 0x3035}, {0x303b, 0x303b}, {0x3164, 0x3164},
	{0xa960, 0xa97c}, {0xd7b0, 0xd7fb}, {0xd800, 0xdfff}, {0xfdd0, 0xfdef}, {0xfe00, 0xfe0f}, {0xfeff, 0xfeff},
	{0xffa0, 0xffa0}, {0xfff0, 0xfff8}, {0x1bca0, 0x1bca3}, {0x1d173, 0x1d17a}, {0xe0000, 0xe0fff},
};

bool Refused(char32_t code) {
	if (code > 0x10ffff || (code & 0xfffe) == 0xfffe) return true;
	for (const Range& range : kRefused)
		if (code >= range.first && code <= range.last) return true;
	return false;
}

// General category Zs.
bool Space(char32_t code) {
	return code == 0xa0 || code == 0x1680 || (code >= 0x2000 && code <= 0x200a) || code == 0x202f || code == 0x205f || code == 0x3000;
}

}  // namespace

PasswordFault PreparePassword(const char32_t* text, size_t length, std::vector<uint8_t>& out) {
	out.clear();
	if (length == 0) return PasswordFault::Empty;
	if (length > kMaxPassword) return PasswordFault::TooLong;
	out.reserve(kMaxPassword + 4);  // (never moved: no copy of it is left behind)
	bool arabic = false, extended = false;
	for (size_t at = 0; at < length; ++at) {
		char32_t code = text[at];
		if (Space(code)) code = ' ';
		// (RFC 5892 A.8, A.9: digits of one of the two kinds only)
		arabic = arabic || (code >= 0x660 && code <= 0x669);
		extended = extended || (code >= 0x6f0 && code <= 0x6f9);
		if (Refused(code) || (arabic && extended)) {
			out.assign(out.size(), 0);
			out.clear();
			return PasswordFault::Character;
		}
		if (code < 0x80) {
			out.push_back(uint8_t(code));
		} else if (code < 0x800) {
			out.push_back(uint8_t(0xc0 | (code >> 6)));
			out.push_back(uint8_t(0x80 | (code & 0x3f)));
		} else if (code < 0x10000) {
			out.push_back(uint8_t(0xe0 | (code >> 12)));
			out.push_back(uint8_t(0x80 | ((code >> 6) & 0x3f)));
			out.push_back(uint8_t(0x80 | (code & 0x3f)));
		} else {
			out.push_back(uint8_t(0xf0 | (code >> 18)));
			out.push_back(uint8_t(0x80 | ((code >> 12) & 0x3f)));
			out.push_back(uint8_t(0x80 | ((code >> 6) & 0x3f)));
			out.push_back(uint8_t(0x80 | (code & 0x3f)));
		}
		if (out.size() > kMaxPassword) {
			out.assign(out.size(), 0);
			out.clear();
			return PasswordFault::TooLong;
		}
	}
	return PasswordFault::None;
}

}  // namespace net_crypto
