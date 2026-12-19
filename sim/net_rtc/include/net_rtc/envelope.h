#pragma once
// What goes through an introduction server: a key of the two ends (X25519, fresh for
// each introduction), and one message each way under it (HKDF-SHA-256,
// ChaCha20-Poly1305). Says nothing about who the other is: the public keys have to be
// authenticated beside it (net_rtc_meeting_v1.gd has them in the CPace run).
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace net_rtc {

class Envelope {
public:
	enum class Role { Host, Guest };
	static constexpr size_t kPublic = 32;
	static constexpr size_t kTag = 16;

	Envelope();
	~Envelope();
	Envelope(const Envelope&) = delete;
	Envelope& operator=(const Envelope&) = delete;

	// A fresh key. Once.
	bool Start(Role role);
	const uint8_t* Public() const;  // nullptr before Start
	// The other's key; `context` is all that both have said. Once; false for a key that
	// gives nothing.
	bool Derive(const uint8_t* peer, size_t size, const uint8_t* context, size_t context_size);
	// Once each.
	bool Seal(const uint8_t* plain, size_t size, std::vector<uint8_t>& out);
	bool Open(const uint8_t* sealed, size_t size, std::vector<uint8_t>& out);

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

}  // namespace net_rtc
