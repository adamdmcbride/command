#pragma once
// A password as RFC 8265's OpaqueString, as far as it goes without Unicode tables.
// Done: code points that can be no part of one are refused (controls, invisible
// and unassigned-by-design ones, old Hangul jamo, the exceptions of RFC 5892 2.6),
// every space becomes U+0020, case stays, not empty, at most 128 bytes of UTF-8.
// Missing: NFC (Godot has no normalisation): "é" typed as two code points is
// another password than as one; unassigned code points; the context rules that
// need scripts (RFC 5892 A.3 to A.7); joiners (A.1, A.2) are always refused.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace net_crypto {

enum class PasswordFault { None, Empty, TooLong, Character };

// The UTF-8 of what is proved. `out` is empty unless None is returned.
PasswordFault PreparePassword(const char32_t* text, size_t length, std::vector<uint8_t>& out);

}  // namespace net_crypto
