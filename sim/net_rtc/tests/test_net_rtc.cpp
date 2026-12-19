// The internet transport without Godot, on 127.0.0.1 only: what is read from
// strangers, connections, what they may and may not do, lines that lose and delay,
// relays, and port mapping against a router made up here. With an argument: only the
// parts whose name has it.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <random>
#include <thread>

#include "fake_gateway.h"
#include "juice/juice.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/pk.h"
#include "mbedtls/rsa.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ssl.h"
#include "mbedtls/timing.h"
#include "mbedtls/x509_crt.h"
#include "net_rtc/envelope.h"
#include "net_rtc/peer.h"
#include "net_rtc/port_mapper.h"
#include "rtc/rtc.hpp"
#include "../src/juice_guard.h"

extern "C" {
juice_server_t* server_create(const juice_server_config_t* config);
void server_destroy(juice_server_t* server);
uint16_t server_get_port(juice_server_t* server);
}

using namespace net_rtc;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;

namespace {

int checks = 0, failures = 0;
#define CHECK(what)                                                        \
	do {                                                                   \
		++checks;                                                          \
		if (!(what)) {                                                     \
			++failures;                                                    \
			std::printf("FAIL %s:%d %s\n", __func__, __LINE__, #what);     \
		}                                                                  \
	} while (0)

bool Until(const std::function<bool()>& what, int milliseconds = 20000) {
	const auto end = Clock::now() + std::chrono::milliseconds(milliseconds);
	while (Clock::now() < end) {
		if (what()) return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return what();
}

struct Identity {
	std::string certificate, key;
	uint8_t fingerprint[32];
};

// RSA 2048, as the game's own.
Identity MakeIdentity() {
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context random;
	mbedtls_pk_context key;
	mbedtls_x509write_cert certificate;
	mbedtls_mpi serial;
	mbedtls_entropy_init(&entropy);
	mbedtls_ctr_drbg_init(&random);
	mbedtls_pk_init(&key);
	mbedtls_x509write_crt_init(&certificate);
	mbedtls_mpi_init(&serial);
	mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0);
	mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA));
	mbedtls_rsa_gen_key(mbedtls_pk_rsa(key), mbedtls_ctr_drbg_random, &random, 2048, 65537);
	mbedtls_mpi_lset(&serial, 7);
	mbedtls_x509write_crt_set_serial(&certificate, &serial);
	mbedtls_x509write_crt_set_subject_name(&certificate, "CN=network match host");
	mbedtls_x509write_crt_set_issuer_name(&certificate, "CN=network match host");
	mbedtls_x509write_crt_set_validity(&certificate, "20200101000000", "20400101000000");
	mbedtls_x509write_crt_set_subject_key(&certificate, &key);
	mbedtls_x509write_crt_set_issuer_key(&certificate, &key);
	mbedtls_x509write_crt_set_md_alg(&certificate, MBEDTLS_MD_SHA256);
	static unsigned char text[8192];
	Identity out;
	if (mbedtls_x509write_crt_pem(&certificate, text, sizeof text, mbedtls_ctr_drbg_random, &random) == 0) out.certificate = reinterpret_cast<char*>(text);
	if (mbedtls_pk_write_key_pem(&key, text, sizeof text) == 0) out.key = reinterpret_cast<char*>(text);
	const int size = mbedtls_x509write_crt_der(&certificate, text, sizeof text, mbedtls_ctr_drbg_random, &random);
	if (size > 0) mbedtls_sha256(text + sizeof text - size, size_t(size), out.fingerprint, 0);
	mbedtls_mpi_free(&serial);
	mbedtls_x509write_crt_free(&certificate);
	mbedtls_pk_free(&key);
	mbedtls_ctr_drbg_free(&random);
	mbedtls_entropy_free(&entropy);
	return out;
}

const Identity& Own() {
	static const Identity identity = MakeIdentity();
	return identity;
}
const Identity& Other() {
	static const Identity identity = MakeIdentity();
	return identity;
}

Settings Local() {
	Settings settings;
	settings.bind = "127.0.0.1";
	settings.share_loopback = true;
	settings.accept.loopback = true;
	return settings;
}

struct Pair {
	Peer host, guest;
	std::string failed;
	Bytes offer, answer;

	// `between` may change what is passed on
	bool Connect(const Settings& hosts, const Settings& guests, const std::function<void(Bytes&, bool)>& between = nullptr, int milliseconds = 20000) {
		failed = host.Invite(hosts, Own().certificate, Own().key);
		if (!failed.empty() || !Until([&] { return host.Poll() != State::Gathering; }) || host.Own().empty()) return false;
		offer = host.Own();
		if (between) between(offer, true);
		failed = guest.Answer(guests, offer.data(), offer.size(), Own().fingerprint);
		if (!failed.empty() || !Until([&] { return guest.Poll() != State::Gathering; }) || guest.Own().empty()) return false;
		answer = guest.Own();
		if (between) between(answer, false);
		failed = host.Complete(answer.data(), answer.size());
		if (!failed.empty()) return false;
		return Until([&] { return host.Poll() == State::Open && guest.Poll() == State::Open; }, milliseconds);
	}
};

Bytes Pattern(size_t size, uint32_t seed) {
	std::mt19937 random(seed);
	Bytes out(size);
	for (uint8_t& byte : out) byte = uint8_t(random());
	return out;
}

// ---- what strangers say ----

