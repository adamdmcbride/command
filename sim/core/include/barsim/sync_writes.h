// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The sequence of writes Recoil's CSyncChecker hashes (System/Sync/): every
// assignment to a SyncedPrimitive, the animation record of each frame and the
// path layers' checksum, in Recoil's order. Compiled in with BARSIM_SYNC_WRITES
// only; without it every SYNC_* below is nothing, not even an evaluated argument.
//
// A site logs where Recoil assigns, what Recoil assigns, also when the value does
// not change. Nothing here may change what the simulation computes: the sink only
// reads. Where workers share units out, the logged build runs the loop on one
// thread in Recoil's order (SYNC_WRITES_ON).
//
// The chain itself (Checksum, below) is plain code that is always there and tested:
// XXH3 of the bytes seeded with the running checksum, cut to 32 bits. Only the
// lengths Recoil hashes are implemented: 1 to 3, 4 to 8 and 17 to 32 bytes.
#pragma once
#include <cstdint>

#include "barsim/fmath.h"

namespace barsim::sync_writes {

// spring::LiteHash(p, size, seed); size is 1..8 or 17..32
uint32_t LiteHash(const void* p, uint32_t size, uint32_t seed);
// CSyncChecker::Sync(uint32_t) and Sync(const void*, unsigned)
uint32_t ChainValue(uint32_t checksum, uint32_t value);
inline uint32_t ChainBytes(uint32_t checksum, const void* p, uint32_t size) { return LiteHash(p, size, checksum); }
// CSyncChecker::NewFrame; after the answer of every frame with (frame & 4095) == 0
constexpr uint32_t CHECKSUM_START = 0xfade1eafu;
constexpr int CHECKSUM_RESET_FRAMES = 4096;

// CUnitScript::AnimInfo as its bytes are hashed: two flags, then two bytes of
// padding, which value-initialisation clears
struct AnimRecord {
	int32_t animType, axis, piece;
	float speed, dest, accel;
	uint8_t done, hasWaiting, padding[2];
};
static_assert(sizeof(AnimRecord) == 28);

#ifdef BARSIM_SYNC_WRITES
// one sink for the process: a log is made by one match at a time
struct Record { uint32_t kind, value, checksum, frame; uint32_t object, site, spare[2]; };
enum : uint32_t { KIND_VALUE = 0x100, KIND_NEW_FRAME = 0x200, KIND_SIM_FRAME = 0x300 };
bool Open(const char* path);
void Close();
// a new match in the same process (the runner inside the Godot binding): the
// chain from its start
void Reset();
void Float(float v, int object, int site);
void Short(int16_t v, int object, int site);
void Value(uint32_t v, int object, int site);
void SimFrame(int frame);          // CGame::SimFrame begins
void FrameDone(int frame);         // after the frame's answer
uint32_t Checksum();
// the answer a Recoil client sends for the last frame done (NETMSG_SYNCRESPONSE:
// the running checksum before a frame divisible by 4,096 starts it again), and
// that frame (-1: none yet)
uint32_t Answer();
int AnswerFrame();
// what is worked out early or twice here is not written down there
struct Mute { Mute(); ~Mute(); };
inline void F3(const Vec3& v, int object, int site) { Float(v.x, object, site); Float(v.y, object, site); Float(v.z, object, site); }
#define SYNC_WRITES_ON 1
#define SYNC_FLOAT(v, object) ::barsim::sync_writes::Float((v), (object), __LINE__)
#define SYNC_F3(v, object) ::barsim::sync_writes::F3((v), (object), __LINE__)
#define SYNC_SHORT(v, object) ::barsim::sync_writes::Short(int16_t(v), (object), __LINE__)
#define SYNC_VALUE(v, object) ::barsim::sync_writes::Value((v), (object), __LINE__)
#define SYNC_DIRS(o, object) (SYNC_F3((o).frontdir, object), SYNC_F3((o).rightdir, object), SYNC_F3((o).updir, object))
#define SYNC_ONLY(...) __VA_ARGS__
// SyncedFloat3::Normalize writes only what has a length
#define SYNC_NORMALIZE(v, object) do { if ((v).SqLength() > 1e-12f) SYNC_F3((v).Normalized(), object); } while (0)
// CSolidObject::SetDirVectors: the matrix' columns, component by component
#define SYNC_DIR_MATRIX(o, object) do { \
	SYNC_FLOAT((o).rightdir.x, object); SYNC_FLOAT((o).updir.x, object); SYNC_FLOAT((o).frontdir.x, object); \
	SYNC_FLOAT((o).rightdir.y, object); SYNC_FLOAT((o).updir.y, object); SYNC_FLOAT((o).frontdir.y, object); \
	SYNC_FLOAT((o).rightdir.z, object); SYNC_FLOAT((o).updir.z, object); SYNC_FLOAT((o).frontdir.z, object); } while (0)
// CSolidObject's constructor: heading, buildFacing, the three axes, then relMidPos,
// relAimPos, midPos and aimPos, all of them zero
void SolidObject(int object, int site);
// what a feature is called in a log (units go by their id)
constexpr int FEATURE_OBJECT = 1000000;
#define SYNC_FEATURE(f) (::barsim::sync_writes::FEATURE_OBJECT + (f).id)
#else
#define SYNC_WRITES_ON 0
#define SYNC_FLOAT(v, object) ((void)0)
#define SYNC_F3(v, object) ((void)0)
#define SYNC_SHORT(v, object) ((void)0)
#define SYNC_VALUE(v, object) ((void)0)
#define SYNC_DIRS(o, object) ((void)0)
#define SYNC_ONLY(...)
#define SYNC_NORMALIZE(v, object) ((void)0)
#define SYNC_DIR_MATRIX(o, object) ((void)0)
#endif

}  // namespace barsim::sync_writes
