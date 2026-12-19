// BAR native simulation: a spectator's connection to a stock Recoil 2026.06.08
// dedicated server on a private network (cross-play step XP-3; rules in
// sim/net_crossplay/README.md). POSIX sockets; off by default (BARSIM_CROSSPLAY_LAN).
//
// The rules are checked here, in code, before any packet leaves:
//   - the server's address must be a numeric loopback or private address
//     (IsPrivateLanAddress); names are refused, nothing is resolved;
//   - the socket is connected to that one address and port, and the local
//     address the system picked for it must be private too, or nothing is sent;
//   - a connected UDP socket takes datagrams from that peer only.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "lan_spectator.h"
#include "lan_wire.h"

namespace barsim::lan_spectator {

class LanClient {
public:
	struct Options {
		std::string host;            // numeric, private (IsPrivateLanAddress)
		uint16_t port = DEFAULT_PORT;
		ConnectRequest request;      // name, password, platform text
	};
	~LanClient();

	// Opens the socket and starts the connection's thread; false and a reason
	// when an address rule refuses it or the system does.
	bool Start(const Options& options, std::string& error);
	// Sends QUIT (with `reason`), lets the thread flush it, closes the socket.
	void Stop(const std::string& reason);

	// The server's messages, in order; waits up to `timeoutMs` for one when none
	// is there (0: does not wait).
	std::vector<std::vector<uint8_t>> Take(int timeoutMs);
	// A message to the server (a whole Recoil message, as lan_spectator.h makes them)
	void Send(const std::vector<uint8_t>& message);

	bool Lost() const { return lost_.load(); }          // no datagram for the timeout, or the socket failed
	std::string LostReason() const;
	std::string LocalAddress() const { return local_; }
	// counters of the UDP layer (read on any thread)
	struct Stats { uint64_t datagramsIn = 0, datagramsOut = 0, bytesIn = 0, bytesOut = 0, chunksIn = 0, resent = 0, damaged = 0, badMessages = 0; };
	Stats GetStats() const;

	// seconds without a datagram after which the connection counts as lost
	// (Recoil's NetworkTimeout is 120, its first one 30)
	int timeoutSeconds = 60;

private:
	void Run();

	int fd_ = -1;
	std::string local_;
	std::thread thread_;
	std::atomic<bool> stop_{false}, lost_{false};
	mutable std::mutex mutex_;
	std::condition_variable arrived_;
	std::deque<std::vector<uint8_t>> inbox_;
	std::vector<std::vector<uint8_t>> outbox_;
	std::string lostReason_;
	WireConnection wire_;           // used by the thread only
	Stats stats_;
};

}  // namespace barsim::lan_spectator