void TestDescriptions() {
	Description description;
	description.ufrag = "abcd";
	description.pwd = "0123456789abcdefghijkl";
	for (size_t i = 0; i < kFingerprint; ++i) description.fingerprint[i] = uint8_t(i * 7);
	const auto add = [&](const char* address, CandidateKind kind = CandidateKind::Host, uint16_t port = 1000) {
		Candidate candidate;
		candidate.kind = kind;
		candidate.ipv6 = std::strchr(address, ':') != nullptr;
		inet_pton(candidate.ipv6 ? AF_INET6 : AF_INET, address, candidate.address);
		candidate.port = port;
		candidate.priority = 100;
		description.candidates.push_back(candidate);
		return ScopeOf(candidate);
	};
	for (const char* address : {"8.8.4.4", "2606:4700::1"}) CHECK(add(address) == Scope::Public);
	for (const char* address : {"10.0.0.1", "192.168.1.5", "172.31.2.2", "100.64.0.1", "fd00::5"}) CHECK(add(address) == Scope::Private);
	for (const char* address : {"127.0.0.1", "::1"}) CHECK(add(address) == Scope::Loopback);
	Bytes bytes = Write(description);
	Description read;
	CHECK(Read(bytes.data(), bytes.size(), Accept{}, read).empty() && read.candidates.size() == 2 && read.ufrag == "abcd" && read.pwd == description.pwd && std::memcmp(read.fingerprint, description.fingerprint, 32) == 0);
	CHECK(Read(bytes.data(), bytes.size(), Accept{true, true}, read).empty() && read.candidates.size() == 9);
	CHECK(Read(bytes.data(), bytes.size(), Accept{false, true}, read).empty() && read.candidates.size() == 7);
	description.candidates.clear();
	// never, whatever is allowed
	for (const char* address : {"0.0.0.0", "224.0.0.1", "239.255.255.250", "255.255.255.255", "169.254.1.1", "ff02::1", "fe80::1", "::", "::ffff:10.0.0.1", "::ffff:127.0.0.1", "64:ff9b::7f00:1", "2002:7f00:1::1", "2001:0:1::1", "192.0.2.1", "198.18.0.1"}) CHECK(add(address) == Scope::Never);
	bytes = Write(description);
	CHECK(Read(bytes.data(), bytes.size(), Accept{true, true}, read).empty() && read.candidates.empty());
	add("8.8.4.4", CandidateKind::Host, 0);
	bytes = Write(description);
	CHECK(Read(bytes.data(), bytes.size(), Accept{true, true}, read).empty() && read.candidates.empty());
	add("8.8.4.4");
	bytes = Write(description);
	CHECK(description.candidates.size() == 17 && !Read(bytes.data(), bytes.size(), Accept{}, read).empty());
	description.candidates.resize(1);
	// ice-lite lines, SDP and more do not get through
	for (const char* bad : {"ab\r\n", "a b c", "abc", "ab\0d", "a=x:", "\xff\xff\xff\xff"}) {
		Description worse = description;
		worse.ufrag = bad;
		bytes = Write(worse);
		CHECK(!Read(bytes.data(), bytes.size(), Accept{}, read).empty());
	}
	bytes = Write(description);
	for (size_t size = 0; size < bytes.size(); ++size) CHECK(!Read(bytes.data(), size, Accept{}, read).empty());
	bytes.push_back(0);
	CHECK(!Read(bytes.data(), bytes.size(), Accept{}, read).empty());
	// rubbish: read or refused, and what is read makes an SDP with nothing but its own
	std::mt19937 random(1);
	const char* many = std::getenv("NET_RTC_FUZZ");
	const int rounds = many != nullptr ? std::atoi(many) : 20000;
	add("2606:4700::1");
	const Bytes good = Write(description);
	int got = 0;
	for (int i = 0; i < rounds; ++i) {
		Bytes mutated = good;
		for (uint32_t change = random() % 4 + 1; change > 0; --change) {
			const uint32_t how = random() % 4;
			if (how == 0) mutated[random() % mutated.size()] = uint8_t(random());
			else if (how == 1) mutated.resize(random() % (mutated.size() + 1) + 1);
			else if (how == 2) mutated.push_back(uint8_t(random()));
			else mutated[random() % mutated.size()] ^= uint8_t(1 << random() % 8);
		}
		if (Read(mutated.data(), mutated.size(), Accept{true, true}, read).empty()) {
			++got;
			const std::string sdp = ToSdp(read);
			if (i % 16 == 0) {
				try {
					rtc::Description parsed(sdp, rtc::Description::Type::Offer);
					CHECK(parsed.iceUfrag() && *parsed.iceUfrag() == read.ufrag && parsed.fingerprint() && parsed.hasApplication() && parsed.mediaCount() == 1 && parsed.candidates().size() == read.candidates.size());
				} catch (const std::exception& failure) {
					CHECK(!failure.what());
				}
			}
		}
	}
	CHECK(got > 0 && got < rounds);
}

void TestEnvelope() {
	const Bytes context = Pattern(300, 1), plain = Pattern(900, 2);
	Envelope host, guest, third;
	CHECK(host.Public() == nullptr);
	CHECK(host.Start(Envelope::Role::Host) && guest.Start(Envelope::Role::Guest) && third.Start(Envelope::Role::Guest) && !host.Start(Envelope::Role::Host));
	const Bytes host_key(host.Public(), host.Public() + 32), guest_key(guest.Public(), guest.Public() + 32);
	Bytes out;
	CHECK(!host.Seal(plain.data(), plain.size(), out));
	CHECK(host.Derive(guest_key.data(), 32, context.data(), context.size()) && guest.Derive(host_key.data(), 32, context.data(), context.size()) && !host.Derive(guest_key.data(), 32, context.data(), context.size()));
	CHECK(third.Derive(host_key.data(), 32, context.data(), context.size()));
	Bytes sealed, opened;
	CHECK(host.Seal(plain.data(), plain.size(), sealed) && sealed.size() == plain.size() + 16 && !host.Seal(plain.data(), plain.size(), out));
	CHECK(!third.Open(sealed.data(), sealed.size(), opened) && opened.empty());
	CHECK(guest.Open(sealed.data(), sealed.size(), opened) && opened == plain && !guest.Open(sealed.data(), sealed.size(), opened));
	CHECK(guest.Seal(plain.data(), plain.size(), sealed));
	sealed[5] ^= 1;
	CHECK(!host.Open(sealed.data(), sealed.size(), opened));
	// keys that give nothing, or are none
	for (int which = 0; which < 4; ++which) {
		Envelope one;
		one.Start(Envelope::Role::Host);
		Bytes bad(32, 0);
		if (which == 1) bad[0] = 1;
		if (which == 2) bad.assign(one.Public(), one.Public() + 32);
		if (which == 3) bad.resize(31);
		CHECK(!one.Derive(bad.data(), bad.size(), context.data(), context.size()));
	}
	// another context is another key
	Envelope a, b;
	a.Start(Envelope::Role::Host);
	b.Start(Envelope::Role::Guest);
	a.Derive(b.Public(), 32, context.data(), context.size());
	b.Derive(a.Public(), 32, context.data(), context.size() - 1);
	a.Seal(plain.data(), plain.size(), sealed);
	CHECK(!b.Open(sealed.data(), sealed.size(), opened));
}

// ---- connections ----

// All that is sent arrives, in order and as it was.
bool Carry(Peer& from, Peer& to, const std::vector<Bytes>& messages, int milliseconds = 60000, size_t a_poll = 65536) {
	size_t got = 0, sent = 0;
	bool same = true;
	return Until([&] {
		while (sent < messages.size() && from.Unsent() < 4 * kMaxMessage) {
			if (from.Send(messages[sent].data(), messages[sent].size()) != Peer::Sent::Yes) return false;
			++sent;
		}
		from.Poll();
		to.Poll();
		for (Bytes& message : to.Receive(a_poll, 64, kMaxMessage)) same = same && got < messages.size() && message == messages[got++];
		return got == messages.size();
	}, milliseconds) && same;
}

