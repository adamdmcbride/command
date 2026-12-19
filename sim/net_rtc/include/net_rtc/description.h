#pragma once
// What two copies of the game tell each other before they can connect: how ICE
// authenticates, the DTLS certificate's fingerprint, and where one may be reached.
// Read from a stranger's bytes field by field; the SDP that libdatachannel wants is
// made here from what was read, nobody else's text gets there. No names are looked up.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace net_rtc {

inline constexpr size_t kMaxCandidates = 16;
inline constexpr size_t kMaxDescription = 1024;
inline constexpr size_t kFingerprint = 32;

enum class CandidateKind : uint8_t { Host = 0, Reflexive = 1, Relayed = 2 };

// Where an address is of use.
enum class Scope { Public, Private, Loopback, Never };

struct Candidate {
	CandidateKind kind = CandidateKind::Host;
	bool ipv6 = false;
	uint8_t address[16] = {};  // IPv4: the first four
	uint16_t port = 0;
	uint32_t priority = 0;
};

struct Description {
	bool offer = true;
	std::string ufrag, pwd;
	uint8_t fingerprint[kFingerprint] = {};
	std::vector<Candidate> candidates;
};

// Which of the other side's addresses may be tried.
struct Accept {
	bool loopback = false;
	bool local = false;  // private ranges: people in one network
};

Scope ScopeOf(const Candidate& candidate);
std::string AddressText(const Candidate& candidate);

std::vector<uint8_t> Write(const Description& description);
// "" or what is wrong with it. Candidates that may not be tried are left out.
std::string Read(const uint8_t* data, size_t size, const Accept& accept, Description& out);

std::string ToSdp(const Description& description);
// (our own side's, as libdatachannel says it) false when it cannot be read
bool ReadOwnCandidate(const std::string& line, Candidate& out);
std::string FingerprintText(const uint8_t fingerprint[kFingerprint]);
bool ReadFingerprint(const std::string& text, uint8_t out[kFingerprint]);

}  // namespace net_rtc
