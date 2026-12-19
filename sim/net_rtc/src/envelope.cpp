#include "net_rtc/envelope.h"

#include <cstring>

#include "mbedtls/chachapoly.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecp.h"
#include "mbedtls/entropy.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/md.h"
#include "mbedtls/platform_util.h"

namespace net_rtc {

struct Envelope::Impl {
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context random;
	mbedtls_ecp_group group;
	mbedtls_mpi secret;
	mbedtls_ecp_point shared;
	Role role = Role::Host;
	uint8_t own[kPublic] = {};
	uint8_t keys[2][32] = {};  // the host's, the guest's
	bool started = false, derived = false, sealed = false, opened = false;

	Impl() {
		mbedtls_entropy_init(&entropy);
		mbedtls_ctr_drbg_init(&random);
		mbedtls_ecp_group_init(&group);
		mbedtls_mpi_init(&secret);
		mbedtls_ecp_point_init(&shared);
	}
	~Impl() {
		mbedtls_ecp_point_free(&shared);
		mbedtls_mpi_free(&secret);
		mbedtls_ecp_group_free(&group);
		mbedtls_ctr_drbg_free(&random);
		mbedtls_entropy_free(&entropy);
		mbedtls_platform_zeroize(keys, sizeof keys);
	}
};

Envelope::Envelope() : impl_(std::make_unique<Impl>()) {}
Envelope::~Envelope() = default;

bool Envelope::Start(Role role) {
	Impl& a = *impl_;
	if (a.started) return false;
	a.role = role;
	static const unsigned char seed[] = "command rtc envelope";
	size_t size = 0;
	mbedtls_ecp_point point;
	mbedtls_ecp_point_init(&point);
	a.started = mbedtls_ctr_drbg_seed(&a.random, mbedtls_entropy_func, &a.entropy, seed, sizeof seed - 1) == 0 && mbedtls_ecp_group_load(&a.group, MBEDTLS_ECP_DP_CURVE25519) == 0 &&
		mbedtls_ecp_gen_keypair(&a.group, &a.secret, &point, mbedtls_ctr_drbg_random, &a.random) == 0 &&
		mbedtls_ecp_point_write_binary(&a.group, &point, MBEDTLS_ECP_PF_COMPRESSED, &size, a.own, sizeof a.own) == 0 && size == kPublic;
	mbedtls_ecp_point_free(&point);
	return a.started;
}

const uint8_t* Envelope::Public() const { return impl_->started ? impl_->own : nullptr; }

bool Envelope::Derive(const uint8_t* peer, size_t size, const uint8_t* context, size_t context_size) {
	Impl& a = *impl_;
	if (!a.started || a.derived || size != kPublic || std::memcmp(peer, a.own, kPublic) == 0) return false;
	mbedtls_ecp_point point;
	mbedtls_ecp_point_init(&point);
	uint8_t bytes[kPublic] = {};
	bool good = mbedtls_ecp_point_read_binary(&a.group, &point, peer, size) == 0 && mbedtls_ecp_check_pubkey(&a.group, &point) == 0 &&
		mbedtls_ecp_mul(&a.group, &a.shared, &a.secret, &point, mbedtls_ctr_drbg_random, &a.random) == 0 && mbedtls_ecp_point_write_binary(&a.group, &a.shared, MBEDTLS_ECP_PF_COMPRESSED, &size, bytes, sizeof bytes) == 0;
	mbedtls_ecp_point_free(&point);
	uint8_t any = 0;
	for (uint8_t byte : bytes) any |= byte;
	good = good && any != 0;
	uint8_t both[64];
	static const unsigned char salt[] = "command rtc envelope 1";
	good = good && mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), salt, sizeof salt - 1, bytes, sizeof bytes, context, context_size, both, sizeof both) == 0;
	if (good) std::memcpy(a.keys, both, sizeof both);
	mbedtls_platform_zeroize(both, sizeof both);
	mbedtls_platform_zeroize(bytes, sizeof bytes);
	a.derived = good;
	return good;
}

bool Envelope::Seal(const uint8_t* plain, size_t size, std::vector<uint8_t>& out) {
	Impl& a = *impl_;
	if (!a.derived || a.sealed) return false;
	a.sealed = true;  // (one message a key: the nonce is always 0)
	const uint8_t nonce[12] = {};
	out.assign(size + kTag, 0);
	mbedtls_chachapoly_context box;
	mbedtls_chachapoly_init(&box);
	const bool good = mbedtls_chachapoly_setkey(&box, a.keys[a.role == Role::Host ? 0 : 1]) == 0 && mbedtls_chachapoly_encrypt_and_tag(&box, size, nonce, nullptr, 0, plain, out.data(), out.data() + size) == 0;
	mbedtls_chachapoly_free(&box);
	return good;
}

bool Envelope::Open(const uint8_t* sealed, size_t size, std::vector<uint8_t>& out) {
	Impl& a = *impl_;
	if (!a.derived || a.opened || size < kTag) return false;
	a.opened = true;
	const uint8_t nonce[12] = {};
	out.assign(size - kTag, 0);
	mbedtls_chachapoly_context box;
	mbedtls_chachapoly_init(&box);
	const bool good = mbedtls_chachapoly_setkey(&box, a.keys[a.role == Role::Host ? 1 : 0]) == 0 && mbedtls_chachapoly_auth_decrypt(&box, size - kTag, nonce, nullptr, 0, sealed + size - kTag, sealed, out.data()) == 0;
	mbedtls_chachapoly_free(&box);
	if (!good) out.clear();
	return good;
}

}  // namespace net_rtc
