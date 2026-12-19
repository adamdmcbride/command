#pragma once
// CPace (draft-irtf-cfrg-cpace-21), suite CPACE-RISTR255-SHA512, initiator and
// responder, with explicit key confirmation: what a match password is proved with
// (docs/NETWORK_OPEN_SOURCE_EVALUATION_2026-11-24.md, section 5.2).
//
// Not part of the simulation and never linked into it. The primitives are
// libsodium's. Neither the shared secret nor any key leaves an object of this
// class; scalars and keys live in guarded memory and are wiped.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace net_crypto {

// Pinned to the draft: should the RFC change anything, that is another suite.
inline constexpr char kSuite[] = "CPACE-RISTR255-SHA512/draft-21";
inline constexpr size_t kMessageBytes = 32;
inline constexpr size_t kTagBytes = 64;
inline constexpr size_t kMaxPassword = 128;
inline constexpr size_t kMaxInput = 4096;

struct Bytes {
	const uint8_t* data = nullptr;
	size_t size = 0;
};

class Cpace {
public:
	enum class Role { Host, Guest };  // A, the initiator, and B, the responder

	Cpace() = default;
	~Cpace() { Wipe(); }
	Cpace(const Cpace&) = delete;
	Cpace& operator=(const Cpace&) = delete;

	// A fresh scalar and this side's public value. Once per object.
	bool Start(Role role, Bytes prs, Bytes sid, Bytes ci, Bytes ad);
	// This side's public value (Ya or Yb); empty before Start.
	Bytes Message() const;
	// The other's public value and associated data. Once; false (and wiped) when it
	// is no valid point or gives the identity.
	bool Finish(Bytes peer, Bytes peer_ad);
	// Whether the other knows the password. Once, in constant time; false wipes.
	bool Check(Bytes peer_tag);
	// This side's tag. A host has none before Check has succeeded: the guest proves
	// first.
	bool Tag(uint8_t out[kTagBytes]) const;
	void Wipe();

	// What Start does, with a scalar that is not fresh: for vectors only.
	bool StartWithScalar(Role role, Bytes prs, Bytes sid, Bytes ci, Bytes ad, const uint8_t scalar[32]);

private:
	enum class State { New, Started, Finished, Checked, Dead };
	struct Secret;

	State state_ = State::New;
	Role role_ = Role::Host;
	Secret* secret_ = nullptr;
	std::vector<uint8_t> sid_, ad_, peer_ad_;
	uint8_t own_[kMessageBytes] = {};
	uint8_t peer_[kMessageBytes] = {};
};

// The draft's functions, for the tests.
namespace draft {
void AppendLv(std::vector<uint8_t>& to, Bytes what);  // prepend_len
std::vector<uint8_t> GeneratorString(Bytes prs, Bytes ci, Bytes sid);
bool Generator(Bytes prs, Bytes ci, Bytes sid, uint8_t out[32]);
bool ScalarMultVfy(const uint8_t scalar[32], const uint8_t point[32], uint8_t out[32]);
std::vector<uint8_t> TranscriptIr(Bytes ya, Bytes ada, Bytes yb, Bytes adb);
std::vector<uint8_t> TranscriptOc(Bytes ya, Bytes ada, Bytes yb, Bytes adb);
void Isk(Bytes sid, const uint8_t k[32], Bytes transcript, uint8_t out[64]);
void Sha512(Bytes what, uint8_t out[64]);
void Hmac512(Bytes key, Bytes what, uint8_t out[64]);
bool FromUniform(const uint8_t in[64], uint8_t out[32]);
bool IsValidPoint(const uint8_t in[32]);
bool BaseMult(const uint8_t scalar[32], uint8_t out[32]);
bool Add(const uint8_t a[32], const uint8_t b[32], uint8_t out[32]);
}  // namespace draft

}  // namespace net_crypto
