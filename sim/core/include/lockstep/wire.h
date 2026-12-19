// Lockstep wire format: game-neutral, no simulation headers, no sockets.
//
// The bytes peers of a lockstep match exchange. What an order *means* is the
// game's business: here it is a player number and a run of bytes. Any ordered,
// reliable byte stream can carry it (a TCP connection, a relay, a file).
//
// A message on the stream:
//   u32  length   of what follows (type and body), little-endian
//   u8   type     MsgType
//   ...  body
// All integers are little-endian; a "varint" is LEB128 (7 bits a byte, at most
// 5 bytes for u32, in the shortest form). A body must be exactly as long as its
// fields say: a byte missing or left over makes the message malformed, and one
// malformed message ends the stream (StreamDecoder::failed). Nothing is
// allocated for a length that has not arrived: every count is checked against
// the bytes that are there.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lockstep {

constexpr uint32_t PROTOCOL_MAGIC = 0x4b434f4c;      // "LOCK"
constexpr uint16_t PROTOCOL_VERSION = 3;             // (3: hashes are the state hash's version 2)

// Limits a decoder enforces (and an encoder refuses to exceed).
constexpr size_t MAX_MESSAGE_BYTES = 1u << 20;       // type and body
constexpr size_t MAX_ORDER_BYTES = 1u << 16;         // one order's payload
constexpr size_t MAX_ORDERS_PER_INPUT = 4096;
constexpr size_t MAX_EVENTS_PER_FRAME = 256;
constexpr size_t MAX_PLAYERS = 255;                  // player numbers 0 to 254
constexpr size_t MAX_TEXT_BYTES = 256;
constexpr int32_t MAX_FRAME = 0x3fffffff;
constexpr int MAX_INPUT_DELAY = 120;                 // frames
constexpr int MAX_HASH_EVERY = 120;                  // frames

using Bytes = std::vector<uint8_t>;

// ---- bytes ------------------------------------------------------------------

class ByteWriter {
public:
	Bytes out;
	void U8(uint8_t v) { out.push_back(v); }
	void U16(uint16_t v);
	void U32(uint32_t v);
	void U64(uint64_t v);
	void I32(int32_t v) { U32(uint32_t(v)); }
	void Varint(uint32_t v);
	void F32(float v);                 // the bits
	void Raw(const uint8_t* data, size_t n);
	void Blob(const Bytes& b) { Varint(uint32_t(b.size())); Raw(b.data(), b.size()); }
	void Text(const std::string& s) { Varint(uint32_t(s.size())); Raw(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
};

// Reads never go past the end: a read that would fails, answers zero, and so
// does every read after it (check Ok() once at the end).
class ByteReader {
public:
	ByteReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
	bool Ok() const { return ok_; }
	// everything was read, and nothing failed
	bool Done() const { return ok_ && at_ == size_; }
	size_t Left() const { return ok_ ? size_ - at_ : 0; }
	uint8_t U8();
	uint16_t U16();
	uint32_t U32();
	uint64_t U64();
	int32_t I32() { return int32_t(U32()); }
	uint32_t Varint();
	float F32();                       // the bits, whatever they are: the caller decides what it takes
	bool Blob(Bytes& out, size_t maxBytes);
	bool Text(std::string& out, size_t maxBytes);
	// a count of things of at least `minBytesEach` bytes: fails when it is over
	// `max` or more than can be in what is left
	uint32_t Count(size_t max, size_t minBytesEach);
	void Fail() { ok_ = false; }
private:
	bool Take(size_t n);
	const uint8_t* data_;
	size_t size_;
	size_t at_ = 0;
	bool ok_ = true;
};

// ---- messages ---------------------------------------------------------------

enum class MsgType : uint8_t {
	Hello = 1,      // either way, first: who speaks which protocol about which match
	Welcome = 2,    // sequencer to peer: the match's parameters
	Input = 3,      // peer to sequencer: one player's orders for one frame
	Frame = 4,      // sequencer to peers: everything that happens in one frame
	Hash = 5,       // peer to sequencer: its state after a frame
	Desync = 6,     // sequencer to peers: whose state differed, where first
	Leave = 7,      // peer to sequencer: the player goes
};

struct Hello {
	uint16_t version = PROTOCOL_VERSION;
	uint64_t matchId = 0;       // digest of what the match is set up from (data, map, options, seed)
	uint8_t player = 0;
	int32_t haveFrames = 0;     // a peer that comes (back): frames 0 to haveFrames - 1 it already has
	std::string name;
};

struct Welcome {
	uint64_t matchId = 0;
	uint8_t player = 0;
	uint8_t inputDelay = 0;     // frames between giving an order and its frame
	int32_t nextFrame = 0;      // the first frame the sequencer has not closed yet
	int32_t inputFrom = 0;      // the first frame the player's input is waited for
	bool active = false;        // the player is in the match (one who comes back is not until he has caught up)
	bool clocked = false;       // frames close on the sequencer's clock: late input goes into a later frame (bit 1 of active's byte)
	uint8_t hashEvery = 1;      // hashes of every so many frames are compared
};

struct Input {
	uint8_t player = 0;
	int32_t frame = 0;
	std::vector<Bytes> orders;
};

struct FrameOrder {
	uint8_t player = 0;
	Bytes payload;
};

// InputDelay and HashEvery change how the peers send from this frame on (the
// value is in `reason`, the player is 0); they are no part of the simulation.
enum class FrameEventType : uint8_t { PlayerLeft = 1, PlayerJoined = 2, InputDelay = 3, HashEvery = 4 };
enum class LeaveReason : uint8_t { LostConnection = 0, Left = 1, Kicked = 2, Desynced = 3 };
struct FrameEvent {
	FrameEventType type = FrameEventType::PlayerLeft;
	uint8_t player = 0;
	uint8_t reason = 0;         // LeaveReason for PlayerLeft, the value for InputDelay and HashEvery
};

// Everything outside the simulation that happens in a frame, in the order it is
// to be applied: events, then orders (by player, each player's as given).
struct Frame {
	int32_t frame = 0;
	std::vector<FrameEvent> events;
	std::vector<FrameOrder> orders;
};

struct Hash {
	uint8_t player = 0;
	int32_t frame = 0;
	uint64_t hash = 0;          // the state after that frame was simulated
};

struct Desync {
	int32_t frame = 0;
	uint8_t player = 0;         // whose state was not the others'
	uint64_t expected = 0, got = 0;
};

struct Leave {
	uint8_t player = 0;
	uint8_t reason = 0;
};

struct Message {
	MsgType type = MsgType::Hello;
	Hello hello;
	Welcome welcome;
	Input input;
	Frame frame;
	Hash hash;
	Desync desync;
	Leave leave;
};

// Appends the framed message to `stream`. False (and nothing appended) when the
// message is over a limit.
bool Encode(const Message& m, Bytes& stream);
// The body of one message (without length; `data` starts at the type).
bool DecodeBody(const uint8_t* data, size_t size, Message& out);

// Cuts a stream into messages, however it arrives.
class StreamDecoder {
public:
	enum class Result { Message, NeedMore, Malformed };
	void Push(const uint8_t* data, size_t size);
	void Push(const Bytes& b) { Push(b.data(), b.size()); }
	Result Next(Message& out);
	bool Failed() const { return failed_; }
private:
	Bytes buffer_;
	size_t at_ = 0;
	bool failed_ = false;
};

// The log of a match: closed frames one after the other, each a framed Frame
// message. A joining peer is sent it (or replays it from a file).
bool EncodeFrame(const Frame& f, Bytes& stream);

}  // namespace lockstep
