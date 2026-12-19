#include "net_crypto/cpace.h"

#include <cstring>
#include <mutex>

extern "C" {
#include "crypto_auth_hmacsha512.h"
#include "crypto_core_ristretto255.h"
#include "crypto_hash_sha512.h"
#include "crypto_scalarmult_ristretto255.h"
#include "randombytes.h"
#include "utils.h"
int _sodium_alloc_init(void);  // (utils.c; what sodium_init calls)
}

namespace net_crypto {
namespace {

constexpr char kDsi[] = "CPaceRistretto255";
constexpr char kDsiIsk[] = "CPaceRistretto255_ISK";
constexpr char kDsiMac[] = "CPaceMac";
constexpr size_t kBlock = 128;  // SHA-512's s_in_bytes

Bytes Text(const char* text) { return {reinterpret_cast<const uint8_t*>(text), std::strlen(text)}; }
Bytes Of(const std::vector<uint8_t>& bytes) { return {bytes.data(), bytes.size()}; }

// What sodium_init() would do for the parts that are used.
void Ready() {
	static std::once_flag once;
	std::call_once(once, [] {
		randombytes_stir();
		_sodium_alloc_init();
	});
}

size_t LengthOfLength(size_t size) {
	size_t count = 1;
	while (size >= 128) {
		size >>= 7;
		++count;
	}
	return count;
}

// The hash of pieces, each with its length before it; leaves nothing behind.
class Hash {
public:
	Hash() { crypto_hash_sha512_init(&state_); }
	~Hash() { sodium_memzero(&state_, sizeof state_); }
	Hash(const Hash&) = delete;
	Hash& operator=(const Hash&) = delete;
	void Raw(Bytes what) {
		if (what.size > 0) crypto_hash_sha512_update(&state_, what.data, what.size);
	}
	void Lv(Bytes what) {
		size_t left = what.size;
		do {
			const uint8_t byte = uint8_t((left & 0x7f) | (left >= 128 ? 0x80 : 0));
			Raw({&byte, 1});
			left >>= 7;
		} while (left > 0);
		Raw(what);
	}
	void End(uint8_t out[64]) { crypto_hash_sha512_final(&state_, out); }

private:
	crypto_hash_sha512_state state_;
};

size_t ZeroPad(size_t prs) {
	const size_t dsi = sizeof kDsi - 1;
	const size_t taken = 1 + LengthOfLength(prs) + prs + LengthOfLength(dsi) + dsi;
	return taken < kBlock ? kBlock - taken : 0;
}

void TagOf(const uint8_t key[64], Bytes message, Bytes ad, uint8_t out[kTagBytes]) {
	std::vector<uint8_t> said;
	draft::AppendLv(said, message);
	draft::AppendLv(said, ad);
	draft::Hmac512({key, 64}, Of(said), out);
}

}  // namespace

struct Cpace::Secret {
	uint8_t scalar[32];
	uint8_t mac_key[64];
};

bool Cpace::Start(Role role, Bytes prs, Bytes sid, Bytes ci, Bytes ad) {
	Ready();
	// (the draft's recommended sampling: as many random bits as the order has, less one)
	uint8_t scalar[32];
	randombytes_buf(scalar, sizeof scalar);
	scalar[31] &= 0x0f;
	const bool good = StartWithScalar(role, prs, sid, ci, ad, scalar);
	sodium_memzero(scalar, sizeof scalar);
	return good;
}

bool Cpace::StartWithScalar(Role role, Bytes prs, Bytes sid, Bytes ci, Bytes ad, const uint8_t scalar[32]) {
	Ready();
	if (state_ != State::New) return false;
	state_ = State::Dead;
	if (prs.size < 1 || prs.size > kMaxPassword || sid.size > kMaxInput || ci.size > kMaxInput || ad.size > kMaxInput) return false;
	secret_ = static_cast<Secret*>(sodium_malloc(sizeof(Secret)));
	if (secret_ == nullptr) return false;
	sodium_memzero(secret_, sizeof(Secret));
	std::memcpy(secret_->scalar, scalar, 32);
	role_ = role;
	sid_.assign(sid.data, sid.data + sid.size);
	ad_.assign(ad.data, ad.data + ad.size);
	uint8_t generator[32];
	const bool good = draft::Generator(prs, ci, sid, generator) && draft::ScalarMultVfy(secret_->scalar, generator, own_);
	sodium_memzero(generator, sizeof generator);
	sodium_stackzero(4096);
	if (!good) {
		Wipe();
		return false;
	}
	state_ = State::Started;
	return true;
}

Bytes Cpace::Message() const {
	return state_ == State::New || state_ == State::Dead ? Bytes{} : Bytes{own_, sizeof own_};
}

bool Cpace::Finish(Bytes peer, Bytes peer_ad) {
	if (state_ != State::Started || peer.size != kMessageBytes || peer_ad.size > kMaxInput) {
		Wipe();
		return false;
	}
	std::memcpy(peer_, peer.data, kMessageBytes);
	peer_ad_.assign(peer_ad.data, peer_ad.data + peer_ad.size);
	uint8_t k[32];
	const bool good = draft::ScalarMultVfy(secret_->scalar, peer_, k);
	sodium_memzero(secret_->scalar, sizeof secret_->scalar);
	if (good) {
		const Bytes own{own_, sizeof own_}, other{peer_, sizeof peer_};
		const auto transcript = role_ == Role::Host ? draft::TranscriptIr(own, Of(ad_), other, Of(peer_ad_)) : draft::TranscriptIr(other, Of(peer_ad_), own, Of(ad_));
		uint8_t isk[64];
		draft::Isk(Of(sid_), k, Of(transcript), isk);
		Hash hash;
		hash.Raw(Text(kDsiMac));
		hash.Raw(Of(sid_));
		hash.Raw({isk, sizeof isk});
		hash.End(secret_->mac_key);
		sodium_memzero(isk, sizeof isk);
	}
	sodium_memzero(k, sizeof k);
	sodium_stackzero(4096);
	if (!good) {
		Wipe();
		return false;
	}
	state_ = State::Finished;
	return true;
}

bool Cpace::Check(Bytes peer_tag) {
	bool good = false;
	if (state_ == State::Finished && peer_tag.size == kTagBytes) {
		uint8_t expected[kTagBytes];
		TagOf(secret_->mac_key, {peer_, sizeof peer_}, Of(peer_ad_), expected);
		good = sodium_memcmp(expected, peer_tag.data, kTagBytes) == 0;
		sodium_memzero(expected, sizeof expected);
	}
	if (!good) {
		Wipe();
		return false;
	}
	state_ = State::Checked;
	return true;
}

bool Cpace::Tag(uint8_t out[kTagBytes]) const {
	if (!(state_ == State::Checked || (state_ == State::Finished && role_ == Role::Guest))) return false;
	TagOf(secret_->mac_key, {own_, sizeof own_}, Of(ad_), out);
	return true;
}

void Cpace::Wipe() {
	if (secret_ != nullptr) sodium_free(secret_);  // (zeroes it)
	secret_ = nullptr;
	state_ = State::Dead;
}

namespace draft {

void AppendLv(std::vector<uint8_t>& to, Bytes what) {
	size_t left = what.size;
	do {
		to.push_back(uint8_t((left & 0x7f) | (left >= 128 ? 0x80 : 0)));
		left >>= 7;
	} while (left > 0);
	to.insert(to.end(), what.data, what.data + what.size);
}

std::vector<uint8_t> GeneratorString(Bytes prs, Bytes ci, Bytes sid) {
	std::vector<uint8_t> out;
	const std::vector<uint8_t> zeros(ZeroPad(prs.size));
	for (Bytes part : {Text(kDsi), prs, Of(zeros), ci, sid}) AppendLv(out, part);
	return out;
}

bool Generator(Bytes prs, Bytes ci, Bytes sid, uint8_t out[32]) {
	const std::vector<uint8_t> zeros(ZeroPad(prs.size));
	uint8_t digest[64];
	{
		Hash hash;
		for (Bytes part : {Text(kDsi), prs, Of(zeros), ci, sid}) hash.Lv(part);
		hash.End(digest);
	}
	const bool good = FromUniform(digest, out);
	sodium_memzero(digest, sizeof digest);
	return good;
}

// False stands for the draft's G.I: no valid encoding, or the identity.
bool ScalarMultVfy(const uint8_t scalar[32], const uint8_t point[32], uint8_t out[32]) {
	return crypto_scalarmult_ristretto255(out, scalar, point) == 0;
}

std::vector<uint8_t> TranscriptIr(Bytes ya, Bytes ada, Bytes yb, Bytes adb) {
	std::vector<uint8_t> out;
	for (Bytes part : {ya, ada, yb, adb}) AppendLv(out, part);
	return out;
}

std::vector<uint8_t> TranscriptOc(Bytes ya, Bytes ada, Bytes yb, Bytes adb) {
	std::vector<uint8_t> a, b, out{'o', 'c'};
	AppendLv(a, ya);
	AppendLv(a, ada);
	AppendLv(b, yb);
	AppendLv(b, adb);
	const auto& first = a > b ? a : b;
	const auto& second = a > b ? b : a;
	out.insert(out.end(), first.begin(), first.end());
	out.insert(out.end(), second.begin(), second.end());
	return out;
}

void Isk(Bytes sid, const uint8_t k[32], Bytes transcript, uint8_t out[64]) {
	Hash hash;
	hash.Lv(Text(kDsiIsk));
	hash.Lv(sid);
	hash.Lv({k, 32});
	hash.Raw(transcript);
	hash.End(out);
}

void Sha512(Bytes what, uint8_t out[64]) {
	Hash hash;
	hash.Raw(what);
	hash.End(out);
}

void Hmac512(Bytes key, Bytes what, uint8_t out[64]) {
	crypto_auth_hmacsha512_state state;
	crypto_auth_hmacsha512_init(&state, key.data, key.size);
	if (what.size > 0) crypto_auth_hmacsha512_update(&state, what.data, what.size);
	crypto_auth_hmacsha512_final(&state, out);
	sodium_memzero(&state, sizeof state);
}

bool FromUniform(const uint8_t in[64], uint8_t out[32]) { return crypto_core_ristretto255_from_hash(out, in) == 0; }
bool IsValidPoint(const uint8_t in[32]) { return crypto_core_ristretto255_is_valid_point(in) == 1; }
bool BaseMult(const uint8_t scalar[32], uint8_t out[32]) { return crypto_scalarmult_ristretto255_base(out, scalar) == 0; }
bool Add(const uint8_t a[32], const uint8_t b[32], uint8_t out[32]) { return crypto_core_ristretto255_add(out, a, b) == 0; }

}  // namespace draft

}  // namespace net_crypto
