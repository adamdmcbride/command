#pragma once
// One encrypted connection of two players through their routers: ICE finds a way,
// DTLS authenticates both by the fingerprints in their descriptions, SCTP carries
// messages in order. A host invites, a guest answers; what they tell each other
// (description.h) goes by any way.
//
// Nothing of the other side is believed. A message is announced by its length and may
// be refused before any more of it is kept; the other may only send what it was
// allowed to (a window, as HTTP/2 has), so what waits here is bounded whether or not
// anybody looks; who does more than that is cut off. libdatachannel's threads only
// put bytes into that bounded queue: everything else happens where Poll is called.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "net_rtc/description.h"

namespace net_rtc {

inline constexpr size_t kMaxMessage = 65536;
inline constexpr size_t kPiece = 16384;
inline constexpr size_t kMaxFrame = kPiece + 5;
inline constexpr size_t kFrameCost = 64;         // of each frame, beside its bytes
inline constexpr size_t kFirstWindow = 32768;    // before anything was said about it
inline constexpr size_t kTrustedWindow = 524288;
inline constexpr size_t kHostsWindow = 1048576;  // what a guest lets its host send
inline constexpr size_t kMaxUnsent = 16777216;
inline constexpr size_t kMaxServers = 4;
// The second channel: unordered, never resent (lockstep input over
// lockstep::DatagramLink, which repeats what is not acknowledged). A datagram of
// it is this long at most; so many bytes of them wait to be read at most (older
// ones go: they are as lost).
inline constexpr size_t kMaxDatagram = 1200;
inline constexpr size_t kDatagramsQueued = 262144;

struct Server {
	bool relay = false;  // TURN; else STUN
	std::string host;
	uint16_t port = 3478;
	std::string user, password;
};

struct Settings {
	// Empty by default: nobody is asked anything.
	std::vector<Server> servers;
	// Only over a relay: the other side sees the relay's address and never ours.
	bool relay_only = false;
	// Whether the other side is told the addresses of this computer in its own network.
	bool share_local = false;
	bool share_loopback = false;  // (tests, and two copies on one computer)
	Accept accept;
	// Guest: for how long it goes on trying, when people have to pass its answer on.
	uint32_t patience_ms = 0;
	std::string bind;  // one address to use, "" for all
	uint16_t port_begin = 0, port_end = 0;
};

enum class State { Idle, Gathering, Waiting, Connecting, Open, Closed };

class Peer {
public:
	Peer();
	~Peer();
	Peer(const Peer&) = delete;
	Peer& operator=(const Peer&) = delete;

	// Host: with the certificate guests know it by. "" or why not.
	std::string Invite(const Settings& settings, const std::string& certificate_pem, const std::string& key_pem);
	// Host: what came back for the invitation. Once.
	std::string Complete(const uint8_t* answer, size_t size);
	// Guest: `fingerprint` is the host's, known from elsewhere; another in the offer is
	// refused.
	std::string Answer(const Settings& settings, const uint8_t* offer, size_t size, const uint8_t fingerprint[kFingerprint]);
	// The bytes for the other side; empty until they are known (State::Waiting).
	std::vector<uint8_t> Own() const;

	State Poll();
	// Why it is closed.
	const std::string& Reason() const;

	enum class Sent { Yes, No, TooMuch };
	Sent Send(const uint8_t* data, size_t size);
	// Whole messages, so many and of so many bytes at most; a message longer than
	// `largest` closes the connection.
	std::vector<std::vector<uint8_t>> Receive(size_t most_bytes, size_t most_messages, size_t largest);
	// The unreliable channel: false when it is not open (or the datagram too long);
	// what has come, oldest first, `most` at a time.
	bool SendDatagram(const uint8_t* data, size_t size);
	std::vector<std::vector<uint8_t>> ReceiveDatagrams(size_t most);
	uint64_t DatagramsDropped() const;
	// Lets it send more at once.
	void Trust();
	// Sends what is waiting (two seconds at the most, elsewhere) and is gone.
	void Close();

	// "", "lan", "direct" or "relayed"; the other's address as it is seen here.
	std::string Way() const;
	std::string RemoteAddress() const;
	uint64_t Received() const;
	uint64_t SentBytes() const;
	size_t Unsent() const;
	size_t Queued() const;

private:
	struct Core;
	std::shared_ptr<Core> core_;
	std::string reason_;
	friend struct Reaper;
};

// Ends what is still closing, and the threads. Nothing may be begun after it.
void Shutdown();

}  // namespace net_rtc
