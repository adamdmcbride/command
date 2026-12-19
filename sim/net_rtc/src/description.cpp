#include "net_rtc/description.h"

#include <cstring>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace net_rtc {
namespace {

constexpr uint8_t kVersion = 1;
constexpr size_t kMinUfrag = 4, kMaxUfrag = 32, kMinPwd = 22, kMaxPwd = 64;

bool IceCharacters(const std::string& text) {
	for (char c : text)
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '/')) return false;
	return true;
}

Scope ScopeOf4(const uint8_t a[4]) {
	if (a[0] == 127) return Scope::Loopback;
	if (a[0] == 0 || a[0] >= 224 || (a[0] == 169 && a[1] == 254)) return Scope::Never;
	// 192.0.0/24, the documentation and benchmark ranges
	if ((a[0] == 192 && a[1] == 0 && (a[2] == 0 || a[2] == 2)) || (a[0] == 198 && (a[1] == 18 || a[1] == 19)) || (a[0] == 198 && a[1] == 51 && a[2] == 100) || (a[0] == 203 && a[1] == 0 && a[2] == 113)) return Scope::Never;
	if (a[0] == 10 || (a[0] == 172 && (a[1] & 0xf0) == 16) || (a[0] == 192 && a[1] == 168) || (a[0] == 100 && (a[1] & 0xc0) == 64)) return Scope::Private;
	return Scope::Public;
}

class Reader {
public:
	Reader(const uint8_t* data, size_t size) : data_(data), left_(size) {}
	bool ok() const { return ok_; }
	bool done() const { return ok_ && left_ == 0; }
	uint8_t U8() {
		uint8_t out = 0;
		Take(&out, 1);
		return out;
	}
	uint32_t Number(int bytes) {
		uint32_t out = 0;
		for (int i = 0; i < bytes; ++i) out = (out << 8) | U8();
		return out;
	}
	void Take(void* out, size_t size) {
		if (!ok_ || left_ < size) {
			ok_ = false;
			std::memset(out, 0, size);
			return;
		}
		std::memcpy(out, data_, size);
		data_ += size;
		left_ -= size;
	}
	std::string Text() {
		std::string out(U8(), '\0');
		Take(out.data(), out.size());
		return out;
	}

private:
	const uint8_t* data_;
	size_t left_;
	bool ok_ = true;
};

}  // namespace

Scope ScopeOf(const Candidate& candidate) {
	const uint8_t* a = candidate.address;
	if (!candidate.ipv6) return ScopeOf4(a);
	static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
	static const uint8_t translated[12] = {0x00, 0x64, 0xff, 0x9b};  // 64:ff9b::/96
	if (std::memcmp(a, mapped, 12) == 0 || std::memcmp(a, translated, 12) == 0) return Scope::Never;
	bool zeros = true;
	for (int i = 0; i < 15; ++i) zeros = zeros && a[i] == 0;
	if (zeros) return a[15] == 1 ? Scope::Loopback : Scope::Never;
	if (a[0] == 0xff || (a[0] == 0xfe && (a[1] & 0xc0) == 0x80)) return Scope::Never;  // multicast, link-local
	if ((a[0] & 0xfe) == 0xfc || (a[0] == 0xfe && (a[1] & 0xc0) == 0xc0)) return Scope::Private;
	if (a[0] == 0x20 && a[1] == 0x02) return Scope::Never;                                    // 6to4: an IPv4 address inside
	if (a[0] == 0x20 && a[1] == 0x01 && a[2] == 0 && a[3] == 0) return Scope::Never;          // Teredo
	if (a[0] == 0x20 && a[1] == 0x01 && a[2] == 0x0d && a[3] == 0xb8) return Scope::Never;  // documentation
	return (a[0] & 0xe0) == 0x20 ? Scope::Public : Scope::Never;
}

std::string AddressText(const Candidate& candidate) {
	char text[64] = {};
	inet_ntop(candidate.ipv6 ? AF_INET6 : AF_INET, candidate.address, text, sizeof text);
	return text;
}

std::vector<uint8_t> Write(const Description& description) {
	std::vector<uint8_t> out{'C', 'R', kVersion, uint8_t(description.offer ? 0 : 1)};
	const auto number = [&out](uint32_t value, int bytes) {
		for (int i = bytes - 1; i >= 0; --i) out.push_back(uint8_t(value >> (8 * i)));
	};
	for (const std::string* text : {&description.ufrag, &description.pwd}) {
		out.push_back(uint8_t(text->size()));
		out.insert(out.end(), text->begin(), text->end());
	}
	out.insert(out.end(), description.fingerprint, description.fingerprint + kFingerprint);
	out.push_back(uint8_t(description.candidates.size()));
	for (const Candidate& candidate : description.candidates) {
		out.push_back(uint8_t(candidate.kind) | (candidate.ipv6 ? 0x80 : 0));
		out.insert(out.end(), candidate.address, candidate.address + (candidate.ipv6 ? 16 : 4));
		number(candidate.port, 2);
		number(candidate.priority, 4);
	}
	return out;
}