// The same over a line that loses: SCTP waits longer each time a resent piece is lost
// again (to 10 s: libdatachannel's most), so how long all of it takes is luck. What is
// asked is that the line never stops: it fails when nothing new arrives for `quiet_ms`
// (three of those longest waits), or when all of it has not arrived after `most_ms`.
// `longest`: the longest silence, in ms.
bool CarryThroughWeather(Peer& from, Peer& to, const std::vector<Bytes>& messages, int quiet_ms, int most_ms, long long& longest) {
	size_t got = 0, sent = 0;
	bool same = true;
	const auto began = Clock::now();
	auto heard = began;
	longest = 0;
	while (true) {
		while (sent < messages.size() && from.Unsent() < 4 * kMaxMessage) {
			if (from.Send(messages[sent].data(), messages[sent].size()) != Peer::Sent::Yes) return false;
			++sent;
		}
		from.Poll();
		to.Poll();
		const auto now = Clock::now();
		for (Bytes& message : to.Receive(65536, 64, kMaxMessage)) {
			same = same && got < messages.size() && message == messages[got++];
			heard = now;
		}
		longest = std::max<long long>(longest, std::chrono::duration_cast<std::chrono::milliseconds>(now - heard).count());
		if (got == messages.size()) return same;
		if (!same || now - heard > std::chrono::milliseconds(quiet_ms) || now - began > std::chrono::milliseconds(most_ms)) return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
}

void TestConnect() {
	Pair pair;
	CHECK(pair.Connect(Local(), Local()));
	CHECK(pair.host.Way() == "lan" && pair.host.RemoteAddress() == "127.0.0.1");
	pair.host.Trust();
	std::vector<Bytes> messages;
	for (size_t size : {size_t(1), size_t(2), kPiece - 1, kPiece, kPiece + 1, size_t(2 * kPiece), size_t(32768), kMaxMessage - 1, kMaxMessage}) messages.push_back(Pattern(size, uint32_t(size)));
	CHECK(Carry(pair.host, pair.guest, messages));
	CHECK(Carry(pair.guest, pair.host, messages));
	messages.assign(64, Pattern(kMaxMessage, 3));  // 4 MiB
	const auto began = Clock::now();
	CHECK(Carry(pair.host, pair.guest, messages));
	std::printf("  4 MiB in %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count()));
	messages.assign(2000, Pattern(40, 4));
	CHECK(Carry(pair.guest, pair.host, messages));
	CHECK(pair.host.Send(messages[0].data(), 0) == Peer::Sent::No);
	const Bytes too_long(kMaxMessage + 1);
	CHECK(pair.host.Send(too_long.data(), too_long.size()) == Peer::Sent::No);
	// somebody who does not read: bounded here, and the sender is told
	const Bytes large = Pattern(kMaxMessage, 5);
	Peer::Sent last = Peer::Sent::Yes;
	for (int i = 0; i < 400 && last == Peer::Sent::Yes; ++i) last = pair.host.Send(large.data(), large.size());
	CHECK(last == Peer::Sent::TooMuch);
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	CHECK(pair.guest.Queued() <= kHostsWindow + kFirstWindow);
	// what was said last arrives though the connection is closed at once
	Pair second;
	CHECK(second.Connect(Local(), Local()));
	const Bytes word = Pattern(1000, 6);
	second.host.Send(word.data(), word.size());
	second.host.Close();
	std::vector<Bytes> heard;
	CHECK(Until([&] {
		second.guest.Poll();
		for (Bytes& message : second.guest.Receive(65536, 8, kMaxMessage)) heard.push_back(message);
		return heard.size() == 1;
	}) && heard[0] == word);
	CHECK(Until([&] { return second.guest.Poll() == State::Closed; }));
	CHECK(second.host.Poll() == State::Closed && second.host.Send(word.data(), 1) == Peer::Sent::No);
}

// The second channel: unordered, never resent; bounded; nothing too long.
void TestDatagrams() {
	Pair pair;
	CHECK(pair.Connect(Local(), Local()));
	const Bytes one = Pattern(kMaxDatagram, 11);
	CHECK(Until([&] {
		pair.host.Poll();
		pair.guest.Poll();
		return pair.host.SendDatagram(one.data(), 1);
	}));
	const Bytes too_long(kMaxDatagram + 1);
	CHECK(!pair.host.SendDatagram(too_long.data(), too_long.size()) && !pair.host.SendDatagram(one.data(), 0));
	size_t sent = 0;
	for (int i = 0; i < 400; ++i) {
		const Bytes d = Pattern(1 + (i * 37) % kMaxDatagram, uint32_t(i));
		if (pair.guest.SendDatagram(d.data(), d.size())) ++sent;
	}
	std::vector<Bytes> got;
	Until([&] {
		pair.host.Poll();
		for (auto& d : pair.host.ReceiveDatagrams(64)) got.push_back(std::move(d));
		return got.size() + 1 >= sent + 1;
	});
	std::printf("  datagrams: %zu sent, %zu came\n", sent, got.size());
	CHECK(sent == 400 && got.size() >= 380 && got.size() <= sent);
	for (const Bytes& d : got) CHECK(!d.empty() && d.size() <= kMaxDatagram);
	// the reliable channel beside it goes on as before
	const std::vector<Bytes> messages(20, Pattern(5000, 12));
	CHECK(Carry(pair.host, pair.guest, messages));
	// nobody who reads: what waits is bounded, the oldest go
	for (int i = 0; i < 2000; ++i) pair.guest.SendDatagram(one.data(), one.size());
	std::this_thread::sleep_for(std::chrono::milliseconds(500));
	pair.host.Poll();
	size_t waiting = 0;
	for (auto& d : pair.host.ReceiveDatagrams(100000)) waiting += d.size();
	CHECK(waiting <= kDatagramsQueued);
}

void TestRefusals() {
	// nothing to give an address of, and nobody to ask
	Peer alone;
	Settings settings;
	settings.bind = "127.0.0.1";
	CHECK(alone.Invite(settings, Own().certificate, Own().key).empty());
	CHECK(Until([&] { return alone.Poll() == State::Closed; }) && alone.Reason().find("no address") != std::string::npos && alone.Own().empty());
	Peer bad;
	CHECK(!bad.Invite(Local(), "rubbish", Own().key).empty());
	Peer mismatched;
	settings = Local();
	for (int i = 0; i < 5; ++i) settings.servers.push_back({false, "127.0.0.1", 1, "", ""});
	CHECK(!mismatched.Invite(settings, Own().certificate, Own().key).empty());

	Peer host;
	CHECK(host.Invite(Local(), Own().certificate, Own().key).empty() && !host.Invite(Local(), Own().certificate, Own().key).empty());
	CHECK(Until([&] { return host.Poll() == State::Waiting; }));
	const Bytes offer = host.Own();
	Description read;
	CHECK(Read(offer.data(), offer.size(), Accept{true, true}, read).empty() && std::memcmp(read.fingerprint, Own().fingerprint, 32) == 0 && read.candidates.size() == 1);
	// another host's key, an offer as an answer, addresses that may not be tried
	CHECK(!Peer().Answer(Local(), offer.data(), offer.size(), Other().fingerprint).empty());
	CHECK(!host.Complete(offer.data(), offer.size()).empty());
	CHECK(!Peer().Answer(Settings{}, offer.data(), offer.size(), Own().fingerprint).empty());
	CHECK(!Peer().Complete(offer.data(), offer.size()).empty());
	// half open: an answer, and nobody comes
	Peer guest;
	CHECK(guest.Answer(Local(), offer.data(), offer.size(), Own().fingerprint).empty() && Until([&] { return guest.Poll() == State::Connecting; }));
	const Bytes answer = guest.Own();
	guest.Close();
	CHECK(host.Complete(answer.data(), answer.size()).empty() && !host.Complete(answer.data(), answer.size()).empty());
	CHECK(host.Poll() == State::Connecting);
	host.Close();
	CHECK(host.Poll() == State::Closed);
}

// ---- who is not whom he says ----

// A guest's answer with libdatachannel itself, which does as it is told here.
struct Raw {
	std::shared_ptr<rtc::PeerConnection> connection;
	std::shared_ptr<rtc::DataChannel> channel;
	std::atomic<bool> gathered{false}, open{false}, closed{false};

	Raw(const Bytes& offer, bool claim_other = false, size_t most = 262144) {
		rtc::Configuration config;
		config.disableAutoNegotiation = true;
		config.bindAddress = "127.0.0.1";
		config.maxMessageSize = most;
		connection = std::make_shared<rtc::PeerConnection>(config);
		connection->onGatheringStateChange([this](rtc::PeerConnection::GatheringState state) { gathered = gathered || state == rtc::PeerConnection::GatheringState::Complete; });
		connection->onStateChange([this](rtc::PeerConnection::State state) { closed = closed || state == rtc::PeerConnection::State::Closed || state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Disconnected; });
		Description read;
		Read(offer.data(), offer.size(), Accept{true, true}, read);
		rtc::DataChannelInit init;
		init.negotiated = true;
		init.id = 0;
		channel = connection->createDataChannel("match", init);
		channel->onOpen([this] { open = true; });
		channel->onMessage([](rtc::message_variant) {});
		std::string sdp = ToSdp(read);
		sdp.replace(sdp.find("max-message-size:65536"), 22, "max-message-size:262144");
		connection->setRemoteDescription(rtc::Description(sdp, rtc::Description::Type::Offer));
		connection->setLocalDescription(rtc::Description::Type::Answer);
		Until([this] { return gathered.load(); });
		const auto local = connection->localDescription();
		Description own;
		own.offer = false;
		own.ufrag = *local->iceUfrag();
		own.pwd = *local->icePwd();
		ReadFingerprint(local->fingerprint()->value, own.fingerprint);
		if (claim_other) own.fingerprint[3] ^= 1;
		for (const rtc::Candidate& candidate : local->candidates()) {
			Candidate one;
			if (ReadOwnCandidate(candidate.candidate(), one)) own.candidates.push_back(one);
		}
		answer = Write(own);
	}
	~Raw() {
		connection->resetCallbacks();
		channel->resetCallbacks();
		connection->close();
	}
	Bytes answer;
};

Peer* Invited() {
	auto* host = new Peer;
	host->Invite(Local(), Own().certificate, Own().key);
	Until([&] { return host->Poll() == State::Waiting; });
	return host;
}

// The other end of an invitation with a certificate of its own choosing: none at all.
bool HandshakeWithoutCertificate(Peer& host, bool with_certificate, bool& done) {
	struct Line {
		std::mutex mutex;
		std::deque<std::string> in;
		std::atomic<bool> connected{false}, gathered{false};
		juice_agent_t* agent = nullptr;
	} line;
	const Bytes offer = host.Own();
	Description read;
	Read(offer.data(), offer.size(), Accept{true, true}, read);
	juice_config_t config = {};
	config.bind_address = "127.0.0.1";
	config.user_ptr = &line;
	config.cb_state_changed = [](juice_agent_t*, juice_state_t state, void* to) {
		if (state == JUICE_STATE_CONNECTED || state == JUICE_STATE_COMPLETED) static_cast<Line*>(to)->connected = true;
	};
	config.cb_gathering_done = [](juice_agent_t*, void* to) { static_cast<Line*>(to)->gathered = true; };
	config.cb_recv = [](juice_agent_t*, const char* data, size_t size, void* to) {
		std::lock_guard<std::mutex> lock(static_cast<Line*>(to)->mutex);
		static_cast<Line*>(to)->in.emplace_back(data, size);
	};
	line.agent = juice_create(&config);
	juice_set_remote_description(line.agent, ToSdp(read).c_str());
	juice_gather_candidates(line.agent);
	Until([&] { return line.gathered.load(); });
	char sdp[JUICE_MAX_SDP_STRING_LEN];
	juice_get_local_description(line.agent, sdp, sizeof sdp);
	Description own;
	own.offer = false;
	std::string text(sdp);
	const auto value = [&text](const std::string& name) {
		const size_t at = text.find(name) + name.size();
		return text.substr(at, text.find_first_of("\r\n", at) - at);
	};
	own.ufrag = value("a=ice-ufrag:");
	own.pwd = value("a=ice-pwd:");
	std::memcpy(own.fingerprint, Other().fingerprint, 32);
	Candidate candidate;
	ReadOwnCandidate("candidate:" + value("a=candidate:"), candidate);
	own.candidates.push_back(candidate);
	const Bytes answer = Write(own);
	host.Complete(answer.data(), answer.size());
	Until([&] { return line.connected.load(); });

	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context random;
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config tls;
	mbedtls_timing_delay_context timer;
	mbedtls_x509_crt certificate;
	mbedtls_pk_context key;
	mbedtls_entropy_init(&entropy);
	mbedtls_ctr_drbg_init(&random);
	mbedtls_ssl_init(&ssl);
	mbedtls_ssl_config_init(&tls);
	mbedtls_x509_crt_init(&certificate);
	mbedtls_pk_init(&key);
	mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0);
	mbedtls_ssl_config_defaults(&tls, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT);
	mbedtls_ssl_conf_authmode(&tls, MBEDTLS_SSL_VERIFY_NONE);
	mbedtls_ssl_conf_rng(&tls, mbedtls_ctr_drbg_random, &random);
	if (with_certificate) {
		mbedtls_x509_crt_parse(&certificate, reinterpret_cast<const unsigned char*>(Other().certificate.c_str()), Other().certificate.size() + 1);
		mbedtls_pk_parse_key(&key, reinterpret_cast<const unsigned char*>(Other().key.c_str()), Other().key.size() + 1, nullptr, 0, mbedtls_ctr_drbg_random, &random);
		mbedtls_ssl_conf_own_cert(&tls, &certificate, &key);
	}
	mbedtls_ssl_setup(&ssl, &tls);
	mbedtls_ssl_set_hostname(&ssl, nullptr);
	mbedtls_ssl_set_timer_cb(&ssl, &timer, mbedtls_timing_set_delay, mbedtls_timing_get_delay);
	mbedtls_ssl_set_bio(&ssl, &line, [](void* to, const unsigned char* data, size_t size) {
		juice_send(static_cast<Line*>(to)->agent, reinterpret_cast<const char*>(data), size);
		return int(size);
	}, [](void* to, unsigned char* data, size_t size) {
		auto* from = static_cast<Line*>(to);
		std::lock_guard<std::mutex> lock(from->mutex);
		if (from->in.empty()) return MBEDTLS_ERR_SSL_WANT_READ;
		const std::string one = from->in.front();
		from->in.pop_front();
		std::memcpy(data, one.data(), std::min(size, one.size()));
		return int(std::min(size, one.size()));
	}, nullptr);
	int status = MBEDTLS_ERR_SSL_WANT_READ;
	Until([&] {
		host.Poll();
		status = mbedtls_ssl_handshake(&ssl);
		return status != MBEDTLS_ERR_SSL_WANT_READ && status != MBEDTLS_ERR_SSL_WANT_WRITE;
	}, 8000);
	done = status == 0;
	// what the host does with one that is through shows in what it says next (an SCTP
	// INIT); one that was turned away is sent an alert
	bool spoken = false;
	unsigned char in[2048];
	const bool refused = Until([&] {
		host.Poll();
		const int got = mbedtls_ssl_read(&ssl, in, sizeof in);
		if (got > 0) spoken = true;
		return spoken || (got != MBEDTLS_ERR_SSL_WANT_READ && got != MBEDTLS_ERR_SSL_WANT_WRITE && got <= 0);
	}, 8000);
	mbedtls_ssl_free(&ssl);
	mbedtls_ssl_config_free(&tls);
	mbedtls_ctr_drbg_free(&random);
	mbedtls_entropy_free(&entropy);
	mbedtls_x509_crt_free(&certificate);
	mbedtls_pk_free(&key);
	juice_destroy(line.agent);
	return refused && !spoken;
}

void TestIdentity() {
	// a guest whose certificate is not the one in his answer
	{
		std::unique_ptr<Peer> host(Invited());
		Raw raw(host->Own(), true);
		CHECK(host->Complete(raw.answer.data(), raw.answer.size()).empty());
		CHECK(Until([&] { return host->Poll() == State::Closed; }) && !raw.open);
	}
	// somebody in between who answers the guest with an invitation of his own: the key
	// is not the host's. He can say the host's fingerprint, but then not shake hands
	{
		Peer between;
		CHECK(between.Invite(Local(), Other().certificate, Other().key).empty() && Until([&] { return between.Poll() == State::Waiting; }));
		Bytes offer = between.Own();
		CHECK(!Peer().Answer(Local(), offer.data(), offer.size(), Own().fingerprint).empty());
		Description forged;
		Read(offer.data(), offer.size(), Accept{true, true}, forged);
		std::memcpy(forged.fingerprint, Own().fingerprint, 32);
		offer = Write(forged);
		Peer guest;
		CHECK(guest.Answer(Local(), offer.data(), offer.size(), Own().fingerprint).empty() && Until([&] { return guest.Poll() == State::Connecting; }));
		const Bytes answer = guest.Own();
		CHECK(between.Complete(answer.data(), answer.size()).empty());
		CHECK(Until([&] {
			CHECK(guest.Poll() != State::Open);
			between.Poll();
			return guest.Poll() == State::Closed;
		}));
	}
	// and one who shows no certificate, or (to see that the test would notice) another
	for (bool with : {false, true}) {
		std::unique_ptr<Peer> host(Invited());
		bool done = false;
		CHECK(HandshakeWithoutCertificate(*host, with, done) == !with);
		CHECK(host->Poll() != State::Open);
	}
}

// ---- what one who is connected may not do ----

void TestAdversary() {
	struct Case {
		const char* name;
		std::function<void(Raw&)> act;
	};
	const auto frame = [](std::initializer_list<int> head, size_t more = 0) {
		rtc::binary out;
		for (int byte : head) out.push_back(std::byte(byte));
		out.resize(out.size() + more, std::byte(65));
		return out;
	};
	const std::vector<Case> cases = {
		{"empty", [&](Raw& raw) { raw.channel->send(rtc::binary()); }},
		{"text", [&](Raw& raw) { raw.channel->send(std::string("hello")); }},
		{"unknown", [&](Raw& raw) { raw.channel->send(frame({0x77, 1, 2, 3})); }},
		{"too long for a piece", [&](Raw& raw) { raw.channel->send(frame({0x11, 0, 1, 0, 0}, 30000)); }},
		{"a message of 4 GB", [&](Raw& raw) { raw.channel->send(frame({0x11, 255, 255, 255, 255}, kPiece)); }},
		{"longer than it may be yet", [&](Raw& raw) { raw.channel->send(frame({0x13, 0, 0, 8, 1}, 2049)); }},
		{"no length", [&](Raw& raw) { raw.channel->send(frame({0x13, 0, 0})); }},
		{"nothing in it", [&](Raw& raw) { raw.channel->send(frame({0x13, 0, 0, 0, 0})); }},
		{"less than it said", [&](Raw& raw) { raw.channel->send(frame({0x13, 0, 0, 0, 9}, 3)); }},
		{"more than it said", [&](Raw& raw) { raw.channel->send(frame({0x13, 0, 0, 0, 2}, 3)); }},
		{"goes on with nothing", [&](Raw& raw) { raw.channel->send(frame({0x12}, 30)); }},
		{"small pieces", [&](Raw& raw) { raw.channel->send(frame({0x11, 0, 0, 1, 0}, 1)); }},
		{"a window backwards", [&](Raw& raw) { raw.channel->send(frame({0x20, 0, 0, 0, 0, 0, 0, 0, 1})); }},
		{"a window without end", [&](Raw& raw) { raw.channel->send(frame({0x20, 255, 255, 255, 255, 255, 255, 255, 255})); }},
		{"a short window", [&](Raw& raw) { raw.channel->send(frame({0x20, 0, 9})); }},
		{"many at once", [&](Raw& raw) {
			 for (int i = 0; i < 200000 && raw.channel->isOpen(); ++i) raw.channel->send(frame({0x13, 0, 0, 0, 1}, 1));
		 }},
		{"a lot at once", [&](Raw& raw) {
			 for (int i = 0; i < 4000 && raw.channel->isOpen(); ++i) raw.channel->send(frame({0x11, 0, 1, 0, 0}, kPiece));
		 }},
		{"channels of its own", [&](Raw& raw) {
			 for (int i = 0; i < 100; ++i) raw.connection->createDataChannel("more" + std::to_string(i));
		 }},
	};
	for (const Case& one : cases) {
		std::unique_ptr<Peer> host(Invited());
		Raw raw(host->Own());
		CHECK(host->Complete(raw.answer.data(), raw.answer.size()).empty());
		if (!Until([&] { return host->Poll() == State::Open && raw.open; })) {
			std::printf("FAIL %s: not open\n", one.name);
			++failures;
			continue;
		}
		size_t most = 0;
		std::atomic<bool> acted{false};
		std::thread actor([&] {
			try {
				one.act(raw);
			} catch (const std::exception&) {
			}
			acted = true;
		});
		// (it is not looked at for a while: what waits is bounded all the same)
		for (int i = 0; i < 15; ++i) {
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
			most = std::max(most, host->Queued());
		}
		const bool closed = Until([&] {
			most = std::max(most, host->Queued());
			host->Receive(65536, 1, 2048);
			return host->Poll() == State::Closed;
		}, 10000);
		++checks;
		if (!closed || most > kFirstWindow + kMaxMessage || host->Reason().empty()) {
			++failures;
			std::printf("FAIL %s: closed %d, %zu waited, \"%s\"\n", one.name, int(closed), most, host->Reason().c_str());
		}
		actor.join();
		CHECK(acted);
	}
	// the last still works
	Pair pair;
	CHECK(pair.Connect(Local(), Local()));
}

// ---- lines ----

// A router and a bad line between two on this computer: either sees the other at an
// address of this one's.
class Box {
public:
	Box(double loss, int delay_ms, int jitter_ms) : loss_(loss), delay_(delay_ms), jitter_(jitter_ms) {
		for (int side = 0; side < 2; ++side) {
			sockets_[side] = socket(AF_INET, SOCK_DGRAM, 0);
			sockaddr_in address = {};
			address.sin_family = AF_INET;
			address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			if (bind(sockets_[side], reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) std::abort();
			socklen_t length = sizeof address;
			getsockname(sockets_[side], reinterpret_cast<sockaddr*>(&address), &length);
			ports_[side] = ntohs(address.sin_port);
		}
		thread_ = std::thread([this] { Run(); });
	}
	~Box() {
		stop_ = true;
		thread_.join();
		close(sockets_[0]);
		close(sockets_[1]);
	}
	// What is passed on: the one address is the box's.
	void Change(Bytes& description, bool offer) {
		Description read;
		Read(description.data(), description.size(), Accept{true, true}, read);
		const int side = offer ? 0 : 1;
		real_[side] = read.candidates[0].port;
		read.candidates[0].port = ports_[side];
		description = Write(read);
	}
	std::atomic<bool> cut{false};
	std::atomic<int> passed{0}, lost{0};

private:
	struct Datagram {
		Clock::time_point due;
		int side;
		std::string bytes;
	};
	// sockets_[0] stands for the host: the guest sends there, and hears the host from it
	void Run() {
		std::mt19937 random(5);
		std::vector<Datagram> waiting;
		while (!stop_) {
			pollfd both[2] = {{sockets_[0], POLLIN, 0}, {sockets_[1], POLLIN, 0}};
			poll(both, 2, 1);
			for (int side = 0; side < 2; ++side) {
				char in[2048];
				ssize_t size;
				while ((both[side].revents & POLLIN) && (size = recv(sockets_[side], in, sizeof in, MSG_DONTWAIT)) > 0) {
					if (cut || std::uniform_real_distribution<>(0, 1)(random) < loss_) {
						++lost;
						continue;
					}
					waiting.push_back({Clock::now() + std::chrono::milliseconds(delay_ + (jitter_ > 0 ? int(random() % uint32_t(jitter_)) : 0)), side, std::string(in, size_t(size))});
				}
			}
			const auto now = Clock::now();
			for (size_t i = 0; i < waiting.size();) {
				if (waiting[i].due > now) {
					++i;
					continue;
				}
				sockaddr_in to = {};
				to.sin_family = AF_INET;
				to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
				to.sin_port = htons(real_[waiting[i].side]);
				sendto(sockets_[1 - waiting[i].side], waiting[i].bytes.data(), waiting[i].bytes.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof to);
				++passed;
				waiting.erase(waiting.begin() + long(i));
			}
		}
	}
	int sockets_[2];
	uint16_t ports_[2];
	std::atomic<uint16_t> real_[2]{};
	double loss_;
	int delay_, jitter_;
	std::atomic<bool> stop_{false};
	std::thread thread_;
};

// (CarryThroughWeather) three of SCTP's longest waits; all of it, at most
constexpr int kQuietMs = 30000;
constexpr int kWeatherMostMs = 180000;

void TestWeather() {
	struct Weather {
		double loss;
		int delay, jitter;
	};
	for (const Weather weather : {Weather{0, 50, 0}, Weather{0.05, 30, 20}, Weather{0.15, 20, 30}}) {
		Box box(weather.loss, weather.delay, weather.jitter);
		Pair pair;
		CHECK(pair.Connect(Local(), Local(), [&](Bytes& bytes, bool offer) { box.Change(bytes, offer); }, 40000));
		pair.host.Trust();
		std::vector<Bytes> messages;
		for (uint32_t i = 0; i < 40; ++i) messages.push_back(Pattern(i % 10 == 0 ? 32768 : 100 + i, i));
		const auto began = Clock::now();
		long long there = 0, back = 0;
		CHECK(CarryThroughWeather(pair.host, pair.guest, messages, kQuietMs, kWeatherMostMs, there));
		CHECK(CarryThroughWeather(pair.guest, pair.host, messages, kQuietMs, kWeatherMostMs, back));
		std::printf("  loss %.0f %%, %d..%d ms: two times %zu messages in %lld ms, %d datagrams, %d lost, longest silence %lld ms\n", weather.loss * 100, weather.delay, weather.delay + weather.jitter, messages.size(), static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count()), box.passed.load(), box.lost.load(), std::max(there, back));
		CHECK(box.passed > 100 && (weather.loss == 0 || box.lost > 0));
	}
	// a line that is cut: the end is noticed
	Box box(0, 0, 0);
	Pair pair;
	CHECK(pair.Connect(Local(), Local(), [&](Bytes& bytes, bool offer) { box.Change(bytes, offer); }));
	box.cut = true;
	const auto began = Clock::now();
	CHECK(Until([&] { return pair.host.Poll() == State::Closed; }, 60000));
	std::printf("  a cut line is noticed after %.1f s\n", std::chrono::duration<double>(Clock::now() - began).count());
}

// People take their time: longer than ICE does by itself (39.5 s), before the answer is
// made and before it is given back. And without patience it does end.
void TestPatience() {
	Settings patient = Local();
	patient.patience_ms = 120000;
	Box late_box(0, 0, 0), hasty_box(0, 0, 0);
	late_box.cut = hasty_box.cut = true;  // (as the host's router, until the host sends too)
	Pair early, late, hasty;
	for (Pair* pair : {&early, &late, &hasty}) {
		CHECK(pair->host.Invite(Local(), Own().certificate, Own().key).empty());
		CHECK(Until([&] { return pair->host.Poll() == State::Waiting; }));
		pair->offer = pair->host.Own();
	}
	const auto answer = [](Pair& pair, const Settings& settings) {
		CHECK(pair.guest.Answer(settings, pair.offer.data(), pair.offer.size(), Own().fingerprint).empty() && Until([&] { return pair.guest.Poll() == State::Connecting; }));
		pair.answer = pair.guest.Own();
	};
	late_box.Change(late.offer, true);
	hasty_box.Change(hasty.offer, true);
	answer(late, patient);
	answer(hasty, Local());
	late_box.Change(late.answer, false);
	bool ended = false;
	Until([&] {
		for (Pair* pair : {&early, &late, &hasty}) pair->host.Poll();
		late.guest.Poll();
		ended = ended || hasty.guest.Poll() == State::Closed;
		return false;
	}, 50000);
	CHECK(ended && late.guest.Poll() == State::Connecting && early.host.Poll() == State::Waiting);
	CHECK(late_box.lost > 12);  // (it went on)
	late_box.cut = false;
	answer(early, patient);
	for (Pair* pair : {&early, &late}) {
		CHECK(pair->host.Complete(pair->answer.data(), pair->answer.size()).empty());
		CHECK(Until([&] { return pair->host.Poll() == State::Open && pair->guest.Poll() == State::Open; }));
		CHECK(Carry(pair->guest, pair->host, {Pattern(1000, 3)}));
	}
}

// ---- servers on this computer ----

struct Turn {
	juice_server_t* server;
	uint16_t port;
	Turn() {
		static juice_server_credentials_t credentials = {"user", "secret", 10};
		juice_server_config_t config = {};
		config.bind_address = "127.0.0.1";
		config.external_address = "127.0.0.1";
		config.credentials = &credentials;
		config.credentials_count = 1;
		config.max_allocations = 10;
		config.max_peers = 10;
		config.realm = "test";
		server = server_create(&config);
		port = server != nullptr ? server_get_port(server) : 0;
	}
	~Turn() { server_destroy(server); }
};

void TestRelay() {
	Turn turn;
	CHECK(turn.server != nullptr);
	Settings settings = Local();
	settings.servers.push_back({true, "127.0.0.1", turn.port, "user", "secret"});
	settings.relay_only = true;
	Pair pair;
	CHECK(pair.Connect(settings, settings, nullptr, 40000));
	// what is told has nothing but relays
	for (const Bytes& bytes : {pair.offer, pair.answer}) {
		Description read;
		CHECK(Read(bytes.data(), bytes.size(), Accept{true, true}, read).empty() && !read.candidates.empty());
		for (const Candidate& candidate : read.candidates) CHECK(candidate.kind == CandidateKind::Relayed);
	}
	CHECK(pair.host.Way() == "relayed" && pair.guest.Way() == "relayed");
	pair.host.Trust();
	CHECK(Carry(pair.host, pair.guest, std::vector<Bytes>(10, Pattern(32768, 9))));
	CHECK(Carry(pair.guest, pair.host, std::vector<Bytes>(10, Pattern(2000, 9))));
	// one behind a relay and one not
	Pair half;
	CHECK(half.Connect(settings, Local(), nullptr, 40000) && half.host.Way() == "relayed");
	CHECK(Carry(half.guest, half.host, {Pattern(1000, 3)}));

	// an address that says it is a relay and is the other's own ear: nothing comes there
	// from one who wants relays only
	for (bool relay_only : {true, false}) {
		const int ear = socket(AF_INET, SOCK_DGRAM, 0);
		sockaddr_in address = {};
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		CHECK(bind(ear, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0);
		socklen_t length = sizeof address;
		getsockname(ear, reinterpret_cast<sockaddr*>(&address), &length);
		Settings own = settings;
		own.relay_only = relay_only;
		Peer victim;
		CHECK(victim.Invite(own, Own().certificate, Own().key).empty() && Until([&] { return victim.Poll() == State::Waiting; }));
		const uint16_t own_port = [&] {
			Description read;
			const Bytes bytes = victim.Own();
			Read(bytes.data(), bytes.size(), Accept{true, true}, read);
			for (const Candidate& candidate : read.candidates)
				if (candidate.kind == CandidateKind::Host) return candidate.port;
			return uint16_t(0);
		}();
		CHECK((own_port == 0) == relay_only);
		Description liar;
		liar.offer = false;
		liar.ufrag = "abcd";
		liar.pwd = "0123456789abcdefghijkl";
		Candidate candidate;
		candidate.kind = CandidateKind::Relayed;
		inet_pton(AF_INET, "127.0.0.1", candidate.address);
		candidate.port = ntohs(address.sin_port);
		candidate.priority = 1000;
		liar.candidates.push_back(candidate);
		const Bytes bytes = Write(liar);
		const unsigned long kept = command_rtc_relay_only_kept();
		CHECK(victim.Complete(bytes.data(), bytes.size()).empty());
		// (over the relay something may come: from the relay's port, which is not the victim's)
		int direct = 0, relayed = 0;
		std::vector<uint16_t> from_ports;
		Until([&] {
			victim.Poll();
			char in[2048];
			sockaddr_in from = {};
			socklen_t size = sizeof from;
			if (recvfrom(ear, in, sizeof in, MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&from), &size) > 0) from_ports.push_back(ntohs(from.sin_port));
			return false;
		}, 2500);
		Description read;
		const Bytes said = victim.Own();
		Read(said.data(), said.size(), Accept{true, true}, read);
		for (uint16_t port : from_ports) {
			bool relay = false;
			for (const Candidate& one : read.candidates) relay = relay || (one.kind == CandidateKind::Relayed && one.port == port);
			++(relay ? relayed : direct);
		}
		std::printf("  relay only %d: %d datagrams from its own address, %d from the relay, %lu kept back\n", int(relay_only), direct, relayed, command_rtc_relay_only_kept() - kept);
		CHECK((direct == 0) == relay_only && (!relay_only || command_rtc_relay_only_kept() > kept));
		close(ear);
	}
	// no relay there: said, and no other way is tried
	Settings nowhere = settings;
	nowhere.servers[0].password = "wrong";
	Peer alone;
	CHECK(alone.Invite(nowhere, Own().certificate, Own().key).empty());
	CHECK(Until([&] { return alone.Poll() == State::Closed; }, 40000) && alone.Reason().find("relay") != std::string::npos);
}

// A STUN server is asked when it is named, and only then.
void TestStun() {
	const int stun = socket(AF_INET, SOCK_DGRAM, 0);
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	CHECK(bind(stun, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0);
	socklen_t length = sizeof address;
	getsockname(stun, reinterpret_cast<sockaddr*>(&address), &length);
	std::atomic<int> asked{0};
	std::atomic<bool> stop{false};
	std::thread server([&] {
		while (!stop) {
			pollfd one = {stun, POLLIN, 0};
			if (poll(&one, 1, 20) <= 0) continue;
			uint8_t in[512];
			sockaddr_in from = {};
			socklen_t size = sizeof from;
			if (recvfrom(stun, in, sizeof in, 0, reinterpret_cast<sockaddr*>(&from), &size) < 20) continue;
			++asked;
			// a binding answer that says: you are 8.8.4.4:4444
			uint8_t out[32] = {1, 1, 0, 12};
			std::memcpy(out + 4, in + 4, 16);
			const uint8_t mapped[12] = {0, 0x20, 0, 8, 0, 1, uint8_t(4444 >> 8 ^ 0x21), uint8_t(4444 & 255) ^ 0x12, 8 ^ 0x21, 8 ^ 0x12, 4 ^ 0xa4, 4 ^ 0x42};
			std::memcpy(out + 20, mapped, 12);
			sendto(stun, out, sizeof out, 0, reinterpret_cast<sockaddr*>(&from), size);
		}
	});
	Settings settings;  // (nothing of the local network is told)
	settings.bind = "127.0.0.1";
	{
		Peer without;
		without.Invite(settings, Own().certificate, Own().key);
		CHECK(Until([&] { return without.Poll() == State::Closed; }) && asked == 0);
	}
	settings.servers.push_back({false, "127.0.0.1", ntohs(address.sin_port), "", ""});
	Peer host;
	CHECK(host.Invite(settings, Own().certificate, Own().key).empty() && Until([&] { return host.Poll() == State::Waiting; }) && asked > 0);
	const Bytes offer = host.Own();
	Description read;
	CHECK(Read(offer.data(), offer.size(), Accept{true, true}, read).empty() && read.candidates.size() == 1 && read.candidates[0].kind == CandidateKind::Reflexive && AddressText(read.candidates[0]) == "8.8.4.4" && read.candidates[0].port == 4444);
	// relay only does not ask it
	const int before = asked;
	settings.relay_only = true;
	Peer hidden;
	hidden.Invite(settings, Own().certificate, Own().key);
	CHECK(Until([&] { return hidden.Poll() == State::Closed; }));
	CHECK(asked - before <= 1);  // (the first host's may have asked again)
	stop = true;
	server.join();
	close(stun);
}

// ---- the router ----

void TestPortMapping() {
	using P = FakeGateway::Pcp;
	using U = FakeGateway::Upnp;
	PortMapper& mapper = PortMapper::Get();
	struct Case {
		const char* name;
		P pcp;
		U upnp;
		bool mapped;
		const char* how;
	};
	const Case cases[] = {
		{"PCP", P::Good, U::Off, true, "PCP"},
		{"NAT-PMP", P::NatPmp, U::Off, true, "NAT-PMP"},
		{"UPnP", P::Silent, U::Good, true, "UPnP"},
		{"nobody", P::Silent, U::Off, false, ""},
		{"a private address", P::PrivateAddress, U::Off, false, ""},
		{"refused", P::Refuses, U::Off, false, ""},
		{"rubbish", P::Garbage, U::Garbage, false, ""},
		{"another computer", P::Silent, U::OtherHost, false, ""},
		{"a name", P::Silent, U::OtherName, false, ""},
		{"huge", P::Silent, U::Huge, false, ""},
		{"redirections", P::Silent, U::Redirects, false, ""},
		{"without end", P::Silent, U::Endless, false, ""},
		{"no service", P::Silent, U::NoService, false, ""},
		{"an error without a number", P::Silent, U::ErrorWithoutCode, false, ""},
		{"a lifetime of nothing", P::ZeroLifetime, U::Off, true, "PCP"},
	};
	for (const Case& one : cases) {
		FakeGateway gateway(one.pcp, one.upnp);
		CHECK(PortMapper::UseGateway("127.0.0.1", gateway.pcp_port, gateway.ssdp_port));
		std::this_thread::sleep_for(std::chrono::milliseconds(30));
		CHECK(gateway.requests == 0);
		const auto began = Clock::now();
		CHECK(mapper.Start(8452, one.mapped).empty() && !mapper.Start(8453, true).empty());
		CHECK(std::chrono::duration<double>(Clock::now() - began).count() < 1.0);  // (nothing waits for the router)
		CHECK(!PortMapper::UseGateway(nullptr, 0, 0));
		PortMapper::Status status;
		CHECK(Until([&] {
			status = mapper.Poll();
			return status.state == PortMapper::State::Mapped || status.state == PortMapper::State::Failed;
		}, 40000));
		const bool good = (status.state == PortMapper::State::Mapped) == one.mapped && (!one.mapped || (status.address == "8.8.4.4" && status.how == one.how && status.port == gateway.mapped_port && status.port == 8452));
		++checks;
		if (!good) {
			++failures;
			std::printf("FAIL %s: state %d, %s:%d by %s, \"%s\"\n", one.name, int(status.state), status.address.c_str(), status.port, status.how.c_str(), status.problem.c_str());
		}
		CHECK(gateway.longest_lifetime <= 7200 && (!one.mapped || gateway.longest_lifetime == 7200));
		if (one.upnp == U::Redirects) CHECK(gateway.http_requests >= 1);
		if (one.pcp == P::ZeroLifetime) {
			const int before = gateway.requests;
			std::this_thread::sleep_for(std::chrono::milliseconds(1000));
			CHECK(gateway.requests - before <= 7);
		}
		const auto stopping = Clock::now();
		CHECK(mapper.StopAndWait(15000) && mapper.Poll().state == PortMapper::State::Off);
		if (one.mapped) CHECK(gateway.unmapped >= 1);
		std::printf("  %s: %d requests, %d mapped, %d taken back, ended in %.1f s\n", one.name, gateway.requests.load() + gateway.http_requests.load(), gateway.mapped.load(), gateway.unmapped.load(), std::chrono::duration<double>(Clock::now() - stopping).count());
	}
	PortMapper::UseGateway(nullptr, 0, 0);
}

}  // namespace

// An agent at the address of one that is being destroyed keeps its own protection.
void TestHeld() {
	auto* agent = reinterpret_cast<juice_agent*>(uintptr_t(0x1000));
	int at = -1;
	unsigned long first = 0;
	command_rtc_hold(agent, 0, 1000, &at);
	const int old = command_rtc_held(agent, &first);
	CHECK(old >= 0 && !command_rtc_is_relay_only(agent));
	// (its memory is free, its place is not given back yet)
	command_rtc_hold(agent, 1, 0, &at);
	CHECK(command_rtc_is_relay_only(agent));
	command_rtc_give_back(old, first);
	CHECK(command_rtc_is_relay_only(agent));
	unsigned long second = 0;
	const int mine = command_rtc_held(agent, &second);
	CHECK(mine >= 0 && second != first);
	// and one that asks for nothing has nothing of the one before
	command_rtc_hold(agent, 0, 0, &at);
	CHECK(!command_rtc_is_relay_only(agent));
	command_rtc_give_back(mine, second);
	CHECK(command_rtc_held(agent, &first) < 0);
}

int main(int count, char** arguments) {
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	signal(SIGPIPE, SIG_IGN);
	const std::string only = count > 1 ? arguments[1] : "";
	const std::pair<const char*, void (*)()> parts[] = {
		{"held", TestHeld}, {"descriptions", TestDescriptions}, {"envelope", TestEnvelope}, {"connect", TestConnect}, {"datagrams", TestDatagrams}, {"refusals", TestRefusals}, {"identity", TestIdentity}, {"adversary", TestAdversary}, {"weather", TestWeather}, {"patience", TestPatience}, {"relay", TestRelay}, {"stun", TestStun}, {"mapping", TestPortMapping}};
	for (const auto& [name, run] : parts) {
		if (std::string(name).find(only) == std::string::npos) continue;
		const auto began = Clock::now();
		const int before = failures;
		run();
		std::printf("%s %s %.1f s\n", failures == before ? "ok" : "FAILED", name, std::chrono::duration<double>(Clock::now() - began).count());
	}
	Shutdown();
	std::printf("%s checks=%d failures=%d\n", failures == 0 ? "NET_RTC_TESTS_PASS" : "NET_RTC_TESTS_FAIL", checks, failures);
	return failures == 0 ? 0 : 1;
}
