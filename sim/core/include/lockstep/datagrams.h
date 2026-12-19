// A lockstep byte stream (what Peer and Sequencer take and give) over a lossy,
// unordered datagram channel (a WebRTC data channel with no retransmits and no
// ordering, or UDP under a session's encryption), in the way of GGPO and
// Glenn Fiedler's "reliable ordered over UDP": the stream is cut into numbered
// chunks, and every datagram carries the other side's acknowledgement and again
// every chunk it has not acknowledged yet (as many as fit). A lost datagram costs
// nothing when the next one comes a tick later: there is no retransmission timer
// to wait for, as there is with a reliable channel (SCTP's is 200 ms and more,
// and everything behind the lost packet waits). The other side hands the stream
// on in order, each byte once.
//
// When more is unacknowledged than fits in one datagram (a returner's catch-up),
// a chunk is sent again only after `resendMsec` (the caller's estimate of the
// round trip), so bulk is paced by the line rather than flooding it.
//
// Game-neutral; no sockets, clocks or threads: the caller passes the time and
// carries the datagrams. Not for content transfer (that stays on the session's
// reliable stream).
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <vector>

#include "lockstep/wire.h"

namespace lockstep {

class DatagramLink {
public:
	static constexpr size_t kMaxDatagram = 1200;   // bytes: under every path's MTU
	static constexpr size_t kChunk = 1024;         // stream bytes in one chunk at most
	static constexpr uint32_t kWindow = 8192;      // chunks the other side may be ahead
	static constexpr uint8_t kMagic = 0x4c;        // 'L'
	static constexpr uint8_t kVersion = 1;

	// Stream bytes to send (from Peer::TakeOutgoing or Sequencer::TakeOutgoing).
	void Write(const uint8_t* data, size_t size);
	void Write(const Bytes& b) { Write(b.data(), b.size()); }
	// The datagrams to send now (at `nowMsec`), at most `budget` bytes of them:
	// every unacknowledged chunk when they all fit in one datagram, else those not
	// sent for `resendMsec`. An acknowledgement alone when nothing waits and the
	// other side's newest has not been acknowledged yet (or `keepAlive`).
	std::vector<Bytes> Datagrams(int64_t nowMsec, int64_t resendMsec, size_t budget = 256 * 1024, bool keepAlive = false);
	// One datagram from the other side. False for one that is malformed (ignored;
	// the link goes on).
	bool Receive(const uint8_t* data, size_t size);
	bool Receive(const Bytes& b) { return Receive(b.data(), b.size()); }
	// The stream bytes that have come, in order, each once.
	Bytes TakeStream();

	size_t UnackedChunks() const { return unacked_.size(); }
	size_t UnackedBytes() const;
	uint64_t SentDatagrams() const { return sentDatagrams_; }
	uint64_t ChunksSentAgain() const { return again_; }
	uint64_t Duplicates() const { return duplicates_; }

private:
	struct Chunk {
		uint32_t seq = 0;
		Bytes bytes;
		int64_t sentAt = -1;
	};
	std::deque<Chunk> unacked_;            // oldest first; seq consecutive
	uint32_t nextSeq_ = 0;                 // of the next chunk written
	Bytes pending_;                        // written, not cut into a chunk yet
	uint32_t expect_ = 0;                  // the next chunk to hand on
	std::map<uint32_t, Bytes> early_;      // came before the ones in front of them
	bool ackOwed_ = false;
	Bytes stream_;
	uint64_t sentDatagrams_ = 0, again_ = 0, duplicates_ = 0;
};

}  // namespace lockstep
