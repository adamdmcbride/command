// BAR native simulation: Recoil's UDP layer as a client speaks it (cross-play
// step XP-3, sim/net_crossplay/README.md). Re-implemented from the reading of
// Recoil 2026.06.08 (GPL v2 or later): System/Net/UDPConnection.cpp,
// ProtocolDef.cpp, System/CRC.cpp (7-Zip's CRC-32), Net/Protocol/BaseNetProtocol.cpp
// (the message lengths). No Recoil code is copied; this file is GPL v2 or later
// like the rest of the native simulation.
//
// Nothing here opens a socket: WireConnection is fed datagrams and hands out the
// datagrams to send, so tests drive it with a clock of their own.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace barsim::lan_spectator {

// 7-Zip's CRC-32 (polynomial 0xEDB88320, start 0xFFFFFFFF), as CRC::Update; the
// digest is the running value xor 0xFFFFFFFF
uint32_t Crc32Update(uint32_t crc, const void* data, size_t size);

// netcode::Chunk: a numbered piece of the byte stream, 1 to 254 bytes
struct WireChunk {
	int32_t number = 0;
	std::vector<uint8_t> data;
};
// netcode::Packet: one datagram. lastContinuous: every chunk up to it arrived;
// nakType < 0: the -nakType chunks after it are missing; > 0: `naks` holds the
// offsets (from lastContinuous + 1) of the missing ones; checksum: the low byte
// of the CRC-32 of the rest
struct WirePacket {
	int32_t lastContinuous = -1;
	int8_t nakType = 0;
	uint8_t checksum = 0;
	std::vector<uint8_t> naks;
	std::vector<WireChunk> chunks;
};
constexpr size_t WIRE_HEADER = 6;
constexpr size_t WIRE_CHUNK_HEADER = 5;
constexpr size_t WIRE_CHUNK_MAX = 254;
// what we send in one datagram at most (Recoil's MaximumTransmissionUnit is 1400)
constexpr size_t WIRE_MTU = 1400;
constexpr size_t WIRE_DATAGRAM_MAX = 4096;   // udpMaxPacketSize: larger is not read

// Packet(const unsigned char*, unsigned): false below the header's six bytes;
// a chunk that does not fit is dropped with what follows it, as Recoil does
bool ParseWirePacket(const uint8_t* data, size_t size, WirePacket& out);
uint8_t WireChecksum(const WirePacket& packet);
std::vector<uint8_t> SerializeWirePacket(const WirePacket& packet);

// ProtocolDef::PacketLength for the message at `buf`: its length (> 0), 0 when
// more bytes are needed to tell, -1 for a bad length field, -2 for an id Recoil
// does not know. Lengths as BaseNetProtocol.cpp registers them.
int MessageLength(const uint8_t* buf, size_t size);

// The client's half of netcode::UDPConnection: chunks in order, the messages
// they carry cut at Recoil's lengths, acknowledgements, missing-chunk requests
// both ways and resends. One connection, one peer.
class WireConnection {
public:
	using Clock = std::chrono::steady_clock;

	// a datagram from the peer (checked; a damaged one is dropped)
	void Received(const uint8_t* data, size_t size, Clock::time_point now);
	// complete messages in the order they were sent
	std::vector<std::vector<uint8_t>> TakeMessages();
	// a message to send (a whole Recoil message; split into chunks as needed)
	void Send(const std::vector<uint8_t>& message);
	// the datagrams to put on the wire now; `force`: at least one (an ack)
	void Poll(Clock::time_point now, std::vector<std::vector<uint8_t>>& out, bool force = false);

	// statistics
	uint64_t ChunksIn() const { return uint64_t(lastInOrder_ + 1); }
	uint64_t Resent() const { return resent_; }
	uint64_t Damaged() const { return damaged_; }
	uint64_t BadMessages() const { return badMessages_; }
	uint64_t Duplicates() const { return duplicates_; }
	size_t Unacked() const { return unacked_.size(); }
	Clock::time_point LastReceived() const { return lastReceived_; }
	bool HasReceived() const { return received_; }

private:
	struct Out { WireChunk chunk; Clock::time_point sent; bool due = true; };
	void Deliver(const std::vector<uint8_t>& data);
	void Nak(Clock::time_point now, WirePacket& p);

	int32_t lastInOrder_ = -1;
	std::map<int32_t, std::vector<uint8_t>> waiting_;
	std::vector<uint8_t> fragment_;
	std::vector<std::vector<uint8_t>> messages_;

	std::deque<std::vector<uint8_t>> outgoing_;
	int32_t nextChunk_ = 0;
	std::deque<Out> unacked_;
	Clock::time_point lastSent_{}, lastNak_{}, lastReceived_{};
	bool received_ = false, ackDue_ = true;

	uint64_t resent_ = 0, damaged_ = 0, badMessages_ = 0, duplicates_ = 0;
};

}  // namespace barsim::lan_spectator
