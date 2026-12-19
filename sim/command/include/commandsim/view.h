// Command native simulation core (GPL v2 or later).
//
// What one side sees of a match, as plain arrays: what a client draws from. Only
// reads the simulation; nothing here is synced state.
//
// ViewBuilder makes a ViewFrame after a step, on whatever thread the step ran on,
// and keeps what it needs to say only what is new: a drawn unit's row is sent when
// it is due (every step near the camera, every second or third further away, see
// ViewFocus) or when something about it changed that has to be seen at once.
// ViewPublisher keeps two frames and hands the finished one over, so whoever draws
// never waits for, or looks into, the one being made.
//
// The same rows come out of a thin client's decoder (view_stream.h): a client draws
// from a ViewFrame whether or not it simulates.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include "commandsim/fmath.h"

namespace commandsim {

class Sim;

enum ViewFlags : uint16_t {
	VIEW_BEING_BUILT = 1, VIEW_DEAD = 2, VIEW_STUNNED = 4, VIEW_NEUTRAL = 8, VIEW_CLOAKED = 16, VIEW_ACTIVATED = 32, VIEW_MOVING = 64,
	VIEW_ON_GROUND = 128, VIEW_CARRIED = 256, VIEW_CRASHING = 512, VIEW_FIRING = 1024, VIEW_OWN = 2048,
};
enum ViewSight : uint8_t { VIEW_LOS = 1, VIEW_RADAR = 2, VIEW_RADAR_TYPED = 3 };

struct ViewUnit {
	int32_t id = -1;              // a thin client's: the server's handle, not the unit's id
	int32_t def = -1;             // -1: an unidentified radar contact
	int16_t team = -1;
	uint8_t sight = VIEW_LOS;
	uint8_t tier = 0;             // 0 near, 1, 2 far
	uint16_t flags = 0;
	int16_t heading = 0;
	int16_t aim = 0;              // where its first weapon points, as a heading
	float x = 0, y = 0, z = 0;
	float vx = 0, vy = 0, vz = 0; // elmos a frame
	float upx = 0, upz = 0;       // its up axis (y is what is left of 1)
	uint16_t health = 0xffff;     // of 65535
	uint16_t build = 0xffff;
};

struct ViewProjectile {
	int32_t id = -1;
	int32_t weapon = -1;          // the engine's weapon definition id; -1: a flying piece
	int16_t team = -1;
	uint8_t beam = 0;             // hitscan: x, y, z to tx, ty, tz, for this frame
	float x = 0, y = 0, z = 0;
	float vx = 0, vy = 0, vz = 0;
	float tx = 0, ty = 0, tz = 0;
	float gravity = 0;
};

// Where the player looks: units within `near` of it are sent every step, within
// `far` every `midEvery`-th, the rest every `farEvery`-th.
struct ViewFocus {
	float x = 0, z = 0;
	float nearRange = 1e9f, farRange = 1e9f;
	int midEvery = 2, farEvery = 3;
};

struct ViewFrame {
	int frame = -1;
	std::vector<ViewUnit> units;             // the rows due this frame, in the simulation's order
	std::vector<uint8_t> look;               // beside `units`: 1 = new, or changed in more than its place
	std::vector<int32_t> gone;               // units no longer seen
	std::vector<ViewProjectile> projectiles; // all that is in flight and seen
	int seen = 0;                            // how many units are seen in all

	void Clear() { units.clear(); look.clear(); gone.clear(); projectiles.clear(); seen = 0; }
};

// A unit's row as `allyTeam` is entitled to it (-1: everything). False: not seen.
bool ViewOfUnit(const Sim& sim, int unitId, int allyTeam, ViewUnit& out);

class ViewBuilder {
public:
	// `allyTeam` -1: everything.
	void Reset(int allyTeam) { allyTeam_ = allyTeam; last_.clear(); serial_ = 0; }
	void SetFocus(const ViewFocus& focus) { focus_ = focus; }
	void Build(const Sim& sim, ViewFrame& out);

private:
	struct Seen { uint32_t serial = 0; ViewUnit row; };
	int allyTeam_ = -1;
	uint32_t serial_ = 0;
	ViewFocus focus_;
	std::vector<Seen> last_;      // by unit id
	std::vector<int32_t> shown_;  // seen in the frame before
	std::vector<int32_t> next_;
};

// Everything in flight `allyTeam` sees (-1: all).
void ViewProjectiles(const Sim& sim, int allyTeam, std::vector<ViewProjectile>& out);

class ViewPublisher {
public:
	ViewBuilder builder;
	// After a step, on its thread. Frames nobody took are kept together: what
	// changed or went is never lost.
	void Publish(const Sim& sim);
	// On the drawing thread, while no Publish runs (the binding settles the step
	// first). Null: nothing new. The frame stays as it is until the next Take.
	const ViewFrame* Take();

private:
	ViewFrame frames_[2];
	ViewFrame merged_;
	int back_ = 0;
	std::atomic<bool> fresh_{false};
};

}  // namespace commandsim
