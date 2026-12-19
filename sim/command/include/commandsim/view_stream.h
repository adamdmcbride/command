// Command native simulation core (GPL v2 or later).
//
// A match for a machine that does not simulate it: the view of one side (view.h) as
// bytes. The peer that simulates runs one ViewServer for every thin client; the
// client's ViewClient turns the bytes into the same ViewFrame a simulating client
// draws from, and sends its orders back as player actions (net_orders.h) which the
// peer puts into the lockstep input of the client's player.
//
// Over any ordered reliable stream, in the framing of lockstep/wire.h (the bodies
// made here are one message each).
//
// What leaves the server is what the side is entitled to, nothing else: the rows
// come from ViewOfUnit, and a unit has a handle, not its id. A handle is handed out
// when the unit comes into view and never again, so two sightings cannot be linked
// and handles say nothing about units that were not seen. (An order names its
// targets by handle; HandleToUnit is the server's only way back, and answers for
// what that client sees now.)
//
// Bandwidth is bounded: `bytesPerMessage` is never exceeded by what can wait. Both
// ends carry every unit on from the last values sent, in whole numbers and so
// alike; the server sends what has strayed furthest from the truth first, weighed by
// how near the camera it is. Coming into view and going out of it cannot wait.
#pragma once

#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

#include "commandsim/view.h"
#include "lockstep/wire.h"

namespace commandsim {

struct ViewStreamConfig {
	int everyFrames = 3;                // a message each so many frames (3: 10 Hz)
	size_t bytesPerMessage = 4096;      // for what can wait
	int nearError = 8, farError = 32;   // how far (1/8 elmos) a unit may stray near the camera, and elsewhere
	int shotsPerMessage = 96;           // projectiles that may come into view in one message (the rest are not drawn)
};

// One unit as both ends carry it: whole numbers only.
struct ViewCarried {
	int32_t def = -1;
	int16_t team = -1;
	uint8_t sight = 0;
	int frame = 0;                      // of the place below
	int32_t x = 0, y = 0, z = 0;        // 1/8 elmo
	int32_t vx = 0, vz = 0, vy = 0;     // 1/128 elmo a frame
	uint8_t heading = 0, aim = 0;       // 1/256 of a turn
	uint8_t health = 255, build = 255;
	uint16_t flags = 0;

	int32_t At(int32_t p, int32_t v, int f) const { return int32_t(p + (int64_t(v) * (f - frame)) / 16); }
};

struct ViewCarriedShot {
	int32_t weapon = -1;
	int16_t team = -1;
	int frame = 0;
	int32_t x = 0, y = 0, z = 0;        // 1/8 elmo
	int32_t vx = 0, vy = 0, vz = 0;     // 1/128
	int32_t g = 0;                      // 1/4096 elmo a frame a frame
};

class ViewServer {
public:
	void Reset(int allyTeam, const ViewStreamConfig& config);
	void SetFocus(const ViewFocus& focus) { focus_ = focus; }
	// After a step: true and one message body when it is time for one.
	bool Frame(const Sim& sim, lockstep::Bytes& body);
	// The unit a client means by a handle it sees now, or -1.
	int HandleToUnit(uint32_t handle) const;
	size_t Waiting() const { return waiting_; }     // units the last message had no room for

private:
	struct Sent { ViewCarried c; int unit = -1; uint32_t serial = 0; };
	struct SentShot { ViewCarriedShot c; uint32_t handle = 0; uint32_t serial = 0; };
	int allyTeam_ = -1;
	ViewStreamConfig config_;
	ViewFocus focus_;
	uint32_t nextHandle_ = 1, serial_ = 0;
	int lastFrame_ = -1;
	size_t waiting_ = 0;
	std::map<uint32_t, Sent> sent_;                 // by handle
	std::unordered_map<int, uint32_t> handleOf_;    // unit id -> handle
	std::map<int, SentShot> shots_;                 // by projectile id
	std::vector<ViewProjectile> projectiles_;
};

class ViewClient {
public:
	void Reset();
	// Takes one message body. False: malformed, and the stream is over (nothing
	// half applied is ever drawn: the client says so and leaves).
	bool Apply(const uint8_t* data, size_t size);
	// What is to be drawn at `frame` (any frame from the last message's on). Units
	// that went since the last call are in `gone` once.
	void Draw(int frame, ViewFrame& out);
	int Frame() const { return frame_; }
	size_t Units() const { return units_.size(); }
	const std::map<uint32_t, ViewCarried>& Carried() const { return units_; }

private:
	int frame_ = -1;
	bool failed_ = false;
	std::map<uint32_t, ViewCarried> units_;
	std::map<uint32_t, ViewCarriedShot> shots_;
	std::vector<ViewProjectile> beams_;             // of the last message
	std::vector<int32_t> gone_;
};

}  // namespace commandsim