std::string Read(const uint8_t* data, size_t size, const Accept& accept, Description& out) {
	if (size > kMaxDescription) return "too long";
	Reader reader(data, size);
	if (reader.U8() != 'C' || reader.U8() != 'R') return "not one of this game";
	if (reader.U8() != kVersion) return "of another version";
	const uint8_t type = reader.U8();
	if (!reader.ok() || type > 1) return "malformed";
	out.offer = type == 0;
	out.ufrag = reader.Text();
	out.pwd = reader.Text();
	reader.Take(out.fingerprint, kFingerprint);
	const uint8_t count = reader.U8();
	if (!reader.ok() || out.ufrag.size() < kMinUfrag || out.ufrag.size() > kMaxUfrag || out.pwd.size() < kMinPwd || out.pwd.size() > kMaxPwd || !IceCharacters(out.ufrag) || !IceCharacters(out.pwd)) return "malformed";
	if (count > kMaxCandidates) return "too many addresses";
	out.candidates.clear();
	for (int i = 0; i < count; ++i) {
		Candidate candidate;
		const uint8_t kind = reader.U8();
		candidate.ipv6 = (kind & 0x80) != 0;
		reader.Take(candidate.address, candidate.ipv6 ? 16 : 4);
		candidate.port = uint16_t(reader.Number(2));
		candidate.priority = reader.Number(4);
		if (!reader.ok() || (kind & 0x7f) > 2 || candidate.priority == 0 || candidate.priority > 0x7fffffffu) return "malformed";
		candidate.kind = CandidateKind(kind & 0x7f);
		const Scope scope = ScopeOf(candidate);
		if (candidate.port != 0 && (scope == Scope::Public || (scope == Scope::Private && accept.local) || (scope == Scope::Loopback && accept.loopback))) out.candidates.push_back(candidate);
	}
	if (!reader.done()) return "malformed";
	return "";
}

std::string FingerprintText(const uint8_t fingerprint[kFingerprint]) {
	static const char digits[] = "0123456789ABCDEF";
	std::string out;
	for (size_t i = 0; i < kFingerprint; ++i) {
		if (i > 0) out += ':';
		out += digits[fingerprint[i] >> 4];
		out += digits[fingerprint[i] & 15];
	}
	return out;
}

bool ReadFingerprint(const std::string& text, uint8_t out[kFingerprint]) {
	if (text.size() != kFingerprint * 3 - 1) return false;
	const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
	for (size_t i = 0; i < kFingerprint; ++i) {
		const int high = digit(text[i * 3]), low = digit(text[i * 3 + 1]);
		if (high < 0 || low < 0 || (i + 1 < kFingerprint && text[i * 3 + 2] != ':')) return false;
		out[i] = uint8_t(high << 4 | low);
	}
	return true;
}

std::string ToSdp(const Description& description) {
	std::ostringstream out;
	out.imbue(std::locale::classic());
	out << "v=0\r\no=- 1 0 IN IP4 127.0.0.1\r\ns=-\r\nt=0 0\r\na=group:BUNDLE 0\r\na=setup:" << (description.offer ? "actpass" : "active")
		<< "\r\na=ice-ufrag:" << description.ufrag << "\r\na=ice-pwd:" << description.pwd << "\r\na=fingerprint:sha-256 " << FingerprintText(description.fingerprint)
		<< "\r\nm=application 9 UDP/DTLS/SCTP webrtc-datachannel\r\nc=IN IP4 0.0.0.0\r\na=mid:0\r\na=sendrecv\r\na=sctp-port:5000\r\na=max-message-size:65536\r\n";
	static const char* const kinds[] = {"host", "srflx", "relay"};
	int foundation = 1;
	for (const Candidate& candidate : description.candidates) {
		out << "a=candidate:" << foundation++ << " 1 UDP " << candidate.priority << ' ' << AddressText(candidate) << ' ' << candidate.port << " typ " << kinds[int(candidate.kind)];
		if (candidate.kind != CandidateKind::Host) out << " raddr 0.0.0.0 rport 0";
		out << "\r\n";
	}
	out << "a=end-of-candidates\r\n";
	return out.str();
}

bool ReadOwnCandidate(const std::string& line, Candidate& out) {
	std::istringstream in(line);
	in.imbue(std::locale::classic());
	std::string foundation, component, protocol, address, typ, kind;
	uint32_t priority = 0, port = 0;
	if (!(in >> foundation >> component >> protocol >> priority >> address >> port >> typ >> kind) || typ != "typ" || port > 65535) return false;
	if (protocol != "UDP" && protocol != "udp") return false;
	out.kind = kind == "host" ? CandidateKind::Host : kind == "relay" ? CandidateKind::Relayed : CandidateKind::Reflexive;
	out.priority = priority;
	out.port = uint16_t(port);
	out.ipv6 = address.find(':') != std::string::npos;
	return inet_pton(out.ipv6 ? AF_INET6 : AF_INET, address.c_str(), out.address) == 1;
}

}  // namespace net_rtc
