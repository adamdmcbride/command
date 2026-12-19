// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The simulation itself: units, orders, and one fixed 30 Hz step. It has no
// Godot or Recoil dependency and no hidden state: the same inputs always give
// the same StateHash() on every frame.
//
// What is in: ground movement (move, stop, queued moves, pathing over terrain
// and around structures, steering around and colliding with other units, map
// features that block or get crushed), unit scripts (COB), the economy (team
// resources, extractors, wind and tidal), construction by mobile builders
// (build, repair, reclaim, guard, yardmaps, levelling) and factories
// (production queues, repeat, rally orders), and Recoil's synced random
// stream with everything that draws from it while nothing fights (units carry
// their weapons, which only keep their error vectors), and damage: explosions,
// armor classes, impulse and skidding, death with its explosion and wreck,
// self-destruct, craters, the pieces a dying unit throws. No firing, weapon
// projectiles, line of sight, aircraft or AI yet. See sim/README.md for the gaps.
#pragma once

#include <bit>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "barsim/air_move.h"
#include "barsim/transport.h"
#include "barsim/build.h"
#include "barsim/combat.h"
#include "barsim/defs.h"
#include "barsim/fmath.h"
#include "barsim/los_handler.h"
#include "barsim/map.h"
#include "barsim/path.h"
#include "barsim/qtpfs_manager.h"
#include "barsim/systems.h"
#include "barsim/qtpfs_nodes.h"
#include "barsim/smooth_height_mesh.h"
#include "barsim/sync_writes.h"
#include "barsim/synced_rng.h"
#include "barsim/team.h"
#include "barsim/unit_script.h"
#include "barsim/weapon.h"
#include "barsim/worker_pool.h"

namespace barsim {

// Engine command ids and option bits (the values BAR's Lua and UI use).
constexpr int CMD_STOP = 0;
constexpr int CMD_INSERT = 1;
constexpr int CMD_REMOVE = 2;
constexpr int CMD_WAIT = 5;
constexpr int CMD_MOVE = 10;
constexpr int CMD_PATROL = 15;
constexpr int CMD_FIGHT = 16;
constexpr int CMD_ATTACK = 20;
constexpr int CMD_GUARD = 25;           // params[0]: unit id
constexpr int CMD_REPAIR = 40;           // params[0]: unit id; or x, y, z, radius (area); internal: unit id, x, y, z, radius
constexpr int CMD_FIRE_STATE = 45;
constexpr int CMD_MOVE_STATE = 50;
constexpr int CMD_SELFD = 65;          // params[0]: unit id (a nanoframe: help build it)
constexpr int CMD_ONOFF = 85;           // params[0]: 1 = activate, 0 = deactivate; applied at once, never queued
constexpr int CMD_RECLAIM = 90;         // params[0]: unit id, or feature id + RECOIL_MAX_UNITS; or x, y, z, radius (area)
constexpr int CMD_STOCKPILE = 100;      // no params; adds one missile to the stockpile queue: OPT_SHIFT x5, OPT_CONTROL x20 (both: x100), OPT_RIGHT takes that many off. Applied at once, never queued
constexpr int CMD_MANUALFIRE = 105;     // (the D-gun) params as CMD_ATTACK
constexpr int CMD_LOAD_UNITS = 75;
constexpr int CMD_LOAD_ONTO = 76;
constexpr int CMD_UNLOAD_UNITS = 80;
constexpr int CMD_UNLOAD_UNIT = 81;
constexpr int CMD_AUTOREPAIRLEVEL = 135;  // aircraft: accepted, without effect in this engine
constexpr int CMD_IDLEMODE = 145;          // aircraft: params[0] 1 = land when idle, 0 = keep flying; applied at once, never queued
constexpr int CMD_AREA_ATTACK = 21;
constexpr int CMD_RESTORE = 110;
constexpr int CMD_REPEAT = 115;         // params[0]: 1 = on, 0 = off; a state, never queued
constexpr int CMD_RESURRECT = 125;
constexpr int CMD_CAPTURE = 130;
// Direct control (Recoil's FPS mode, NETMSG_DIRECT_CONTROL and NETMSG_DC_UPDATE), as
// orders to the unit so that they go the way of every other order (the match record,
// replays, the network, the team's rights): take it (no params), the player's state
// (params: key bits, heading, pitch, both 16-bit angles), let it go (no params).
// Command's own ids, outside BAR's; never queued, never seen by Lua (direct_control.cpp).
constexpr int CMD_DIRECT_CONTROL = 38610;
constexpr int CMD_DIRECT_STATE = 38611;
constexpr int CMD_DIRECT_RELEASE = 38612;
// Command's own rule, not Recoil's (owner, 2026-11-28): a ground unit without a
// reverse gear (BAR's tanks: rSpeed 0) backs up at this share of its top speed while
// a player drives it, as in a shooter. Nothing changes for a unit nobody drives.
constexpr float DIRECT_REVERSE_SHARE = 0.5f;
// More of Command's own rules for a driven unit (owner, 2026-11-28, "do all of them"),
// from other games (docs/FIRST_PERSON_MODE.md): a hovercraft keeps this share of its
// new heading's speed each frame and drifts on the rest (Hovertank 3D); a ship turns
// in proportion to its speed, never below this share (Danger from the Deep); a plane
// in mouse flight climbs or dives by its view's pitch up to this many elmos, between
// these shares of its cruise height, at these throttles (MouseFlight).
constexpr float DIRECT_HOVER_GRIP = 0.12f;
constexpr float DIRECT_SHIP_MIN_TURN = 0.25f;
constexpr float DIRECT_FLIGHT_CLIMB = 400.0f;
constexpr float DIRECT_FLIGHT_LOWEST = 0.4f, DIRECT_FLIGHT_HIGHEST = 1.2f;
constexpr float DIRECT_FLIGHT_THROTTLE = 1.0f, DIRECT_FLIGHT_SLOW = 0.4f;
// Zero-K's jump jets (LuaRules/Gadgets/unit_jumpjets.lua, GPL-2+), as Command's rule
// for a driven walker (owner, 2026-11-28, "all four"): Space leaps this far along the
// way it walks (the view's heading when it stands), this high at the top of the arc,
// at this speed along the arc (elmos a frame), then waits this many frames.
constexpr float DIRECT_JUMP_RANGE = 180.0f, DIRECT_JUMP_HEIGHT = 70.0f, DIRECT_JUMP_SPEED = 6.0f;
constexpr int DIRECT_JUMP_RELOAD = 300;
// Command's own (owner, 2026-11-28: "give them more shield ... so you dont die so
// quickly in the unit"): a driven unit takes this share of the damage it is dealt and
// mends this share of its health a second; a driven walker sprints (key SPRINT) this
// much faster for this many frames, then waits.
constexpr float DIRECT_DAMAGE_TAKEN = 0.4f;
constexpr float DIRECT_REPAIR_SHARE = 0.01f;
constexpr float DIRECT_SPRINT_SPEED = 1.6f;
constexpr int DIRECT_SPRINT_FRAMES = 90, DIRECT_SPRINT_RELOAD = 300;
// A build order is the negative unit definition id: params x, y, z, facing.
// Move states (CMD_MOVE_STATE) and fire states (CMD_FIRE_STATE), Command.h.
constexpr int MOVESTATE_NONE = -1;
constexpr int MOVESTATE_HOLDPOS = 0;
constexpr int MOVESTATE_MANEUVER = 1;
constexpr int MOVESTATE_ROAM = 2;
constexpr int FIRESTATE_NONE = -1;
constexpr int FIRESTATE_HOLDFIRE = 0;
constexpr int FIRESTATE_RETURNFIRE = 1;
constexpr int FIRESTATE_FIREATWILL = 2;
constexpr int FIRESTATE_FIREATNEUTRAL = 3;
constexpr uint8_t OPT_META = 4;
constexpr uint8_t OPT_INTERNAL = 8;     // INTERNAL_ORDER: made by the order logic itself
constexpr uint8_t OPT_RIGHT = 16;       // RIGHT_MOUSE_KEY: a factory build order with it takes entries off the queue
constexpr uint8_t OPT_SHIFT = 32;       // append to the queue instead of replacing it
constexpr uint8_t OPT_CONTROL = 64;
constexpr uint8_t OPT_ALT = 128;

constexpr int UNIT_SLOWUPDATE_RATE = 15;
constexpr int MAX_UNITS = 32768;        // ids stay within what the client accepts

struct Command {
	// (Recoil keeps 8 parameters inline and pools longer lists; a CMD_INSERT
	// that wraps a six-parameter order has nine)
	static constexpr int MAX_PARAMS = 12;

	int id = CMD_STOP;
	uint8_t options = 0;
	int numParams = 0;
	float params[MAX_PARAMS] = {};
	int timeOut = 0x7fffffff;           // frame after which the order is dropped (bugger-off moves)
	uint32_t tag = 0;                   // unique within the queue it is in (CCommandQueue); 0 = not queued

	static Command Move(float x, float y, float z, uint8_t options = 0);
	static Command Stop();
	static Command OnOff(bool on);
	// Build `unitDefId` at a position; facing 0..3 (south, east, north, west).
	static Command Build(int unitDefId, float x, float y, float z, int facing = 0, uint8_t options = 0);
	static Command Repair(int unitId, uint8_t options = 0);
	static Command ReclaimUnit(int unitId, uint8_t options = 0);
	static Command ReclaimFeature(int featureId, uint8_t options = 0);
	static Command Guard(int unitId, uint8_t options = 0);
	// A factory's build order: no position. Options: OPT_SHIFT x5, OPT_CONTROL
	// x20 (both: x100), OPT_RIGHT takes that many off again, OPT_ALT puts the
	// new entries at the front of the queue.
	static Command Produce(int unitDefId, uint8_t options = 0);
	static Command Repeat(bool on);
	static Command Wait(uint8_t options = 0);
	// Area forms (CMDTYPE_ICON_UNIT_OR_AREA): position and radius. Options
	// change what is picked: for reclaim OPT_META also units, OPT_META |
	// OPT_CONTROL enemy units only, OPT_CONTROL features that are not
	// auto-reclaimable and metal first; for repair OPT_META finished units
	// only; OPT_ALT keeps the order when nothing is left to do.
	static Command AreaReclaim(float x, float y, float z, float radius, uint8_t options = 0);
	static Command AreaRepair(float x, float y, float z, float radius, uint8_t options = 0);
	static Command Patrol(float x, float y, float z, uint8_t options = 0);
	static Command Fight(float x, float y, float z, uint8_t options = 0);
	static Command MoveState(int state);
	static Command FireState(int state);
	// CMD_INSERT: puts `cmd` into the queue at index `pos` (OPT_ALT is set;
	// negative counts from the end, -1 = at the end).
	static Command InsertAt(int pos, const Command& cmd);
	// CMD_INSERT before the queued order with that tag (OPT_RIGHT: after it).
	static Command InsertAtTag(uint32_t tag, const Command& cmd, bool after = false);
	// CMD_REMOVE: every queued order with that tag, or (byId, OPT_ALT) that id.
	static Command Remove(int tagOrId, bool byId = false);
	bool PushParam(float v) { if (numParams >= MAX_PARAMS) return false; params[numParams++] = v; return true; }
	Vec3 Pos() const { return {params[0], params[1], params[2]}; }
	// Command::GetPos(idx): the position that starts at parameter idx
	Vec3 PosAt(int idx) const { return {params[idx], params[idx + 1], params[idx + 2]}; }
	bool IsInternalOrder() const { return (options & OPT_INTERNAL) != 0; }
	// Command::IsObjectCommand: the order names a unit or feature in
	// params[cpos]
	bool IsObjectCommand() const { int cpos; return IsObjectCommand(cpos); }
	bool IsObjectCommand(int& cpos) const;
	bool IsAreaCommand() const;
	bool IsMoveCommand() const;
	bool IsAttackCommand() const { return id == CMD_ATTACK || id == CMD_FIGHT; }
};

// CCommandQueue: a deque of orders that gives every order it takes in a tag,
// unique within the queue (CMD_INSERT and CMD_REMOVE name orders by tag).
struct CommandQueue : std::deque<Command> {
	static constexpr int maxTagValue = (1 << 24);   // limit to a float's integer range
	int tagCounter = 0;

	int GetNextTag() {
		tagCounter++;
		if (tagCounter >= maxTagValue) tagCounter = 1;
		return tagCounter;
	}
	void push_back(const Command& cmd) { std::deque<Command>::push_back(cmd); back().tag = uint32_t(GetNextTag()); }
	void push_front(const Command& cmd) { std::deque<Command>::push_front(cmd); front().tag = uint32_t(GetNextTag()); }
	iterator insert(const_iterator pos, const Command& cmd) {
		Command tmp = cmd;
		tmp.tag = uint32_t(GetNextTag());
		return std::deque<Command>::insert(pos, tmp);
	}
};

enum class MoveProgress : uint8_t { Done, Active, Failed };

// CFactory and CFactoryCAI (factory.cpp, factory_cai.cpp). The production
// queue itself is the unit's order queue (Unit::queue): one entry per unit to
// build; a removed entry is a CMD_STOP until it reaches the front.
struct FactoryState {
	float buildSpeed = 0.0f;            // build power per frame
	// where the factory tells units to get out of the way (CGameHelper::BuggerOff)
	float boOffset = 0.0f;
	float boRadius = 0.0f;
	int boRelHeading = 0;
	bool boSherical = true;
	bool boForced = true;
	bool boPerform = true;

	int curBuild = -1;                  // the unit under construction, or -1
	int curBuildDefId = 0;              // accepted from the queue and not started yet (0 = none)
	int lastBuildUpdateFrame = -1;
	Command finishedBuildCommand;       // the queue entry curBuildDefId / curBuild came from

	// CFactoryCAI
	CommandQueue newUnitCommands;               // orders every finished unit is given (rally point)
	std::map<int, int> buildOptions;            // build order id (-unitDefId) -> number queued

	// NOT RECOIL: stand-in for a factory whose script BAR takes from a .lua
	// file while the sim runs its .cob twin (ScriptLibrary::LuaShadow). The
	// two scripts take different times to open, so the build stance of such a
	// factory is not the .cob script's but this model of the Lua script's.
	// See UnitDef::scriptedFactory.
	int luaOpenFrames = 0;              // frames from Activate to INBUILDSTANCE in the Lua script; 0 = no stand-in
	bool luaInBuildStance = false;      // the Lua script's INBUILDSTANCE
	int luaStanceFrame = -1;            // frame its open() sets INBUILDSTANCE; -1 = not opening
	int luaCloseFrame = -1;             // frame its close() clears it (Deactivate's Sleep(5000) later); -1 = not closing
	// corlab.lua waits for its doors and cranes: the two moves it waits on,
	// as the engine animates them (piece position on its axis, the piece's
	// own offset included; one step per script tick)
	struct LuaMove { float cur = 0.0f, dest = 0.0f, speed = 0.0f; bool moving = false; };
	LuaMove luaDoor, luaCrane;
	bool luaWaitsOnMoves = false;       // the script's open() and close() wait for moves (corlab), not only sleep (coralab)
	bool luaMovesAtRest = false;        // luaDoor and luaCrane have been put at their pieces' rest positions
	uint8_t luaOpenWait = 0;            // open(): 0 = not waiting, 1 = for the doors, 2 = for the cranes
	uint8_t luaCloseWait = 0;           // close(): 0 = not waiting, 1 = for the cranes, 2 = for the doors
	uint8_t luaCraneThread = 0;         // MoveCrane1 while building: 0 = not running, 1 = waits on the way to 40, 2 = on the way to 2
};

// Per-unit ground movement state (Recoil's CGroundMoveType).
struct GroundMover {
	// fixed for the unit's lifetime
	float maxSpeed = 0.0f;              // elmos per frame
	float maxReverseSpeed = 0.0f;
	float maxWantedSpeed = 0.0f;
	float turnRate = 1.0f;              // heading units per frame
	float turnAccel = 0.0f;
	float accRate = 0.01f;
	float decRate = 0.01f;
	float ownerRadius = 0.0f;
	float maxSpeedDef = 0.0f;           // the definition's top speed, elmos per frame
	bool canReverse = false;
	bool pushResistant = false;         // cannot be pushed; blocks like a structure when stopped

	// goal and path
	Vec3 goalPos;
	float goalRadius = 0.0f;
	float extraRadius = 0.0f;
	// Path ids handed out by the path manager (0 = none): the path being
	// followed, a replacement that was requested while moving and is adopted
	// once its first real waypoint exists, and the replaced one waiting to
	// be deleted.
	uint32_t pathID = 0;
	uint32_t nextPathId = 0;
	uint32_t deletePathId = 0;
	bool useRawMovement = false;        // only Lua raw moves set it in Recoil; always false here
	// The synced waypoints and this frame's working copy of them (Recoil
	// updates the copy in its threaded phase and syncs afterwards). The height
	// is a marker, as in Recoil: -1 = temporary waypoint handed out while the
	// path is still being searched for, -2 = a collision asked to skip it.
	Vec3 currWayPoint, nextWayPoint;
	Vec3 earlyCurrWayPoint, earlyNextWayPoint;
	// Both start as the zero vector, as in Recoil. A unit's very first move
	// therefore steers toward heading -16384 (what a zero vector converts to)
	// for one frame before the real waypoint direction takes over. Checked
	// against a Recoil trace; keep it.
	Vec3 waypointDir;
	Vec3 flatFrontDir{0.0f, 0.0f, 1.0f};
	Vec3 lastAvoidanceDir;
	float currWayPointDist = 0.0f;
	float prevWayPointDist = 0.0f;
	int limitSpeedForTurning = 0;       // waypoints left to take slowly after hitting a structure

	// motion
	float currentSpeed = 0.0f;
	float wantedSpeed = 0.0f;
	float deltaSpeed = 0.0f;
	// UPSTREAM-SYNC a88e26087 (2026.09.03): the last groundSpeedMod of ChangeSpeed (type map x
	// slope/depth); the drag decay holds the top speed times it (hashed from 2026.09.03)
	float terrainSpeedMod = 1.0f;
	float turnSpeed = 0.0f;
	float oldSpeed = 0.0f;
	float newSpeed = 0.0f;
	int16_t wantedHeading = 0;
	Vec3 resultantForces;
	Vec3 forceFromMovingCollidees;
	Vec3 forceFromStaticCollidees;
	bool avoidingUnits = false;
	bool forceStaticObjectCheck = true; // test once whether the unit stands inside something
	bool pushResistanceBlockActive = false;
	bool reversing = false;
	bool atGoal = true;
	bool atEndOfPath = true;
	bool lastWaypoint = false;
	bool pathingArrived = false;
	bool pathingFailed = false;
	bool positionStuck = false;
	bool headingEvent = false;          // a new wanted heading is pending
	// KeepPointingTo: a stopped unit turns its first weapon's arc onto this
	// point (ChangeMainHeadingEvent, CGroundMoveType::SetMainHeading)
	Vec3 mainHeadingPos;
	bool useMainHeading = false;
	bool mainHeadingEvent = false;
	int16_t headingEventTarget = 0;
	uint8_t setHeading = 0;             // 0 none, 1 move, 2 stop, 3 stunned
	MoveProgress progress = MoveProgress::Done;

	// stuck detection and re-pathing
	Vec3 oldPos;
	bool idling = false;
	int numIdlingUpdates = 0;
	int numIdlingSlowUpdates = 0;
	bool wantRepath = false;
	int wantRepathFrame = 0;
	int lastRepathFrame = 0;
	float bestLastWaypointDist = 0.0f;
	float bestReattemptedLastWaypointDist = 0.0f;
	float cancelDistanceSq = 1024.0f;   // when a queued move counts as reached
};

// (what the queries over a quad's units look at is kept together at the front,
// on one cache line)
// FPSUnitController of the player who controls the unit directly (direct_control.cpp)
// A driven walker's leap (DIRECT_JUMP_*): Zero-K's parabola from `start` by `vector`,
// `progress` 0..1 by `step` a frame, under Spring.MoveCtrl meanwhile. It lands even
// if the player lets go; `readyFrame` is kept across letting go.
struct DirectJump {
	bool active = false;
	bool landing = false;               // at the end of the arc; let go of MoveCtrl next frame
	float progress = 0.0f, step = 0.0f;
	Vec3 start, vector;
	int readyFrame = 0;
	int sprintUntil = 0, sprintReady = 0;   // (the sprint's, kept the same way)
};

struct DirectControl {
	static constexpr uint8_t FORWARD = 1, BACK = 2, LEFT = 4, RIGHT = 8, MOUSE1 = 16, MOUSE2 = 32;
	// Command's own: a plane flies toward the view (mouse flight) instead of Recoil's keys;
	// a walker jumps (DIRECT_JUMP_*)
	static constexpr uint8_t MOUSE_FLIGHT = 64, JUMP = 128;
	bool active = false;
	int player = -1;                    // who took it (Sim::SetActingPlayer); only they steer it
	uint8_t keys = 0;
	int16_t heading = 0, pitch = 0;
	Vec3 viewDir{0.0f, 0.0f, 1.0f};     // GetVectorFromHAndPExact(heading, pitch); FwdVector until told
	bool addedReverse = false;          // Command's reverse gear (DIRECT_REVERSE_SHARE), taken off when let go
	DirectJump jump;
	// the state's fourth number: which weapons fire (bits 0-7; none: all, Recoil's way)
	// and a walker's sprint (bit 8)
	static constexpr int SPRINT = 256;
	uint8_t weaponMask = 0;
	bool sprint = false;
	bool Has(uint8_t key) const { return (keys & key) != 0; }
};

struct alignas(64) Unit {
	int id = -1;
	int team = 0;
	int allyTeam = 0;
	// What a line of fire has to pass within of `pos` to touch the unit's hit
	// volume (ray_cull.h: UnitRayBounds), worked out when first asked for;
	// negative: not known. Derived, not synced state.
	mutable float rayReach = -1.0f;
	mutable float raySlack = 0.0f;
	mutable bool rayTree = false;       // ... and whether that volume is the pieces'
	uint32_t queryStamp = 0;            // scratch for grid queries, not synced state
	float radius = 0.0f;                // model radius
	Vec3 pos;
	const UnitDef* def = nullptr;
	const MoveDef* moveDef = nullptr;   // null for structures
	uint8_t quadCount = 0;              // how many cells of the quad field it stands in (quads.size(), at most 255)
	uint8_t quadAlly = 0;               // what it is counted as there (Sim::QuadAdd)

	Vec3 speed;                         // elmos per frame
	float speedLen = 0.0f;
	int16_t heading = 0;
	Vec3 frontdir{0.0f, 0.0f, 1.0f};
	Vec3 rightdir{-1.0f, 0.0f, 0.0f};
	Vec3 updir{0.0f, 1.0f, 0.0f};

	float mass = 0.0f;
	bool moving = false;                // Recoil's "is moving" state bit: speed along the front above 0.01
	bool blockedUnderWater = false;     // what it was marked as (PathFinder::BlockSquares)
	bool blocksAsStructure = false;     // currently marked on the structure blocking grid
	int blockSx = 0, blockSz = 0;       // top-left square of that mark
	// Footprint in squares, turned by the build facing (CUnit::xsize, zsize),
	// and which yardmap states of it are on the blocking grid right now
	// (CGroundBlockingObjectMap; yardmap.cpp). Without a yardmap all of it.
	int xsize = 0, zsize = 0;
	int buildFacing = 0;                // 0 south, 1 east, 2 north, 3 west
	uint8_t blockMask = YARDMAP_BLOCKED;
	bool yardOpen = false;
	bool immobile = false;

	// (what every phase of a frame looks at in every unit, together: what it is
	// doing, then its mover, then where it is for a shot. What few units use or few
	// phases read comes after.)
	float health = 0.0f;
	float maxHealth = 0.0f;
	float buildProgress = 1.0f;
	bool beingBuilt = false;
	bool isDead = false;                // killed; stays in the world until it is deleted
	bool stunned = false;
	bool activated = false;             // on: pays upkeep, extracts, generates
	bool isAir = false;                 // UnitDef::IsAirUnit: has an AAirMoveType
	bool crashing = false;              // PSTATE_BIT_CRASHING
	bool onTempHoldFire = false;        // landed aircraft do not fire
	bool useAirLos = false;             // seen through air LOS, not LOS
	bool solidObjects = true;           // CSTATE_BIT_SOLIDOBJECTS: whether it goes on the blocking map and meets units at all
	bool groundBlocking = false;
	bool onGround = true;
	bool inWater = false;
	bool inAir = false;
	bool underWater = false;
	std::vector<Weapon> weapons;
	std::vector<int> quads;
	Vec3 oldCollisionUpdatePos;
	// Spring.MoveCtrl.Enable (CUnit::EnableScriptMoveType): the unit's own mover
	// is set aside and a script moves it (script_move.cpp)
	bool scriptMoveCtrl = false;
	// being carried and carrying (barsim/transport.h, transport.cpp)
	TransportState tr;
	// the mover: a ground unit's, and AMoveType's own members of an aircraft's
	// (goalPos, oldPos, maxSpeed, maxWantedSpeed, progress)
	GroundMover mover;
	// damage, death and being thrown about (barsim/combat.h)
	UnitCombatState cs;
	UnitWeaponState ws;                 // CUnit::curTarget and the rest it keeps for its weapons (barsim/weapon.h)
	// sensors, what each ally team knows of the unit, cloak (barsim/los_handler.h)
	UnitLosState los;

	// spatial grid membership (Recoil's quad field); see collisions.cpp

	float captureProgress = 0.0f;

	// construction (builder.cpp, builder_cai.cpp)
	float buildeeRadius = 0.0f;         // what builders add to their build distance
	int lastNanoAdd = 0;                // frame build power last reached it; decay counts from here
	float terraformLeft = 0.0f;
	bool groundLevelled = true;
	int soloBuilder = -1;               // the only unit allowed to build it, or -1
	float repairAmount = 0.0f;
	// CSolidObject::Block for a mobile unit: where it stands on the blocking
	// map. Recoil refreshes that only on the unit's slow update (and before a
	// build test near it), so it lags behind the unit (factory.cpp).
	Vec3 groundBlockPos;
	int groundBlockSx = 0, groundBlockSz = 0;
	Vec3 oldSlowUpdatePos;
	int mapSquare = 0;
	bool blockOnFinished = false;       // SetFactoryUnblocking: back on the blocking map when finished
	// CSolidObject's physical state bits, as of the unit's last Update
	// (UpdatePhysicalState): a unit a factory holds on its pad above the
	// ground is "in air" and neither accelerates nor turns on the frame
	// after it is finished.
	CommandAIState cai;

	// economy (economy.cpp, extractor.cpp)
	// CUnit::moveState / fireState (CMD_MOVE_STATE, CMD_FIRE_STATE). A builder
	// reads its move state: how far it strays for a FIGHT or PATROL order and
	// whom it helps.
	int moveState = MOVESTATE_MANEUVER;
	int fireState = FIRESTATE_FIREATWILL;

	bool deathScriptFinished = false;   // ready to be deleted at the next frame's unit update
	UnitEconomy eco;

	// CUnit::UpdatePosErrorParams (synced_rng.cpp): the error an enemy's radar
	// sees the unit with; its direction is drawn from the synced stream
	Vec3 posErrorVector;
	Vec3 posErrorDelta;
	int nextPosErrorUpdate = 1;
	// NanoPieceCache (CBuilder, CFactory): the pieces the script has named as
	// nano pieces so far; one is drawn for every frame build power is applied
	std::vector<int> nanoPieces;
	int lastNanoPieceCnt = 0;
	// NanoPieceCache::curBuildPowerMask as of buildPowerFrame (lane L:
	// Spring.GetUnitCurrentBuildPower); not synced state of its own: it
	// follows from when build power was applied
	uint32_t buildPowerMask = 0;
	int buildPowerFrame = 0;
	// PSTATE_BIT_UNDERGROUND as of the last UpdatePhysicalState (Lua reads it; nothing else does)
	bool underGround = false;

	// combat (weapon.cpp): the unit's weapons, in mount order. Nothing can
	// stun a unit or give it experience yet; a host replaying a recording
	// sets `stunned` through Sim::SetUnitStunned (BAR paralyses a commander
	// for its first seconds).
	float paralyzeDamage = 0.0f;
	float limExperience = 0.0f;

	Vec3 scriptVel;

	CommandQueue queue;
	int lastFinishCommandFrame = -2;
	int finishCommandBudget = 0;        // (2026.11.06: CCommandAI::finishCommandBudget)
	Vec3 dragScales{1.0f, 1.0f, 1.0f};  // CSolidObject::dragScales (Spring.SetUnitPhysics)
	// CUnit::deathExpDamages, selfdExpDamages when Lua changed them
	// (Spring.SetUnitWeaponDamages "explode", "selfDestruct"); else empty
	std::vector<DamageArray> expDamages;
	int curTerrainType = 0, lastTerrainType = -1;   // CUnit::UpdateTerrainType (SetSFXOccupy)
	BuilderState builder;               // meaningful when def->isBuilder
	FactoryState factory;               // meaningful when def->isFactory
	// aircraft (air_move.cpp, hover_air_move.cpp, strafe_air_move.cpp)
	AirMover air;
	// a player drives it (CUnit::fpsControlPlayer)
	DirectControl dc;
	// has a mover of some kind that takes it places (not CStaticMoveType)
	bool IsMobile() const { return moveDef != nullptr || isAir; }
};

// A tree, rock, wreck or vent standing on the map (Recoil's CFeature). Features
// never move in this slice.
struct Feature {
	int id = -1;
	int defIndex = -1;
	const FeatureDef* def = nullptr;
	int team = -1;

	Vec3 pos;
	int16_t heading = 0;
	float radius = 0.0f;
	float height = 0.0f;
	float mass = 1.0f;
	float health = 0.1f;
	float crushResistance = 1.0f;
	int xsize = 2, zsize = 2;           // footprint in squares

	bool collidable = true;             // units can touch it at all
	bool crushable = true;              // strong enough move classes drive over it
	bool blocking = false;              // currently marked on the blocking map
	int blockSx = 0, blockSz = 0;       // top-left square of that mark
	Vec3 groundBlockPos;                // where it stood when it was last put there (CSolidObject::groundBlockPos)

	// CFeature::UpdatePosition: a feature created above the ground (BAR's maps
	// create theirs 5 elmos up) or whose ground was dug away falls to it. Only
	// the vertical speed exists: Recoil masks x and z for everything that is
	// not a wreck. While it is in the update queue it is taken off the
	// blocking map and put back on every frame it has moved.
	float speedY = 0.0f;
	bool inUpdateQue = false;
	bool onGround = true, inWater = false, inAir = false;   // CSolidObject::UpdatePhysicalState
	int creationFrame = -1;

	// reclaim (CFeature::AddBuildPower): what is left of it, 1 = untouched
	float reclaimLeft = 1.0f;
	SResourcePack resources;            // what reclaiming the rest still gives
	int lastReclaimFrame = 0;
	// CSolidObject::defResources and CFeature::reclaimTime, where a script has
	// given this feature its own (-1 = the definition's)
	float ownMetal = -1.0f, ownEnergy = -1.0f, ownReclaimTime = -1.0f;
	SResourcePack DefResources() const { return SResourcePack((ownMetal >= 0.0f) ? ownMetal : def->metal, (ownEnergy >= 0.0f) ? ownEnergy : def->energy); }
	float ReclaimTime() const { return (ownReclaimTime > 0.0f) ? ownReclaimTime : def->reclaimTime; }
	bool deleteMe = false;              // reclaimed; removed in the next frame's feature update

	// A crushed tree stops blocking at once, falls over and sinks away (BAR's
	// tree feller gadget); it is removed on this frame. -1 = not dying.
	int removeFrame = -1;
	bool Dying() const { return removeFrame >= 0; }

	std::vector<int> quads;             // spatial grid membership
	uint32_t queryStamp = 0;            // scratch for grid queries, not synced state

	// damage, wrecks, sideways motion (barsim/combat.h)
	FeatureCombatState cs;
};

class Sim {
public:
	Sim() = default;
	Sim(const Sim&) = delete;           // units point into the owned tables
	Sim& operator=(const Sim&) = delete;

	// Takes ownership of the terrain and definitions. Returns false with a
	// reason if either is unusable.
	bool Init(Map map, DefTable defs, std::string& error);

	// Creates a finished unit on the ground. Returns its id, or -1 with a
	// reason. `heading` uses engine heading units (0 = +Z, 16384 = +X).
	// `requestedId` >= 0 asks for that exact id (it must be free); several
	// rules are staggered by (frame + id), so replaying a recorded match needs
	// the recorded ids.
	int CreateUnit(int unitDefId, int team, float x, float z, int16_t heading, std::string* error = nullptr, int requestedId = -1);
	// The same at a height (Spring.CreateUnit): a unit that moves over the ground
	// is put on it by its next movement update, an aircraft stays in the air.
	int CreateUnitAt(int unitDefId, int team, const Vec3& pos, int16_t heading, std::string* error = nullptr, int requestedId = -1);
	bool DestroyUnit(int unitId);

	// Places a feature on the ground. `featureDefIndex` indexes
	// Defs().featureDefs. Returns its id, or -1 with a reason. As with units,
	// `requestedId` >= 0 asks for that exact id.
	int CreateFeature(int featureDefIndex, float x, float z, int16_t heading = 0, std::string* error = nullptr,
	                  int requestedId = -1, int team = -1);
	// The same, `heightAboveGround` elmos above the ground: what a map's feature
	// placer does (BAR's creates every feature at ground + 5). The feature
	// falls and settles in the first frames of the match, see UpdateFeatures.
	int CreateFeatureAbove(int featureDefIndex, float x, float z, float heightAboveGround, int16_t heading = 0,
	                       std::string* error = nullptr, int requestedId = -1, int team = -1);
	// The same at an absolute height (what Spring.CreateFeature is given).
	int CreateFeatureAt(int featureDefIndex, const Vec3& pos, int16_t heading = 0, std::string* error = nullptr,
	                    int requestedId = -1, int team = -1);
	bool DestroyFeature(int featureId);
	// CFeatureHandler::DeleteFeature: marked now, gone in the next feature update
	bool DeleteFeatureLater(int featureId);
	// What a script would set: whether the feature is on the blocking map, and
	// whether units collide with it at all (BAR's Spring.SetFeatureBlocking).
	bool SetFeatureBlocking(int featureId, bool blocking, bool collidable);
	const Feature* GetFeature(int featureId) const;
	// Live feature ids in ascending order.
	std::vector<int> FeatureIds() const;
	size_t FeatureCount() const { return features_.size(); }
	// Changes whenever a feature appears, disappears or changes state, so a
	// client can tell when to refresh what it shows.
	uint32_t FeatureRevision() const { return featureRevision_; }

	// Applies an order now. Returns false if the unit does not exist or the
	// command is not one the unit accepts (CCommandAI::AllowedCommand, or a
	// build order for a blocked site: CBuilderCAI::GiveCommandReal).
	bool GiveOrder(int unitId, const Command& command);
	// Direct control (direct_control.cpp). The player whose orders come next (the
	// network's acting player; -1 for a local game); whether a match lets players take
	// units at all (a match option, on unless the setup says otherwise); the player
	// who drives a unit, or -2 for nobody.
	void SetActingPlayer(int player) { actingPlayer_ = player; }
	void SetDirectControlAllowed(bool allowed) { directControlAllowed_ = allowed; }
	bool DirectControlAllowed() const { return directControlAllowed_; }
	int DirectController(int unitId) const;
	// every unit `player` drives is let go (one who resigned or left)
	void ReleaseDirectControlOf(int player);
	// transport.cpp: Spring.UnitAttach / UnitDetach / UnitDetachFromAir /
	// SetUnitLoadingTransport (-1: none) / SetUnitMass / SetUnitPhysics
	// (position, velocity and drag scales; the direction has its own calls) /
	// SetUnitDirection, and CUnit::CanTransport
	bool AttachUnit(int transporterId, int unitId, int piece, bool force);
	bool DetachUnit(int unitId);
	bool DetachUnitFromAir(int unitId, const Vec3& pos);
	bool CanTransportUnit(int transporterId, int unitId);
	bool SetUnitLoadingTransport(int unitId, int transporterId);
	bool SetUnitMass(int unitId, float mass);
	// CSolidObject::SetLastHitPiece on this frame (what a hit does by itself)
	bool SetUnitLastHitPiece(int unitId, int modelPiece);
	// `armorType` < 0: the value `key` names
	bool SetUnitExplosionDamage(int unitId, bool selfDestruct, int armorType, std::string_view key, float value);
	bool SetUnitPhysics(int unitId, const Vec3& pos, const Vec3& speed, const Vec3& drag);
	bool SetUnitDirVectors(int unitId, const Vec3& front, const Vec3& right, const Vec3& up, bool setFacing);

	// ---- construction (builder.cpp, builder_cai.cpp, build_placement.cpp,
	// yardmap.cpp, terraform.cpp) ----
	// Hands out unit ids the way Recoil does: in the order of a permutation of
	// RECOIL_MAX_UNITS ids drawn from its synced generator, seeded with the
	// match seed and advanced by the numbers the game's definition files drew
	// before the unit handler started (396 for BAR test-30013 with seed 1; see
	// sim/README.md). Without it a new unit gets the lowest free id. Only
	// before any unit exists.
	bool SetUnitIdPool(uint64_t seed, uint32_t drawsBefore);
	// CGameHelper::Pos2BuildPos: the build order's position snapped to the
	// 16-elmo build grid, at the height the unit will stand on.
	Vec3 Pos2BuildPos(int unitDefId, float x, float z, int facing) const;
	// QueuedBuildOverlap::Test (2026.11.06; Spring.TestBuildOrderOverlap)
	enum class QueuedOverlap { None = 0, Overlap = 1, Cancel = 2 };
	QueuedOverlap QueuedBuildOverlapTest(const BuildInfo& earlier, const BuildInfo& proposed) const;
	// CGameHelper::TestUnitBuildSquare for a snapped position. `featureId`
	// receives a reclaimable feature in the way (-1 = none).
	BuildSquareStatus TestUnitBuildSquare(int unitDefId, const Vec3& buildPos, int facing, int* featureId = nullptr, bool synced = true);
	// The object on the blocking map at a square (CGroundBlockingObjectMap::
	// GroundBlocked): a unit id, a feature id + RECOIL_MAX_UNITS, or -1.
	int GroundBlocked(int sx, int sz) const;
	// Yardmap flags a structure left on a square (YardmapSquareStates).
	uint8_t YardmapStatus(int sx, int sz) const;
	// CGroundBlockingObjectMap::OpenBlockingYard / CloseBlockingYard: a
	// factory's yard squares stop / start blocking. For the factory work.
	bool OpenBlockingYard(int unitId);
	bool CloseBlockingYard(int unitId);
	// Creates a unit under construction for `builderId` (CUnitLoader::LoadUnit
	// with beingBuilt): 0.1 health, no progress, blocking, no income. This is
	// what a builder's StartBuild does; a factory starts its units the same
	// way. Returns the id or -1.
	int CreateNanoframe(int unitDefId, int team, const Vec3& pos, int facing, int builderId, std::string* error = nullptr);
	// CUnitLoader::FlattenGround: sets the ground under a structure to its
	// build height at once, as a unit created by the engine's /give cheat or
	// by Spring.CreateUnit with flattenGround does. SettleStructure puts a
	// structure on the ground under it (what each of its slow updates does).
	bool FlattenGround(int unitId);
	bool SettleStructure(int unitId);
	// CUnit::AddBuildPower: `builderId` puts `amount` of build power (per
	// frame; negative = reclaim) into the unit. True when the step was taken.
	bool AddBuildPower(int unitId, int builderId, float amount);
	// What Spring.GetUnitIsBuilding returns: the unit the builder is working
	// on, or -1.
	int GetUnitIsBuilding(int unitId) const;

	// ---- factories (factory.cpp, factory_cai.cpp) ----
	// A factory takes Command::Produce (queue entries), MOVE (the rally orders
	// its finished units get; OPT_SHIFT appends), STOP (clears the rally
	// orders), WAIT and Command::Repeat through GiveOrder, like any unit.
	// What Spring.GetRealBuildQueue returns: the queue as (unit definition id,
	// count) runs in queue order. False when the unit is not a factory.
	bool GetRealBuildQueue(int unitId, std::vector<std::pair<int, int>>& out) const;
	// What Spring.GetFactoryCounts returns: unit definition id -> number queued.
	bool GetFactoryCounts(int unitId, std::map<int, int>& out) const;
	// The repeat state (CMD_REPEAT): finished entries go to the back of the queue.
	bool GetUnitRepeat(int unitId) const;
	// The orders a factory hands its finished units, or null.
	const std::deque<Command>* GetFactoryRallyOrders(int unitId) const;
	// Spring.SetUnitBlocking(unitID, blocking): takes a mobile unit off the
	// blocking map or puts it back where it stands (CSolidObject::UnBlock / Block).
	bool SetUnitBlocking(int unitId, bool blocking);
	// its third argument, for an aircraft (CSTATE_BIT_SOLIDOBJECTS)
	bool SetUnitSolid(int unitId, bool solid);
	// NOT RECOIL: stand-in for BAR's unit_factory_unblocking gadget, which is
	// loaded in every BAR match. A unit started by a finished factory is taken
	// off the blocking map when it is created and put back when it is finished,
	// so a build frame on the pad does not block the factory's next start.
	// Off by default (the engine's own behaviour).
	void SetFactoryUnblocking(bool on) { factoryUnblocking_ = on; }
	// The simulation does as Recoil does, also where only its sync checksum sees
	// it (the sign of a zero where Recoil multiplies by XZVector, the
	// ExtractionRateChanged call of an extractor's script, the unit scripts' WEAPON_*
	// values and Lua calls, complex submersibles testing the blocking map's objects
	// with heights, the definitions' tags the export lacks: DefTable::
	// UseRecoilExactData). There is no other profile since 2026-12-03 (the
	// "recoil-2026.06" exact profile became the only one; UPSTREAM_SYNC 6.8).
	// UPSTREAM-SYNC: which Recoil release's rules the simulation follows, as the
	// release tag's date (docs/UPSTREAM_SYNC_2026-11.md). The default is the
	// release the recordings were made with (2026.06.08): a change Recoil made
	// later is ported behind EngineAtLeast(<the tag it first shipped in>), so the
	// old rules stay byte-identical and the new ones are there for a match that
	// asks for them. The Lua host answers Script.IsEngineMinVersion and offers the
	// Spring.* names of that release. Set it before the first unit is created.
	static constexpr int kEngine2026_06_08 = 20260608;
	static constexpr int kEngine2026_09_03 = 20260903;
	static constexpr int kEngine2026_11_06 = 20261106;
	// master at 07086f19b (2026-11-29), the oracle built for the next corpus
	static constexpr int kEngineMaster = 20261129;
	void SetEngineVersion(int version) {
		engineVersion_ = version;
		ApplyEngineVersion();
	}
	// what SetEngineVersion changes beyond the number; Init calls it again,
	// since it replaces the definitions and the map
	void ApplyEngineVersion() {
		for (Team& t : teams_) t.frameExcess = EngineAtLeast(kEngine2026_09_03);
		pathManager_.ownerCheckAtInit = EngineAtLeast(kEngine2026_09_03);
		pathManager_.twoRegistries = EngineAtLeast(kEngine2026_09_03);   // 8eb1a8f50
		// 1c63435d8 (2026.09.03): the mod rule's gravity over the map's (CMapInfo::ReadGlobal)
		if (rules_.hasForcedMapGravity) map_.gravity = EngineAtLeast(kEngine2026_09_03) ? std::max(0.001f, rules_.forcedMapGravityStrength) : mapGravity_;
		// a0d4241b1 (2026.09.03): hasUnderwaterCollision
		for (MoveDef& md : defs_.moveDefs) md.isSubmersible = EngineAtLeast(kEngine2026_09_03) ? md.hasUnderwaterCollision : md.isSubmersibleOld;
	}
	int EngineVersion() const { return engineVersion_; }
	bool EngineAtLeast(int version) const { return engineVersion_ >= version; }
	// d1353cc54 (2026.11.06): the heading division's sign-preserving offset
	// (fmath.h). Per Sim, not per process: the Sim's own calls below shadow the
	// free functions, which need it passed.
	bool HeadingSignedOffset() const { return EngineAtLeast(kEngine2026_11_06); }
	int16_t HeadingFromVector(float dx, float dz) const { return barsim::HeadingFromVector(dx, dz, HeadingSignedOffset()); }
	float HeadingFromVectorF(float dx, float dz) const { return barsim::HeadingFromVectorF(dx, dz, HeadingSignedOffset()); }
	// "2026.06.08", "2026.09.03", "2026.11.06", "master" (or the number itself);
	// 0 when the name is not one of them
	static int ParseEngineVersion(std::string_view name) {
		if (name == "2026.06.08") return kEngine2026_06_08;
		if (name == "2026.09.03") return kEngine2026_09_03;
		if (name == "2026.11.06") return kEngine2026_11_06;
		if (name == "master" || name == "master-07086f19b") return kEngineMaster;
		int v = 0;
		for (const char c : name) { if (c < '0' || c > '9') return 0; v = v * 10 + (c - '0'); if (v > 99999999) return 0; }
		return (v == kEngine2026_06_08 || v == kEngine2026_09_03 || v == kEngine2026_11_06 || v == kEngineMaster) ? v : 0;
	}
	// Recoil asks the game's Lua (gadgets) before some steps; a host that
	// stands in for a gadget sets these. Unset means "allowed", which is what
	// the engine does without a gadget.
	struct ConstructionCallins {
		// eventHandler.AllowUnitBuildStep(builder, unit, step): false vetoes
		// the build, repair or reclaim step
		std::function<bool(int builderId, int unitId, float step)> allowUnitBuildStep;
		// eventHandler.AllowFeatureBuildStep(builder, feature, step); step is
		// negative for reclaim. It may change the feature (SetFeatureReclaim).
		std::function<bool(int builderId, int featureId, float step)> allowFeatureBuildStep;
		// A factory gives a finished unit a MOVE whose position Recoil draws
		// from its synced random numbers: the jitter on a copied rally order
		// (`random` false; `pos` comes in with the sim's own jitter applied)
		// and the random spot of CFactory::SendToEmptySpot when the spot
		// straight ahead is free (`random` true). The sim draws them from its
		// synced stream, which is Recoil's when the host has put it where the
		// engine's was (SetSyncedRandomSeed); a host replaying a recording
		// that has no stream position overwrites `pos`. `orderIndex` counts
		// the MOVE orders given to this unit.
		std::function<void(int factoryId, int unitId, int orderIndex, bool random, Vec3& pos)> buildeeOrderPos;
		// eventHandler.AllowUnitCreation(unitDef, builder, buildInfo): false
		// keeps a builder or factory from starting a unit; `drop` (true unless
		// the callin clears it) also takes the order off its queue.
		std::function<bool(int unitDefId, int builderId, bool& drop)> allowUnitCreation;
		// eventHandler.FeatureDestroyed: a feature is about to be removed in
		// the feature update (reclaimed to nothing), or a tree was felled this
		// frame; it still exists when this is called
		std::function<void(int featureId)> featureDestroyed;
		// eventHandler.UnitDestroyed, at the moment the unit dies (it still
		// exists); `attackerId` is -1 when nothing killed it
		std::function<void(int unitId, int attackerId)> unitDestroyed;
	};
	void SetConstructionCallins(ConstructionCallins callins) { callins_ = std::move(callins); }
	// Spring.SetUnitHealth(unitID, health): never above the unit's maximum.
	bool SetUnitHealth(int unitId, float health) {
		Unit* u = Find(unitId);
		if (u == nullptr || !(health == health)) return false;
		u->health = (health < u->maxHealth) ? health : u->maxHealth;
		return true;
	}
	// Spring.MoveCtrl.Enable / Disable and SetVelocity (CUnit::EnableScriptMoveType,
	// CScriptMoveType with its default settings: the unit moves by the velocity
	// given and by nothing else). Spring.SetFeaturePosition (CFeature::ForcedMove).
	bool SetUnitMoveCtrl(int unitId, bool enable);
	bool SetUnitMoveCtrlVelocity(int unitId, const Vec3& velocity);
	bool SetFeaturePosition(int featureId, const Vec3& pos);
	// Spring.SetFeatureReclaim: how much of a feature is left to reclaim.
	bool SetFeatureReclaim(int featureId, float reclaimLeft);
	// Units created, finished and destroyed since the last call, in order (for
	// traces and clients). As in Recoil, "destroyed" is the moment a unit dies
	// (KillUnit); it stays in the world until it is deleted two frames later.
	struct UnitEvent {
		enum Type : uint8_t { Created, Destroyed, Finished };
		Type type = Created;
		int frame = 0;
		int id = -1;
		int defId = 0;
		int team = 0;
		Vec3 pos;
		int facing = 0;
		int builder = -1;               // Created: the builder, or -1
		int attacker = -1;              // Destroyed: the unit that killed it, or -1
		bool reclaimed = false;         // Destroyed: it was reclaimed to nothing (weapon id -DAMAGE_RECLAIMED)
		// Destroyed: what killed it, as eventHandler.UnitDestroyed names it: the
		// engine's weapon definition id, a -DAMAGE_* cause, or 0 when the
		// engine names none (CUnit::KillUnit's default)
		int weaponDefId = 0;
		// the event came from the listener's GameFrame, before the frame was
		// simulated (see GameResult)
		bool atFrameStart = false;
	};
	std::vector<UnitEvent> TakeUnitEvents();
	// eventHandler.UnitFromFactory: a factory has handed a finished unit its
	// orders (the frame after the unit was finished when an assisting builder
	// put in the last step). Since the last call, in order.
	struct FactoryEvent {
		int frame = 0;
		int factoryId = -1;
		int unitId = -1;
		bool userOrders = false;        // the unit already had orders of its own
	};
	std::vector<FactoryEvent> TakeFactoryEvents();
	// Recoil's eventHandler, for a host that must hear of things the moment
	// they happen (the Lua host in sim/lua runs BAR's gadgets from these; the
	// core itself knows no Lua). Every call is made where Recoil makes it, and
	// the listener may call back into the Sim. Unset: nothing is called.
	struct Listener {
		virtual ~Listener() = default;
		// CGame::SimFrame: eventHandler.GameFrame, first thing in a frame
		// Before a frame begins (Frame() is still the one before): what came over
		// the net is heard now, as in Recoil (CGame::ClientReadNet).
		virtual void BetweenFrames() {}
		virtual void GameFrame(int /*frame*/) {}
		// CGame::SimFrame: eventHandler.GameFramePost, last thing in a frame
		virtual void GameFramePost(int /*frame*/) {}
		// CTeamHandler::HandleFrameExcess (2026.09.03): eventHandler.ResourceExcess with every
		// team's excess of the frame, by team; true: a gadget took it over
		using TeamExcesses = std::vector<std::pair<int, SResourcePack>>;
		virtual bool ResourceExcess(const TeamExcesses& /*excesses*/) { return false; }
		// UnitCreated, UnitFinished, UnitDestroyed (the same records
		// TakeUnitEvents hands out later)
		virtual void OnUnitEvent(const UnitEvent& /*ev*/) {}
		virtual void OnFactoryEvent(const FactoryEvent& /*ev*/) {}
		// CUnitHandler::DeleteUnit: a dead unit is about to be deleted
		virtual void RenderUnitDestroyed(int /*unitId*/) {}
		virtual void FeatureCreated(int /*featureId*/) {}
		virtual void FeatureDestroyed(int /*featureId*/) {}
		// CCommandAI::GiveCommand: eventHandler.AllowCommand (false refuses the
		// order), then eventHandler.UnitCommand
		virtual bool AllowCommand(int /*unitId*/, const Command& /*cmd*/, bool /*fromSynced*/, bool /*fromLua*/) { return true; }
		// CCommandAI::SlowUpdate: an order the engine does not know has come to the
		// front (a game's own: 1000 and up); false leaves it there
		virtual bool CommandFallback(int /*unitId*/, const Command& /*cmd*/) { return true; }
		// CCommandAI::nonQueingCommands: such an order is a switch of this unit's
		// (the unit's command description of it says "queueing = false"); it goes
		// to CommandFallback at once and never into the queue
		virtual bool CustomCommandIsState(int /*unitId*/, int /*cmdId*/) { return false; }
		virtual void UnitCommand(int /*unitId*/, const Command& /*cmd*/, bool /*fromSynced*/, bool /*fromLua*/) {}
		// CTeam::Died: eventHandler.TeamDied, before the team counts as dead
		virtual void TeamDied(int /*team*/) {}
		// CGame::GameEnd: eventHandler.GameOver with the winning ally teams
		virtual void GameOver(const std::vector<int>& /*winningAllyTeams*/) {}
		// Whether the listener itself runs the game's script of that name: a
		// game's stand-in for it does nothing while it does.
		virtual bool Runs(std::string_view /*script*/) const { return false; }
		// Whether it decides what becomes of a crushed feature
		virtual bool DecidesCrushes() const { return false; }
		// CLuaHandle::Cob2Lua: a unit script's call-script lua_<name>(...) calls
		// the synced Lua global <name>(unitID, unitDefID, teamID, args...); true
		// with args[0] = 1 and its results in args[1..] (args[0] = 0 when it
		// failed).
		virtual bool Cob2Lua(const std::string& /*name*/, int /*unitId*/, int /*argCount*/, int* /*args*/) { return false; }
		// CCommandAI::FinishCommand: eventHandler.UnitCmdDone for the order
		// that was taken off the queue, then UnitIdle when the queue is empty
		virtual void UnitCmdDone(int /*unitId*/, const Command& /*cmd*/) {}
		virtual void UnitIdle(int /*unitId*/) {}
		// CUnit::AddExperience: the unit passed a multiple of the experience
		// grade (Spring.SetExperienceGrade)
		virtual void UnitExperience(int /*unitId*/, float /*oldExperience*/) {}
		// CProjectileHandler::AddProjectile / DestroyProjectile (the projectile
		// is in Projectiles() during both calls)
		virtual void ProjectileCreated(int /*projectileId*/) {}
		virtual void ProjectileDestroyed(int /*projectileId*/) {}
		// The questions of CombatCallins (see there), asked of the listener
		// after the callins a host set with SetCombatCallins: both may change
		// the damage; a `true` from either pre-damage call drops it.
		virtual bool UnitPreDamaged(int /*unitId*/, int /*attackerId*/, float /*damage*/, int /*weaponDefId*/, int /*projectileId*/,
		                            bool /*paralyzer*/, float* /*newDamage*/, float* /*impulseMult*/) { return false; }
		virtual void UnitDamaged(int /*unitId*/, int /*attackerId*/, float /*damage*/, int /*weaponDefId*/, int /*projectileId*/, bool /*paralyzer*/) {}
		virtual bool FeaturePreDamaged(int /*featureId*/, int /*attackerId*/, float /*damage*/, int /*weaponDefId*/, int /*projectileId*/,
		                               float* /*newDamage*/, float* /*impulseMult*/) { return false; }
		virtual void FeatureDamaged(int /*featureId*/, int /*attackerId*/, float /*damage*/, int /*weaponDefId*/, int /*projectileId*/) {}
		virtual void Explosion(int /*weaponDefId*/, const ExplosionParams& /*params*/) {}
		virtual bool AllowFeatureCreation(int /*featureDefIndex*/, int /*team*/, const Vec3& /*pos*/) { return true; }
		virtual int AllowWeaponTargetCheck(int /*unitId*/, int /*weaponNum*/, int /*weaponDefId*/) { return -1; }
		virtual bool AllowWeaponTarget(int /*unitId*/, int /*targetId*/, int /*weaponNum*/, int /*weaponDefId*/, float* /*priority*/) { return true; }
		// Do the two above have anything to say of this weapon definition? Where not,
		// they are asked from several threads.
		virtual bool WatchesWeaponTargets(int /*weaponDefId*/) const { return true; }
		// eventHandler.StockpileChanged(unit, weapon, oldCount): a missile was
		// finished or fired. `weaponNum` counts from 0.
		virtual void StockpileChanged(int /*unitId*/, int /*weaponNum*/, int /*oldCount*/, int /*newCount*/) {}
		// eventHandler.AllowWeaponInterceptTarget: false keeps the interceptor
		// weapon from taking the projectile as an incoming one (asked again at
		// every CInterceptHandler::Update)
		virtual bool AllowWeaponInterceptTarget(int /*unitId*/, int /*weaponNum*/, int /*weaponDefId*/, int /*projectileId*/) { return true; }
		// eventHandler.ShieldPreDamaged: true = the listener handled the hit
		// (the shield leaves the projectile or beam alone). A beam has
		// projectileId -1 and the emitter's weapon number and unit.
		virtual bool ShieldPreDamaged(int /*projectileId*/, int /*projectileOwnerId*/, int /*shieldWeaponNum*/, int /*shieldUnitId*/, bool /*bounce*/,
		                              int /*beamWeaponNum*/, int /*beamUnitId*/, const Vec3& /*startPos*/, const Vec3& /*hitPos*/) { return false; }
		// CUnit::SetLosStatus: eventHandler.UnitEnteredLos / UnitLeftLos /
		// UnitEnteredRadar / UnitLeftRadar (the unit's losStatus for that ally
		// team already has the new bit); CUnit::SlowUpdateCloak / ScriptDecloak:
		// UnitCloaked / UnitDecloaked; CUnit::DoSeismicPing: UnitSeismicPing
		virtual void UnitEnteredLos(int /*unitId*/, int /*allyTeam*/) {}
		virtual void UnitLeftLos(int /*unitId*/, int /*allyTeam*/) {}
		virtual void UnitEnteredRadar(int /*unitId*/, int /*allyTeam*/) {}
		virtual void UnitLeftRadar(int /*unitId*/, int /*allyTeam*/) {}
		virtual void UnitCloaked(int /*unitId*/) {}
		// CUnit::ChangeTeam: may it, before (the unit is still the old team's)
		// and after
		virtual bool AllowUnitTransfer(int /*unitId*/, int /*newTeam*/, bool /*capture*/) { return true; }
		virtual bool AllowUnitCaptureStep(int /*builderId*/, int /*unitId*/, float /*part*/) { return true; }
		virtual void UnitTaken(int /*unitId*/, int /*oldTeam*/, int /*newTeam*/) {}
		virtual void UnitGiven(int /*unitId*/, int /*oldTeam*/, int /*newTeam*/) {}
		virtual bool AllowResourceTransfer(int /*fromTeam*/, int /*toTeam*/, char /*type*/, float /*amount*/) { return true; }
		// the team's units in Recoil's order (CUnitHandler::GetUnitsByTeam);
		// false: not kept
		virtual bool TeamUnitOrder(int /*team*/, std::vector<int>& /*out*/) { return false; }
		virtual void UnitDecloaked(int /*unitId*/) {}
		// CUnit::CanTransport: may this transport ever carry that unit; then
		// whether to take it up / set it down now (`allowed`: the engine's own
		// answer, which stands when nobody has another); CUnit::AttachUnit and
		// DetachUnit: done
		virtual bool AllowUnitTransport(int /*transporterId*/, int /*unitId*/) { return true; }
		virtual bool AllowUnitTransportLoad(int /*transporterId*/, int /*unitId*/, const Vec3& /*pos*/, bool allowed) { return allowed; }
		virtual bool AllowUnitTransportUnload(int /*transporterId*/, int /*unitId*/, const Vec3& /*pos*/, bool allowed) { return allowed; }
		virtual void UnitLoaded(int /*unitId*/, int /*transporterId*/) {}
		// CUnit::TempHoldFire: whether a builder's weapons rest while it works
		// (BAR: never)
		virtual bool AllowBuilderHoldFire(int /*unitId*/, int /*cmdId*/) { return false; }
		virtual void UnitUnloaded(int /*unitId*/, int /*transporterId*/) {}
		// CUnit::SetStunned
		virtual void UnitStunned(int /*unitId*/, bool /*stunned*/) {}
		// CUnit::UpdatePhysicalState (also: underwater)
		virtual void UnitEnteredAir(int /*unitId*/) {}
		// eventHandler.UnitSelfDestructStarted / Cancelled (2026.11.06), seconds left
		virtual void UnitSelfDestructStarted(int /*unitId*/, float /*seconds*/) {}
		virtual void UnitSelfDestructCancelled(int /*unitId*/, float /*seconds*/) {}
		virtual void UnitLeftAir(int /*unitId*/) {}
		virtual void UnitEnteredWater(int /*unitId*/) {}
		virtual void UnitLeftWater(int /*unitId*/) {}
		virtual void UnitEnteredUnderwater(int /*unitId*/) {}
		virtual void UnitLeftUnderwater(int /*unitId*/) {}
		virtual void UnitSeismicPing(int /*unitId*/, int /*allyTeam*/, const Vec3& /*pos*/, float /*strength*/) {}
		// eventHandler.AllowUnitCloak(unit, enemy): `enemyId` is the nearest
		// enemy within the decloak distance or -1; the unit itself when asked
		// for a stunned unit. AllowUnitDecloak(unit, object, weapon): -1 = none.
		virtual bool AllowUnitCloak(int /*unitId*/, int /*enemyId*/) { return true; }
		virtual bool AllowUnitDecloak(int /*unitId*/, int /*objectUnitId*/, int /*weaponNum*/) { return true; }
		// CScriptMoveType::CheckNotify: eventHandler.MoveCtrlNotify(unit, data) for a
		// unit under MoveCtrl that hit the ground (1) or its limits (2); true
		// disables MoveCtrl (lane L)
		virtual bool MoveCtrlNotify(int /*unitId*/, int /*data*/) { return false; }
		// (lane L) CGroundMoveType::Arrived (while its progress is Active) and
		// ::Fail: eventHandler.UnitArrivedAtGoal / UnitMoveFailed
		virtual void UnitArrivedAtGoal(int /*unitId*/) {}
		virtual void UnitMoveFailed(int /*unitId*/) {}
		// GroundMoveSystem's UnitCollisionEvents (once per touching pair, the lower
		// id first) and FeatureCollisionEvents, issued after the crushes: only
		// recorded while SetCollisionCallins is on
		virtual void UnitUnitCollision(int /*colliderId*/, int /*collideeId*/) {}
		virtual void UnitFeatureCollision(int /*colliderId*/, int /*featureId*/) {}
		// CUnit::SlowUpdate's construction decay (seconds since build power last
		// reached it, the slow-update period in seconds, the part lost), CUnit::
		// TurnIntoNanoframe, and a harvester whose harvest storage is full
		virtual void UnitConstructionDecayed(int /*unitId*/, float /*timeSinceLastBuild*/, float /*iterationPeriod*/, float /*part*/) {}
		virtual void UnitReverseBuilt(int /*unitId*/) {}
		virtual void UnitHarvestStorageFull(int /*unitId*/) {}

		// CUnit::SlowUpdateKamikaze: eventHandler.AllowUnitKamikaze(unit, target,
		// allowed); false keeps the unit alive (lane M). With no Lua call-in the
		// answer is true whatever `allowed` says (ControlIterateDefTrue over an
		// empty list): the engine's own test only reaches a call-in.
		virtual bool AllowUnitKamikaze(int /*unitId*/, int /*targetId*/, bool /*allowed*/) { return true; }
		// what the listener holds that is synced state: goes into StateHash()
		virtual void HashState(StateSink& /*sink*/) const {}

		// ---- SIM-AI (sim/ai_host): events Recoil's EngineOutHandler sends to
		// skirmish AIs where no other call above stands. No-ops unless a host
		// listens; they change nothing in the Sim. ----
		// (CGroundMoveType::Fail's eoh->UnitMoveFailed: lane L's UnitMoveFailed above)
		// CCommandAI::WeaponFired with raiseEvent: eoh->WeaponFired (the
		// engine's weapon definition id)
		virtual void AiWeaponFired(int /*unitId*/, int /*weaponDefId*/) {}
		// CMobileCAI::ExecutePatrol / CBuilderCAI::ExecutePatrol:
		// eoh->CommandFinished(Command(CMD_PATROL)) as the patrol point goes to
		// the back of the queue
		virtual void AiCommandFinished(int /*unitId*/, const Command& /*cmd*/) {}
	};
	void SetListener(Listener* listener) {
		listener_ = listener;
		// a listener may create units from inside a call the sim makes while it
		// holds a Unit&: the table must not move
		if (listener != nullptr) units_.reserve(size_t(MAX_UNITS));
		ComposeCombatCallins();
	}
	Listener* GetListener() const { return listener_; }
	// A game's own rules in native code (sim/game_ext): what a game's Lua does
	// to the engine, for a match that does not run that Lua. The sim calls each
	// hook where Recoil calls the gadget's call-in, after the listener's. The
	// object keeps its own state and must outlive its use. Unset: nothing.
	struct GameHooks {
		virtual ~GameHooks() = default;
		// eventHandler.GameFrame for a gadget of layer -1: before the listener's
		virtual void GameFrameFirst(Sim& /*sim*/) {}
		virtual void GameFrame(Sim& /*sim*/) {}
		virtual void GameFramePost(Sim& /*sim*/) {}
		// CUnit::PostInit, the weapons loaded (before the unit script exists)
		virtual void UnitWeaponsLoaded(Sim& /*sim*/, Unit& /*u*/) {}
		// UnitCreated, after the listener's; the unit is alive
		virtual void UnitCreated(Sim& /*sim*/, Unit& /*u*/) {}
		// CUnitHandler::DeleteUnit, before the record is cleared
		virtual void UnitDeleted(Sim& /*sim*/, int /*unitId*/) {}
		// AllowCommand for an order from a player, after the listener's: false
		// refuses it (it counts as handled)
		virtual bool AllowCommand(Sim& /*sim*/, Unit& /*u*/, const Command& /*cmd*/) { return true; }
		virtual void StockpileChanged(Sim& /*sim*/, Unit& /*u*/, int /*newCount*/) {}
		virtual void ProjectileCreated(Sim& /*sim*/, const Projectile& /*p*/) {}
		virtual void ProjectileDestroyed(Sim& /*sim*/, int /*projectileId*/) {}
		// UnitPreDamaged, before the host's and the listener's: may change the damage
		virtual void UnitPreDamaged(Sim& /*sim*/, const Unit& /*u*/, const Unit* /*attacker*/, int /*weaponDefId*/, int /*projectileId*/,
		                            float* /*damage*/) {}
		// The rules' synced state, at two fixed places of StateHash(): in the
		// projectiles' section (without rules: Put(0, 0, 0)) and at the end of
		// the interceptors' (without rules: nothing).
		virtual void HashProjectileState(StateSink& sink) const = 0;
		virtual void HashInterceptState(StateSink& /*sink*/) const {}
	};
	void SetGameHooks(GameHooks* hooks) { gameHooks_ = hooks; }
	GameHooks* GetGameHooks() const { return gameHooks_; }
	// Computer players (AI-FAIR; sim/game_ext/include/barsim/fair_ai.h): each plays a
	// team with GiveOrder, the call a player's orders reach the sim through, and
	// nothing else. Asked once a frame in SysGameFrame, after the game's
	// GameFrame and the frame-start hook; their synced state goes into StateHash() after
	// the listener's. None by default: nothing is called or hashed. The objects must
	// outlive their use.
	struct ComputerPlayer {
		virtual ~ComputerPlayer() = default;
		virtual void GameFrame(Sim& sim) = 0;
		virtual void HashState(StateSink& sink) const = 0;
	};
	void AddComputerPlayer(ComputerPlayer* player) { if (player != nullptr) computerPlayers_.push_back(player); }
	void ClearComputerPlayers() { computerPlayers_.clear(); }
	const std::vector<ComputerPlayer*>& ComputerPlayers() const { return computerPlayers_; }

	// ---- combat: damage, death, wrecks, craters (damage.cpp, explosion.cpp,
	// map_damage.cpp, unit_death.cpp, feature_damage.cpp, skid.cpp,
	// projectile.cpp; types in barsim/combat.h) ----
	// What Recoil asks the game's Lua about damage. Unset means what the engine
	// does without a gadget.
	struct CombatCallins {
		// eventHandler.UnitPreDamaged: true drops the damage altogether; it may
		// change the damage and scale the impulse. `weaponDefId` is the engine's
		// weapon definition id, or -DAMAGE_* for damage that is not a weapon's.
		std::function<bool(int unitId, int attackerId, float damage, int weaponDefId, int projectileId, bool paralyzer,
		                   float* newDamage, float* impulseMult)> unitPreDamaged;
		std::function<void(int unitId, int attackerId, float damage, int weaponDefId, int projectileId, bool paralyzer)> unitDamaged;
		std::function<bool(int featureId, int attackerId, float damage, int weaponDefId, int projectileId,
		                   float* newDamage, float* impulseMult)> featurePreDamaged;
		std::function<void(int featureId, int attackerId, float damage, int weaponDefId, int projectileId)> featureDamaged;
		// eventHandler.Explosion, before any damage is done
		std::function<void(int weaponDefId, const ExplosionParams& params)> explosion;
		// eventHandler.AllowFeatureCreation: false keeps a wreck from appearing
		std::function<bool(int featureDefIndex, int team, const Vec3& pos)> allowFeatureCreation;
		// eventHandler.FeatureCreated for a feature made by the sim itself (a
		// wreck, or what a destroyed feature leaves)
		std::function<void(int featureId)> featureCreated;
		// eventHandler.AllowWeaponTargetCheck(unit, weaponNum, weaponDefId):
		// -1 lets the engine decide whether the weapon may look for a target
		// by itself, 0 forbids, 1 allows. `weaponNum` counts from 0.
		std::function<int(int unitId, int weaponNum, int weaponDefId)> allowWeaponTargetCheck;
		// eventHandler.AllowWeaponTarget: false drops the candidate; it may
		// change the priority (lower is better)
		std::function<bool(int unitId, int targetId, int weaponNum, int weaponDefId, float* priority)> allowWeaponTarget;
	};
	// (with a listener that wants them, the listener is asked after these:
	// script_move.cpp, ComposeCombatCallins)
	void SetCombatCallins(CombatCallins callins) { hostCombatCallins_ = std::move(callins); ComposeCombatCallins(); }
	void ComposeCombatCallins();
	// Spring.AddUnitDamage(unit, damage, paralyze, attacker, weaponDefID, impulse):
	// CUnit::DoDamage with the same damage for every armor class.
	bool AddUnitDamage(int unitId, float damage, int paralyzeTime = 0, int attackerId = -1, int weaponDefId = -1,
	                   const Vec3& impulse = Vec3());
	// Spring.SetFeatureResources(feature, metal, energy): what reclaiming the
	// rest of it still gives.
	bool SetFeatureResources(int featureId, float metal, float energy);
	// what it is worth whole and how long reclaiming it takes, for this one feature
	bool SetFeatureDefResources(int featureId, float metal, float energy, float reclaimTime);
	bool SetFeatureHealth(int featureId, float health);
	// Spring.AddFeatureDamage: CFeature::DoDamage.
	bool AddFeatureDamage(int featureId, float damage, int attackerId = -1, int weaponDefId = -1, const Vec3& impulse = Vec3());
	// CGameHelper::Explosion: damage to everything in reach, impulse, a crater.
	void Explosion(ExplosionParams& params);
	// Spring.SpawnExplosion with a weapon definition (index into
	// Defs().combat.weaponDefs): its damages, areas and edge effectiveness.
	bool SpawnExplosion(const Vec3& pos, int weaponDefIndex, int ownerId = -1);
	// A flying piece without a script throwing it (CPieceProjectile's
	// constructor: the spin and the id are drawn from the synced stream; the
	// first ten frames it meets nothing). Returns the projectile id, -1
	// without an owner. For tests and hosts; a dying unit's script goes
	// through CUnitScript::Explode instead.
	int SpawnDebris(int ownerUnitId, const Vec3& pos, const Vec3& speed, int explFlags = 0);
	// CCollisionHandler::DetectHit of a ray segment against the unit's or
	// feature's hit volume as it stands (piece volumes included).
	bool TestRayUnit(int unitId, const Vec3& p0, const Vec3& p1, CollisionQuery* cq = nullptr);
	bool TestRayFeature(int featureId, const Vec3& p0, const Vec3& p1, CollisionQuery* cq = nullptr);
	// UPSTREAM-SYNC: LuaSyncedRead's TraceRayImpl (Recoil 2026.09.03,
	// Spring.TraceRayInDirection / TraceRayBetweenPositions): the units and/or
	// features a ray meets (those collidable with quad-map rays, each tested once,
	// in the order of the quads on the ray and of each quad's list; `seeUnit` /
	// `seeFeature` say which the caller may see), as (distance along the ray, id,
	// feature?) sorted by distance, stably. A hit beyond the length is left out.
	struct RayObjectHit { float length; int id; bool feature; };
	void TraceRayObjects(const Vec3& pos, const Vec3& dir, float maxLen, bool units, bool features,
	                     const std::function<bool(const Unit&)>& seeUnit, const std::function<bool(const Feature&)>& seeFeature,
	                     std::vector<RayObjectHit>& hits);
	// CUnit::KillUnit(attacker, selfDestruct, reclaimed): with `reclaimed` the
	// unit just goes; otherwise it explodes (its death or self-destruct
	// explosion), its script's Killed runs and decides the wreck, and it is
	// deleted when that script has finished.
	// `weaponDefId` is what UnitDestroyed names as the cause (0, the engine's
	// weapon definition id, or -DAMAGE_*: Spring.DestroyUnit passes
	// -DAMAGE_KILLED_LUA).
	// `forced`: CUnit::ForcedKillUnit as Spring.DestroyUnit calls it, past the
	// virtual CFactory::KillUnit: a factory's unit under construction stays (and decays).
	bool KillUnitBy(int unitId, int attackerId, bool selfDestruct, bool reclaimed, int weaponDefId = 0, bool forced = false);
	// The self-destruct countdown in slow updates (0 = not counting).
	int SelfDCountdown(int unitId) const;
	// UPSTREAM-SYNC e66036579 (2026.11.06): CUnit::StartSelfD / CancelSelfD / FinishSelfD /
	// GetSelfDSecondsLeft (a negative answer: no countdown runs)
	void StartSelfD(Unit& u, float seconds);
	void CancelSelfD(Unit& u);
	void FinishSelfD(Unit& u);
	float SelfDSecondsLeft(int unitId) const;
	bool StartSelfDById(int unitId, float seconds);
	bool CancelSelfDById(int unitId);
	bool FinishSelfDById(int unitId);
	// Spring.SetUnitCollisionVolumeData(unit, scales, offsets, vType, tType, axis)
	// and Spring.SetUnitMidAndAimPos(unit, mid..., true): a unit's hit volume
	// and its midpoint in unit space. Spring.GetUnitArmored: the script's
	// ARMORED state.
	bool SetUnitCollisionVolumeData(int unitId, const Vec3& scales, const Vec3& offsets, int vType, int tType, int axis);
	// Per-piece hit volumes and what else BAR's gadgets set on a unit for
	// combat (piece_volumes.cpp): Spring.SetUnitPieceCollisionVolumeData with
	// the piece counted from 0 in the model (vType / pAxis -1: keep),
	// Spring.SetUnitMidAndAimPos (relative), and the projectile and ray bits
	// of Spring.SetUnitBlocking / SetFeatureBlocking.
	int UnitModelPieceCount(int unitId);
	bool SetUnitPieceCollisionVolumeData(int unitId, int modelPiece, bool enable, const Vec3& scales, const Vec3& offsets,
	                                     int vType = -1, int pAxis = -1);
	bool SetUnitMidAndAimPos(int unitId, const Vec3& relMidPos, const Vec3& relAimPos, bool updateQuads = true);
	bool SetUnitCollidable(int unitId, bool projectiles, bool rays);
	bool SetUnitRadiusAndHeight(int unitId, float radius, float height);
	bool SetUnitNeutral(int unitId, bool neutral);
	bool SetFeatureCollidable(int featureId, bool projectiles, bool rays);
	bool SetUnitMidPos(int unitId, const Vec3& relMidPos);
	bool GetUnitArmored(int unitId) const;
	// Spring.SetUnitArmored: null = the argument was not given
	bool SetUnitArmored(int unitId, const bool* armored, const float* multiple);
	// ---- weapons (weapon.cpp, weapon_base.cpp, weapon_targeting.cpp,
	// trace_ray.cpp, weapon_beam.cpp, weapon_cannon.cpp, weapon_missile.cpp,
	// weapon_projectile.cpp, mobile_attack_cai.cpp; types in barsim/weapon.h) ----
	// Spring.GetUnitWeaponState / SetUnitWeaponState by key, as far as the
	// sim has the state: "reloadState" / "reloadFrame", "reloadTime" (seconds),
	// "reaimTime" (frames), "accuracy", "sprayAngle", "range",
	// "projectileSpeed", "autoTargetRangeBoost", "burst", "burstRate"
	// (seconds), "projectiles", "salvoLeft", "nextSalvo", "aimReady" (the
	// script's answer to AimWeapon: CWeapon::AimReady), "avoidFlags",
	// "collisionFlags". `weaponNum` counts from 0. False for an unknown
	// unit, weapon or key.
	bool SetUnitWeaponState(int unitId, int weaponNum, std::string_view key, float value);
	bool GetUnitWeaponState(int unitId, int weaponNum, std::string_view key, float& value) const;
	// Spring.GetUnitShieldState / SetUnitShieldState / SetUnitShieldRechargeDelay
	// (weaponNum from 0, -1 = the unit's shield; frames < 0 emulates a hit)
	bool GetUnitShieldState(int unitId, int weaponNum, bool& enabled, float& power) const;
	bool SetUnitShieldState(int unitId, int weaponNum, const bool* enabled, const float* power);
	bool SetUnitShieldRechargeDelay(int unitId, int weaponNum, int frames);
	// Spring.SetFeatureVelocity: CFeature::SetVelocity
	bool SetFeatureVelocity(int featureId, const Vec3& velocity);
	// Spring.SetUnitVelocity: CWorldObject::SetVelocityAndSpeed
	bool SetUnitVelocity(int unitId, const Vec3& velocity);
	// CWeapon::Attack on one weapon (Spring.SetUnitTarget with a weapon number)
	bool UnitWeaponAttack(int unitId, int weaponNum, const WeaponTarget& target);
	// Spring.GetUnitStockpile: false for a unit without a stockpile weapon.
	bool GetUnitStockpile(int unitId, int& numStockpiled, int& numStockpileQued, float& buildPercent) const;
	// Spring.SetUnitStockpile(unit, stockpile?, buildPercent?): a negative
	// count or percent leaves that one alone. No StockpileChanged follows.
	bool SetUnitStockpile(int unitId, int numStockpiled, float buildPercent = -1.0f);
	// CWeaponProjectile::GetTargetObject / GetTargetPos for Spring.GetProjectileTarget:
	// 'u' unit, 'p' projectile, 'g' ground (targetId -1, pos = the target position); false for a piece.
	bool GetProjectileTarget(int projectileId, char& type, int& targetId, Vec3& pos) const;
	// Spring.SpawnProjectile (weapon_projectile.cpp): ProjectileParams as Lua
	// gives them. Returns the projectile's id, -1 when the weapon definition
	// (engine id) is unknown or its projectile class is not ported.
	struct SpawnProjectileParams {
		Vec3 pos, end, speed, spread, error;
		int ownerId = -1;
		int weaponNum = -1;            // from 0
		int team = -1;                 // -1: the Gaia team (no ally team of any player's)
		int ttl = 0;
		float gravity = 0.0f, tracking = 0.0f, maxRange = 0.0f;
		int upTime = -1;
	};
	int SpawnProjectile(int weaponDefId, const SpawnProjectileParams& params);
	// CWeapon::AimScriptFinished: what a unit script's AimWeapon answered
	// (a Lua unit script's thread reports it through here)
	bool WeaponAimScriptFinished(int unitId, int weaponNum, bool retCode);
	// Spring.SetUnitTarget-style access to CUnit::AttackUnit / AttackGround /
	// DropCurrentAttackTarget (what an ATTACK order does to the unit)
	// unit_transfer.cpp: CUnit::ChangeTeam (given, or captured), CTeam::
	// GiveEverythingTo, Spring.ShareTeamResource
	bool ChangeUnitTeam(int unitId, int newTeam, bool captured);
	bool GiveEverythingTo(int fromTeam, int toTeam);
	bool ShareTeamResource(int fromTeam, int toTeam, char type, float amount);
	// unit_admin.cpp: what synced Lua sets or asks by hand
	void SetExperienceGrade(float grade);
	bool SetUnitCaptureProgress(int unitId, float progress);
	// Spring.SetFeatureResurrect: -1 keeps the facing, a negative progress keeps it
	bool SetFeatureResurrect(int featureId, bool setDef, int unitDefId, int facing, float progress);
	// the model of the script library by its path under objects3d/; null without
	const ModelDef* FindScriptModel(const std::string& modelName);
	bool SetUnitExperience(int unitId, float experience, bool add);
	bool SetUnitMaxRange(int unitId, float range);
	// build, repair, reclaim, resurrect, capture, terraform per second (null: kept)
	bool SetUnitBuildSpeed(int unitId, const float* const speeds[6]);
	bool AddUnitImpulse(int unitId, const Vec3& impulse);
	bool AddFeatureDamage(int featureId, float damage, int paralyzeTime, int attackerId, int weaponDefId, const Vec3& impulse);
	void GetFeaturesInRadius(const Vec3& pos, float radius, bool spherical, std::vector<int>& out);
	// LuaSyncedRead::TestMoveOrder: may a unit of that kind stand there
	bool TestMoveOrder(int unitDefId, const Vec3& pos, const Vec3& dir, bool testTerrain, bool testObjects, bool centerOnly) const;
	enum class WeaponTest { TryTarget, TestTarget, TestRange, HaveFreeLineOfFire };
	bool TestUnitWeapon(int unitId, int weaponNum, WeaponTest test, int targetUnitId, const Vec3& targetPos, const Vec3* srcPos, bool& answer);
	bool UnitAttackUnit(int unitId, int targetUnitId, bool isUserTarget, bool wantManualFire = false);
	bool UnitAttackGround(int unitId, const Vec3& pos, bool isUserTarget, bool wantManualFire = false);
	bool UnitDropCurrentAttackTarget(int unitId);
	// is TraceRayFrom(...) below `length`? What the lines of fire ask, worked out
	// its own way (trace_ray.cpp, TraceRayBlocked)
	bool TraceRayBlockedFrom(int ownerUnitId, const Vec3& pos, const Vec3& dir, float length, int traceFlags);
	// TraceRay::TraceRay with every bit clear but the ones given (Collision::
	// flags, combat.h): the length to the first thing hit and what it was.
	float TraceRayFrom(int ownerUnitId, const Vec3& pos, const Vec3& dir, float length, int traceFlags, int* hitUnitId = nullptr,
	                   int* hitFeatureId = nullptr);

	// ---- spatial queries a Lua host asks (script_move.cpp) ----
	// CQuadField::GetUnitsExact(mins, maxs) / GetFeaturesExact(mins, maxs):
	// ids in quad-field order (cells by z then x, each cell in the order its
	// objects entered it), which is the order Spring.GetUnitsIn* answers in.
	void GetUnitsInRectangle(const Vec3& mins, const Vec3& maxs, std::vector<int>& out);
	void GetFeaturesInRectangle(const Vec3& mins, const Vec3& maxs, std::vector<int>& out);
	// A feature turned by a script (Spring.SetFeatureRotation / Direction:
	// CSolidObject::SetHeadingFromDirection). The Sim keeps features upright;
	// only the heading changes.
	bool SetFeatureHeading(int featureId, int16_t heading);
	// Spring.SetFeatureRotation / SetFeatureDirection (CSolidObject::
	// SetDirVectorsEuler, ForcedSpin): the feature's three direction vectors
	// (FeatureCombatState: its hit volume and midpoint turn with them) and
	// the heading that follows from them. As in Recoil, a feature that moves
	// afterwards is put back along the ground normal (not upright ones) or
	// keeps its up vector, with front and right from the heading.
	// (`spin`: it was ForcedSpin, not Euler angles; only the sync log tells them apart)
	bool SetFeatureDirVectors(int featureId, const Vec3& front, const Vec3& right, const Vec3& up, int16_t heading SYNC_ONLY(, bool spin = false));
	// CSolidObject::midPos / aimPos
	Vec3 GetUnitMidPos(int unitId) const;
	Vec3 GetFeatureMidPos(int featureId) const;   // CSolidObject::midPos (a feature's aimPos is the same)
	Vec3 GetUnitAimPos(int unitId) const;
	// CGameHelper::GetClosestEnemyUnitNoLosTest (cylinder or sphere distance);
	// unit id or -1; `checkSightDist`: only units whose own sight reaches here;
	// with `losTest` it is GetClosestEnemyUnit: only units in LOS or radar
	int GetClosestEnemyUnitNoLosTest(int excludeUnit, const Vec3& pos, float searchRadius, int searchAllyteam, bool sphereDistTest,
	                                 bool checkSightDist = false, bool losTest = false);
	// Spring.SetFeatureBlocking's crushable and blockHeightChanges, and
	// Spring.SetFeatureMoveCtrl's velocity and movement masks for x and z
	// (CFeature::MoveCtrl; a feature always moves along y)
	bool SetFeatureSolidState(int featureId, bool crushable, bool blockHeightChanges);
	bool SetFeatureMoveMasks(int featureId, bool velocityXZ, bool movementXZ);
	// Spring.UnitWeaponHoldFire(unit, weaponNum): CWeapon::DropCurrentTarget
	// (`weaponNum` counts from 0)
	bool UnitWeaponHoldFire(int unitId, int weaponNum);
	// Spring.SetUnitBlocking's seventh argument: whether the ground under the
	// unit's footprint is kept from changing (a structure: yes, by default;
	// then a crater goes round it and lifts or lowers it whole).
	bool SetUnitBlockHeightChanges(int unitId, bool block);
	// BAR's tree rule for a tree that took `damage` at least its health (what
	// its gfx_tree_feller gadget does in FeaturePreDamaged; see features.cpp):
	// it stops blocking, falls and is removed later. False when the feature is
	// not a tree or is falling already.
	bool FellTree(int featureId, float damage);
	// What happened since the last call, in order (for clients and traces).
	std::vector<CombatEvent> TakeCombatEvents();
	// A light or distortion a unit script called for (COB `call-script lua_UnitScriptLight` /
	// `lua_UnitScriptDistortion`, BAR's gfx_unit_script_lights) in the default profile, where
	// the call is not handed to Lua (the exact profile's goes to Lua and its unsynced half):
	// for a client to draw (FX-26). Not synced, not hashed; at most the last 4,096 kept.
	struct ScriptFx { int unit = -1; int index = 0; int param = 0; bool distortion = false; };
	std::vector<ScriptFx> TakeScriptFx();
	// Everything in flight, in the engine's update order.
	const std::vector<Projectile>& Projectiles() const { return projectiles_; }
	const Projectile* FindProjectile(int projectileId) const;   // nullptr: gone
	// CUnit::stockpileWeapon: the unit's last weapon that stockpiles, or nullptr
	Weapon* StockpileWeapon(Unit& u);
	const Weapon* StockpileWeapon(const Unit& u) const;
	// Spring.SetProjectilePosition / SetProjectileVelocity (the velocity is
	// clamped to MAX_UNIT_SPEED per axis; direction and speed follow it) /
	// SetProjectileCollision (CProjectile::Collision(): it explodes where it
	// is) / DeleteProjectile (CProjectile::Delete()). False for an id not in flight.
	bool SetProjectilePosition(int projectileId, const Vec3& pos);
	bool SetProjectileVelocity(int projectileId, const Vec3& vel);
	bool SetProjectileCollision(int projectileId);
	// (projectile_control.cpp)
	bool SetProjectileTimeToLive(int projectileId, int ttl);
	bool SetProjectileGravity(int projectileId, float gravity);
	bool SetProjectileMoveControl(int projectileId, bool on);
	bool SetProjectileTargetObject(int projectileId, int unitId, int targetProjectileId);   // -1: none
	bool SetProjectileTargetPos(int projectileId, const Vec3& pos);
	// SIM-WEAP: LuaSyncedCtrl SetProjectileIgnoreTrackingError,
	// SetProjectileIsIntercepted, UnitWeaponFire (weaponNum from 0)
	bool SetProjectileIgnoreTrackingError(int projectileId, bool ignore);
	bool SetProjectileIsIntercepted(int projectileId, bool intercepted);
	bool UnitWeaponFire(int unitId, int weaponNum);
	bool DeleteProjectile(int projectileId);
	// For a recorder that samples as a Recoil widget does (in its GameFrame,
	// after the gadgets' GameFrame of the same frame): a copy of
	// Projectiles() as they stood in the last Step right after the
	// listener's (and the D-gun stand-in's) GameFrame, before anything was
	// simulated. Not synced state; empty unless switched on.
	void KeepFrameStartProjectiles(bool on) { keepFrameStartProjectiles_ = on; }
	// Called at the same point of every Step (for the same kind of recorder).
	void SetFrameStartHook(std::function<void()> hook) { frameStartHook_ = std::move(hook); }
	const std::vector<Projectile>& FrameStartProjectiles() const { return frameStartProjectiles_; }
	// The map's hardness and each terrain type's (mapinfo: maphardness,
	// terrainTypes[i].hardness): how deep an explosion digs. Default 100 and 1.
	void SetMapHardness(float mapHardness, const std::vector<float>& terrainTypeHardness);
	// modrules "damage.debris", experience scales (BAR: 0; 0.3, 0, 2.5, 1.25)
	struct CombatRules {
		float debrisDamage = 0.0f;
		float expMultiplier = 0.3f;
		float expPowerScale = 0.0f;
		float expHealthScale = 2.5f;
		float expReloadScale = 1.25f;
		float expGrade = 0.0f;
		bool allowUnitCollisionDamage = true;
		bool mapDamage = true;
		// modrules "fireAtDead" (BAR: both false)
		bool fireAtKilled = false;
		bool fireAtCrashing = false;
	};
	void SetCombatRules(const CombatRules& rules) { combatRules_ = rules; }
	const CombatRules& GetCombatRules() const { return combatRules_; }

	// ---- line of sight, radar, cloak (los_map.cpp, los_handler.cpp,
	// unit_los.cpp, cloak.cpp; types in barsim/los_handler.h) ----
	// Without EnableLos the sim is as it was before line of sight existed:
	// every unit is in sight of every ally team and nothing below costs or
	// hashes anything. EnableLos builds the seven sensor maps per ally team
	// (Recoil's CLosHandler::Init) and puts every existing unit on them at
	// the next frame. Ally teams must be 0 .. config.numAllyTeams - 1 (one
	// appearing later is added). False when it is already on.
	bool EnableLos(const LosConfig& config);
	bool LosEnabled() const { return los_.enabled; }
	const LosHandler& Los() const { return los_; }
	// sensor_defs.json (sim/oracle/export_sensor_defs.py), or one definition.
	// Before the units they are for are created.
	bool LoadSensorDefsJsonText(std::string_view text, std::string& error);
	void SetSensorDef(int unitDefId, const SensorDef& def) { los_.sensorDefs[unitDefId] = def; }
	SensorDef SensorDefOf(const UnitDef& ud) const;
	// THE visibility interface. CUnit::losStatus[allyTeam]: LOS_INLOS,
	// LOS_INRADAR, LOS_PREVLOS, LOS_CONTRADAR, and in the high four bits the
	// masks Lua set. All four state bits when line of sight is off.
	unsigned UnitLosStatus(const Unit& unit, int allyTeam) const;
	// "does this ally team see the unit": allied, or any of `mask` set
	bool UnitVisibleTo(int allyTeam, const Unit& unit, unsigned mask = LOS_INLOS) const {
		return AlliedAllyTeams(allyTeam, unit.allyTeam) || (UnitLosStatus(unit, allyTeam) & mask) != 0;
	}
	// CLosHandler::InLos / InAirLos / InRadar / InJammer for a position and
	// for a unit (cloak, stealth, water and jammers apply to units)
	bool IsPosInLos(const Vec3& pos, int allyTeam) const;
	bool IsPosInAirLos(const Vec3& pos, int allyTeam) const;
	bool IsPosInRadar(const Vec3& pos, int allyTeam) const;
	bool IsPosInJammer(const Vec3& pos, int allyTeam) const;
	bool IsUnitInLos(const Unit& unit, int allyTeam) const;
	bool IsUnitInAirLos(const Unit& unit, int allyTeam) const;
	bool IsUnitInRadar(const Unit& unit, int allyTeam) const;
	bool IsUnitInSonarJammer(const Unit& unit, int allyTeam) const;
	bool IsUnitInJammer(const Unit& unit, int allyTeam) const;
	// CUnit::GetErrorVector / GetErrorPos: where the ally team believes the
	// unit is (its midpoint, or aim point, off by the radar error unless it
	// is in sight, allied, or a ghosted building seen before)
	Vec3 UnitErrorVector(const Unit& unit, int allyTeam) const;
	// CLosHandler::SetGlobalLOS: the ally team sees everything that is not cloaked
	bool SetGlobalLos(int allyTeam, bool on);
	bool GetGlobalLos(int allyTeam) const;
	// Spring.SetUnitLosMask / SetUnitLosState (four bits each), SetUnitPosErrorParams' bit
	bool SetUnitLosMask(int unitId, int allyTeam, unsigned mask);
	bool SetUnitLosState(int unitId, int allyTeam, unsigned state);
	// Spring.SetUnitSensorRadius: `type` is an ILosType::LosType; the radius is
	// in elmos and clamped; the new value is returned through `radius`
	bool SetUnitSensorRadius(int unitId, int type, int& radius);
	int GetUnitSensorRadius(int unitId, int type) const;
	// Spring.SetUnitCloak(unit, cloak, decloakDistance): wantCloak, and the
	// distance when `decloakDistance` > 0 (a negative one takes the definition's)
	bool SetUnitCloak(int unitId, bool wantCloak, const float* decloakDistance = nullptr);
	bool SetUnitStealth(int unitId, bool stealth);
	bool SetUnitSonarStealth(int unitId, bool sonarStealth);
	bool SetUnitSeismicSignature(int unitId, float signature);
	bool SetUnitAlwaysVisible(int unitId, bool alwaysVisible);
	bool SetUnitLeavesGhost(int unitId, bool leavesGhost);
	// CLosHandler's radar error sizes (per ally team; halved by each switched-on
	// targeting facility) and their base
	float GetAllyTeamRadarErrorSize(int allyTeam) const;
	bool SetAllyTeamRadarErrorSize(int allyTeam, float size);
	float GetBaseRadarErrorSize() const { return los_.baseRadarErrorSize; }
	float GetBaseRadarErrorMult() const { return los_.baseRadarErrorMult; }
	void SetBaseRadarError(float size, float mult);
	// Spring.SetUnitPosErrorParams (null: unchanged) and the per-ally-team bit
	// that switches the error off; Spring.AddUnitSeismicPing
	bool SetUnitPosErrorParams(int unitId, const Vec3* vector, const Vec3* delta, const int* nextUpdate, int allyTeam = -1,
	                           const bool* bit = nullptr);
	bool GetUnitPosErrorBit(int unitId, int allyTeam) const;
	bool AddUnitSeismicPing(int unitId, float pingSize);
	// CUnit::ScriptDecloak: what firing, building and Lua do to a cloaked unit
	bool UnitScriptDecloak(int unitId, int objectUnitId = -1, int weaponNum = -1);
	// enter / leave / cloak / seismic events since the last call, in order
	std::vector<LosEvent> TakeLosEvents();
	// For a client's fog of war: one byte per square of the LOS map (width x
	// height squares of squareElmos elmos; BAR: 128 x 128 of 64 on a 1024-square
	// map), LOS_GRID_* bits, and a number that changes whenever the grid may
	// have. False while line of sight is off (show everything).
	enum : uint8_t { LOS_GRID_LOS = 1, LOS_GRID_AIRLOS = 2, LOS_GRID_RADAR = 4, LOS_GRID_JAMMED = 8 };
	bool LosGridSize(int& width, int& height, int& squareElmos) const;
	bool GetLosGrid(int allyTeam, std::vector<uint8_t>& out, int& width, int& height) const;
	uint32_t LosGridRevision(int allyTeam) const;
	// What an ally team knows of a unit: draw it (inLos), draw a radar dot at
	// `pos` (inRadar, not inLos; with its icon when `typed`), keep a building's
	// ghost (`ghost`), or nothing. `pos` is the unit's midpoint as the ally
	// team believes it (CUnit::GetErrorPos). Everything true, `pos` exact,
	// while line of sight is off or for an allied unit.
	struct UnitVisibility {
		bool inLos = true, inRadar = true, prevLos = true, contRadar = true, typed = true, ghost = false, cloaked = false;
		Vec3 pos;
	};
	bool GetUnitVisibility(int unitId, int allyTeam, UnitVisibility& out) const;

	// Teams are their own ally team unless set otherwise. Only before units of
	// that team exist.
	bool SetAllyTeam(int team, int allyTeam);
	// Makes the next Step() simulate `frame`. Only before the first Step().
	bool SetStartFrame(int frame);

	// Advances the world by one frame (1/30 s): the systems below, in order.
	void Step();
	// The frame's systems (barsim/systems.h): what each reads and writes, how it may
	// run, whether it calls scripts or draws random numbers, where it is in Recoil's
	// CGame::SimFrame. SystemsText(): the list, a line each, in order.
	static constexpr size_t SYSTEM_COUNT = 33;
	static const SystemInfo& SystemAt(size_t index);
	static std::string SystemsText();
	// A check build's (-DBARSIM_CHECK_SYSTEMS=ON) record: per system and section, the
	// sampled frames on which the section changed, declared or not; empty otherwise.
	std::string SystemsCheckReport() const;
	int SystemsUndeclaredWrites() const;        // changes of undeclared sections outside scripts
	// For measuring: told after each system of a step (its index in SystemAt).
	void SetSystemDone(void (*done)(void* data, size_t system), void* data) { systemDone_ = done; systemDoneData_ = data; }
	// How many threads a step may use (1, the default: the caller's only). The
	// results are the same with any number, and on any machine.
	void SetThreads(int n) { workers_.SetThreads(n); }
	int Threads() const { return workers_.Threads(); }
	WorkerPool& Workers() { return workers_; }   // (measurements: WorkerPool::SetClock)
	void SetThreadJitter(uint32_t seed) { workers_.SetJitter(seed); }   // tests: every block of work waits a random while
	// For replaying a recording that starts mid-match: runs `frames` frames of
	// what a match does while no unit acts (the path manager's queued quad-tree
	// updates and the feature update, in Step()'s order), counting frames like
	// Step() does. Only before the first Step(). A match that starts at frame 0
	// needs none of this: Step() does the same.
	bool AdvanceIdleFrames(int frames);
	// Blocks of the pathfinder's quad trees still waiting to be brought up to
	// date, summed over the move classes (QTPFS's damage queues).
	int QueuedPathUpdates() const { return pathLayers_.GetNumQueuedUpdates(); }
	// Features in the update queue (falling, or just created or disturbed).
	size_t UpdatingFeatureCount() const { return updateFeatures_.size(); }

	int Frame() const { return frame_; }
	const Map& GetMap() const { return map_; }
	const DefTable& Defs() const { return defs_; }
	const GameRules& Rules() const { return rules_; }
	// The blocking map: structures and features, per square.
	const PathFinder& Blocking() const { return path_; }
	// The pathfinder's quad trees, one per move class. FinalizePathing() brings
	// them up to date with everything placed so far (Recoil does this once
	// when a match has loaded); the first Step() calls it if nobody has.
	qtpfs::NodeLayers& PathLayers() { return pathLayers_; }
	void FinalizePathing();
	bool PathingFinalized() const { return pathingFinalized_; }
	// The path manager: every unit's route requests go through it.
	qtpfs::PathManager& Paths() { return pathManager_; }
	const qtpfs::PathManager& Paths() const { return pathManager_; }
	// Shared paths for groups (group_path.h), an option of a match: not Recoil's, off
	// by default, and the same for every player of it (it changes results, and is in
	// what a replay or a saved game is played again with). Before the first step;
	// false, and nothing changed, afterwards.
	bool SetGroupPaths(bool on);
	bool GroupPaths() const { return pathManager_.GetGroupPaths() != nullptr; }
	// Where their work went, as JSON; "{}" when off. Not state.
	std::string GroupPathReport() const;
	// The waypoints of the path the unit is following (what Recoil's
	// Spring.GetUnitEstimatedPath returns); empty when it has none.
	void GetUnitPathWayPoints(int unitId, std::vector<Vec3>& points) const;
	const Unit* GetUnit(int unitId) const;
	// Live unit ids in ascending order.
	std::vector<int> UnitIds() const;
	size_t UnitCount() const { return active_.size(); }
	// Live unit ids in creation order (CUnitHandler::activeUnits; a deleted
	// unit leaves without disturbing the order): what Spring.GetAllUnits lists.
	const std::vector<int>& ActiveUnits() const { return active_; }

	// ---- economy (team.cpp, economy.cpp, extractor.cpp) ----
	// A team exists once it has been set up through one of these or owns a
	// unit. A new team starts as Recoil's CTeam does: nothing in store, a
	// storage of 1,000,000 each (BAR's own start values come from a gadget).
	bool AddTeam(int team);
	const Team* GetTeam(int team) const;
	// Ids of the teams that exist, ascending.
	std::vector<int> TeamIds() const;
	int AllyTeamOf(int team) const;
	// What Spring.SetTeamResource does: "m"/"e" set the current amount (never
	// above storage), "ms"/"es" the storage.
	bool SetTeamResource(int team, std::string_view what, float value);
	bool SetTeamShareLevel(int team, std::string_view what, float level);
	bool AddTeamResource(int team, std::string_view what, float amount);
	bool UseTeamResource(int team, std::string_view what, float amount);
	// Replaces a team's whole resource state (replaying a recorded match).
	bool SetTeamState(int team, const Team& state);
	// CUnitHandler::CanBuildUnit: the team's limit, then the definition's
	bool CanBuildUnit(int defId, int team) const;
	// CTeam::maxUnits: how many units the team may have, counting from a
	// unit's creation as a build frame to its deletion. At the limit a
	// builder that has reached its site keeps its build order and waits, a
	// factory keeps its queue entry and waits (CBuilderCAI::ExecuteBuildCmd,
	// CFactory::QueueBuild). Recoil gives every team min(the MaxUnits mod
	// option, 32000 / number of teams); the default here is 32000. A
	// definition's own limit (UnitDef::maxThisUnit) cancels the builder's
	// order and drops the factory's entry instead.
	bool SetTeamMaxUnits(int team, int maxUnits);
	// ---- the end of a match (team.cpp) ----
	// CTeam::Died (Spring.KillTeam): the listener hears TeamDied, the team's
	// unit limit goes to its living allies (CTeamHandler::
	// UpdateTeamUnitLimitsOnDeath: none left, so the dead team builds nothing
	// more) and the team is dead. Its units stay: what becomes of them is the
	// game's business (BAR's gadgets blow them up over the next seconds). False
	// for an unknown or already dead team. `gaiaTeam` (>= 0) never dies.
	bool KillTeam(int team, int gaiaTeam = -1);
	// CGame::GameEnd (Spring.GameOver): the match is decided. Only the first
	// call counts; the listener hears GameOver. The simulation goes on as
	// before (Recoil keeps simulating too).
	bool GameOver(const std::vector<int>& winningAllyTeams);
	// The result a client reads: `over` once GameOver was called, on which
	// frame, and the winning ally teams (empty = undecided).
	// `teamDeaths` lists the teams that died so far, in order. `atFrameStart`
	// says the call came from the listener's GameFrame (a gadget's
	// GameFrame), before the frame was simulated: a recorder that reads the
	// state between frames sees such an event a frame earlier than one that
	// happens while the frame is simulated.
	struct TeamDeath {
		int team = -1;
		int frame = -1;
		bool atFrameStart = false;
	};
	struct GameResult {
		bool over = false;
		int frame = -1;
		bool atFrameStart = false;
		std::vector<int> winningAllyTeams;
		std::vector<TeamDeath> teamDeaths;
	};
	const GameResult& GetGameResult() const { return gameResult_; }

	// The metal map: amount per metal square (two heightmap squares wide),
	// (mapx/2) * (mapy/2) values. Only before any unit exists.
	bool SetMetalMap(std::vector<float> amounts);
	const MetalMap& GetMetalMap() const { return metalMap_; }
	void SetMetalAmount(int x, int z, float amount);
	// The map's maxMetal (mapinfo.lua): the step of the metal map, which holds
	// 0 to 255 steps per square. Once set, SetMetalAmount rounds down to it as
	// Recoil does. Angel Crossing: 1.15.
	void SetMaxMetal(float maxMetal) { metalMap_.SetMetalScale(maxMetal); }
	// Overrides the extractor radius the definitions were exported with.
	void SetExtractorRadius(float radius) { rules_.extractorRadius = radius; }
	// Tidal strength is a map constant. Wind: minimum and maximum strength;
	// the direction and strength wander between them, driven by the synced
	// random stream (Recoil's values when the stream and the start vector are
	// the engine's, see SetWindVector). Without SetWind there is none.
	void SetTidal(float strength) { env_.curTidalStrength = strength; }
	void SetWind(float minStrength, float maxStrength);
	// The wind vector the match starts with, as Spring.GetWind gives it before
	// frame 0 (SetWind draws a direction from the synced stream; Recoil's is
	// drawn before the match seeds the stream, so a host replaying a match
	// gives the engine's here). After SetWind, before the first frame.
	void SetWindVector(float x, float z);
	// Sets the wind strength generators see during the next Step(). For
	// replaying a recorded match's wind frame by frame on a sim without wind
	// of its own (with SetWind active the end of that Step overwrites it).
	void ForceWindStrength(float strength) { env_.curWindStrength = strength; }
	const EnvResourceState& Env() const { return env_; }
	// Spring.MoveCtrl.SetAirMoveTypeData / SetGunshipMoveTypeData: one member
	// of the aircraft's mover by name (AMoveType::SetMemberValue); false for a
	// name the mover does not have
	bool SetAirMoveTypeNumber(int unitId, std::string_view key, float value);
	bool SetAirMoveTypeBool(int unitId, std::string_view key, bool value);
	// Spring.SetUnitCrashing: a flying aircraft starts to crash, a crashing one flies on
	bool SetUnitCrashing(int unitId, bool crash);
	// what aircraft fly over (Spring.GetSmoothMeshHeight: SmoothHeightMesh::GetHeight)
	const SmoothHeightMesh& SmoothMesh() const { return smoothGround_; }

	// Kills a unit the way Recoil does: it is marked dead now and deleted at
	// the start of the next frame's unit update (it still gets that frame's
	// slow update if it is its turn). With no unit scripts yet the death
	// sequence is always instant. DestroyUnit removes it on the spot instead.
	bool KillUnit(int unitId, bool selfDestruct = false, bool reclaimed = true);
	// Script-style access to one unit (Spring.SetUnitResourcing with the
	// engine's three-letter names "uum", "cme", ...; Spring.AddUnitResource,
	// Spring.UseUnitResource with "m" or "e").
	bool SetUnitResourcing(int unitId, std::string_view name, float value);
	bool AddUnitResource(int unitId, std::string_view what, float amount);
	bool UseUnitResource(int unitId, std::string_view what, float amount);
	// A combined use-and-add for one unit (CUnit::IssueResourceOrder): what
	// reclaim, repair and resurrect steps go through. `order` is changed to
	// what was actually dispatched.
	bool IssueUnitResourceOrder(int unitId, SResourceOrder* order);
	// CUnit::TurnIntoNanoframe: the unit counts as being built again; its
	// storage leaves the team, an extractor gives up its area, and it makes
	// and uses nothing until FinishUnit (CUnit::FinishedBuilding).
	bool TurnIntoNanoframe(int unitId);
	bool FinishUnit(int unitId);
	// Spring.SetUnitHealth{build}: CUnit::buildProgress alone.
	bool SetUnitBuildProgress(int unitId, float progress);

	// 64-bit digest of all synced state. Equal hashes on every frame are what
	// lockstep multiplayer and replays rely on.
	// How it is made, and what the versions are: barsim/state_hash.h. Digests of
	// parts that rarely change (a unit's pieces, the smooth mesh) are kept from one
	// hash to the next; every STATE_HASH_FULL_EVERY frames, and with `full`, they are
	// made anew and compared, and StateHashFaults counts those that were wrong (the
	// hash is of the new ones). Not for two threads at once.
	static constexpr int STATE_HASH_FULL_EVERY = 30;
	uint64_t StateHash(uint32_t version = STATE_HASH_VERSION, bool full = false) const;
	int StateHashFaults() const { return hashFaults_; }
	// The sections' digests of the last STATE_HASH_RING hashes (version 2), the newest
	// first; off the wire. When a match comes apart each machine keeps its own, and the
	// two files side by side say which part differed, and from which frame on.
	static constexpr size_t STATE_HASH_RING = 16;
	std::vector<HashSections> StateHashHistory() const;
	std::string StateHashReport() const;       // the same as text, a line each
	// Each unit's own digest, and those of its parts (body, orders, mover, construction,
	// command ai, air and transport, weapons, factory and blocking), now; off the wire. Two
	// machines' reports of one frame side by side say which unit came apart, and in what.
	struct UnitDigest {
		int id = -1, team = -1;
		std::string def;
		uint64_t digest = 0;
		Vec3 pos;
		float health = 0.0f;
		std::vector<std::pair<const char*, uint64_t>> parts;
	};
	std::vector<UnitDigest> UnitDigests() const;
	std::string UnitReport() const;            // the same as text, a line a unit

	// ---- synced random numbers (synced_rng.cpp, barsim/synced_rng.h) ----
	// The sim's one stream is Recoil's gsRNG. Seeds it as Recoil does when a
	// match starts and moves `skip` generator steps on: a host replaying a
	// recording that begins mid-match passes the position the engine's stream
	// was at (sim/oracle/rng_dump.py reads it from the engine's /DumpRNG file).
	// Without this call the stream starts from Recoil's default seed.
	void SetSyncedRandomSeed(uint64_t seed, uint64_t skip = 0);
	// Generator steps since the stream was seeded: equal positions on every
	// frame mean every draw of the match so far was Recoil's.
	uint64_t SyncedRandomPosition() const { return rng_.steps; }
	uint64_t SyncedRandomSeed() const { return rng_.seed; }
	// The stream itself, for a host that stands in for something that draws
	// from it (a gadget's math.random: SyncedRNG::LuaRandom).
	SyncedRNG& SyncedRandom() { return rng_; }
	// Spring.SetUnitHealth(unit, {paralyze = value}): sets a unit's paralysis
	// damage; above its maximum health (mod rule paralyzeOnMaxHealth) the unit
	// is stunned, a negative value ends the stun. A stunned unit's slow update
	// only lets the damage wear off, and its weapons are not updated (so draw
	// nothing). BAR's game_initial_spawn gadget stuns every commander for its
	// first 75 frames this way.
	bool SetUnitParalyzeDamage(int unitId, float value);
	// For replaying a recording that starts mid-match, with AdvanceIdleFrames:
	// one frame of what the units draw from the synced stream while they
	// stand idle (the slow-update round's position error and weapon draws,
	// each weapon's error vector), in Step()'s order and on the frame number
	// AdvanceIdleFrames last counted up to. Only before the first Step().
	bool AdvanceIdleUnitDraws();

	// --- unit scripts (sim_scripts.cpp) ---------------------------------------
	// Gives the sim BAR's COB scripts and model piece trees. Units created
	// afterwards get a script (a COB instance when their definition names a
	// .cob file the library has, a null script otherwise) and Create runs, as
	// in CUnit::PostInit. Without a library no unit has a script and the sim
	// behaves, and hashes, exactly as it does without this code.
	void SetScriptLibrary(std::shared_ptr<ScriptLibrary> library);
	UnitScriptEngine& Scripts() { return scripts_; }
	const UnitScriptEngine& Scripts() const { return scripts_; }
	// The unit's script, or null when it has none (no library loaded).
	CUnitScript* UnitScript(int unitId) { return scripts_.GetScript(unitId); }
	// A listener is about to be asked about a weapon's target. True: not now; the weapon
	// will be back, once whatever waits is through (SettleTargeting).
	bool AskLater() {
		if (!notAsking_) return false;
		return askLater_ = true;
	}
	// To be called before anything changes what a weapon looks at to choose its target
	// (slow_targets.cpp); costs nothing but in the middle of a slice of slow updates.
	// `places`: where something is may change, or what is there grow (PassersBy).
	void SettleTargeting(bool places = true) {
		++targetingEpoch_;
		if (places) ++placesEpoch_;
		if (!waitingWeapons_.empty()) RunWaitingWeapons();
	}
	// Spring.UnitScript.CreateScript: a host's own script (a Lua unit script)
	// takes the place of the unit's. The stand-ins for BAR's Lua scripts
	// (builder.cpp "Lua commander", factory.cpp UnitDef::scriptedFactory) stop for
	// this unit. Null when the unit or its script does not exist.
	CUnitScript* ReplaceUnitScript(int unitId, std::unique_ptr<CUnitScript> script);
	// Where a script piece is in the world right now (what CFactory::CalcBuildPos
	// and a builder's nano piece lookup need). False for an unknown unit or piece.
	bool GetUnitPieceWorldPos(int unitId, int scriptPiece, Vec3& out);
	// Runs only the script engine for `frames` frames: units recorded in a
	// match that had been alive for a while start with scripts that old.
	void AdvanceScripts(int frames);

	// ==== lane L (SIM-LUA, claude/sim-lua): what the synced Lua API of sim/lua
	// sets and asks that the sections above do not have. Three blocks, one per
	// file; other lanes add theirs elsewhere. ====
	// -- terrain (lua_api_terrain.cpp): heightmap, original heightmap, smooth
	// mesh, terrain types, building mask --
	// mapDamage->Disabled(): the heightmap writers do nothing (no map damage)
	bool LuaMapDamageDisabled() const { return !combatRules_.mapDamage; }
	// CReadMap::SetHeight / AddHeight / SetOriginalHeight / AddOriginalHeight on
	// corner `idx` ((mapx + 1) * z + x), and CBasicMapDamage::RecalcArea over
	// heightmap squares; what Spring.LevelHeightMap and the rest do
	void LuaSetCornerHeight(int idx, float height) { SetHeight(idx, height); }
	void LuaAddCornerHeight(int idx, float amount) { AddHeight(idx, amount); }
	void LuaSetOriginalHeight(int idx, float height, bool add);
	// CReadMap::GetMapFileHeightMapSynced: the heights the map file had (what
	// the original heightmap was before Lua first changed it)
	float MapFileCornerHeight(int idx) const;
	void LuaRecalcArea(int x1, int x2, int z1, int z2) { RecalcArea(x1, x2, z1, z2); }
	// CGround::GetOrigHeight: the original heightmap, interpolated as HeightReal
	float GroundOrigHeight(float x, float z) const;
	// SmoothHeightMesh::SetHeight / AddHeight (`add`) on sample `idx`
	// (GetMaxX() * z + x) and MakeSmoothMesh
	bool LuaSetSmoothMeshHeight(int idx, float height, bool add);
	void LuaRebuildSmoothMesh();
	// Spring.SetMapSquareTerrainType: the type of the type-map square holding
	// heightmap square (hx, hz); returns the old one
	int LuaSetSquareTerrainType(int hx, int hz, int type);
	// Spring.SetTerrainTypeData: null = keep. Hardness reaches the crater code
	// (TerrainTypeHardnessChanged), speeds the pathfinder (TerrainTypeSpeedModChanged).
	struct TerrainTypeData {
		const float* tankSpeed = nullptr;
		const float* kbotSpeed = nullptr;
		const float* hoverSpeed = nullptr;
		const float* shipSpeed = nullptr;
		const float* hardness = nullptr;
		const bool* receiveTracks = nullptr;
		const std::string* name = nullptr;
	};
	bool LuaSetTerrainTypeData(int tti, const TerrainTypeData& data);
	// what the map does not give the core (mapinfo terrainTypes[i].name and
	// receiveTracks): "" and true unless Lua set them
	std::string TerrainTypeName(int tti) const;
	bool TerrainTypeReceiveTracks(int tti) const;
	// BuildingMaskMap: one 16-bit mask per type-map square (2 x 2 heightmap
	// squares), 1 everywhere until Lua sets one; a structure may be built on a
	// square only where (mask & UnitDef::buildingMask) == buildingMask (the
	// definitions have no buildingMask tag yet: 1, Recoil's default)
	bool SetSquareBuildingMask(int x, int z, uint16_t mask);
	uint16_t SquareBuildingMask(int x, int z) const;
	// EnvResourceHandler::LoadWind as Spring.SetWind calls it: always draws a
	// new direction from the synced stream (Sim::SetWind skips that without wind)
	void LuaLoadWind(float minStrength, float maxStrength);
	// CGround::LineGroundWaterCol (synced): the distance along `dir` to the
	// ground (or the water plane, with `testWater`), -1 for none
	float LineGroundWaterCol(const Vec3& pos, const Vec3& dir, float len, bool testWater) const;
	// -- MoveCtrl (script_move.cpp): CScriptMoveType's settings --
	// CScriptMoveType's members beyond the velocity (Spring.MoveCtrl.Set*). A
	// unit under MoveCtrl that never had one set moves as it always did
	// (UpdateScriptMove: extrapolate, nothing else); from the first one on it
	// runs the whole of CScriptMoveType::Update. Enable and Disable start
	// afresh, as Recoil makes a new CScriptMoveType each time.
	struct ScriptMoveSettings {
		Vec3 relVel, rot, rotVel;
		Vec3 mins{-1.0e9f, -1.0e9f, -1.0e9f};
		Vec3 maxs{+1.0e9f, +1.0e9f, +1.0e9f};
		int tag = 0;
		int progressState = 0;          // AMoveType::ProgressState: 0 Done, 1 Active, 2 Failed
		float drag = 0.0f, groundOffset = 0.0f, gravityFactor = 0.0f, windFactor = 0.0f;
		bool extrapolate = true, useRelVel = false, useRotVel = false;
		bool trackSlope = false, trackGround = false, trackLimits = false;
		bool noBlocking = false, groundStop = false, limitsStop = false;
		int scriptNotify = 0;           // 0 HitNothing, 1 HitGround, 2 HitLimit
		Vec3 oldPos;                    // AMoveType::oldPos
	};
	// The settings of a unit under MoveCtrl, made on first use; null when the
	// unit does not exist or is not under MoveCtrl. Find does not make them.
	ScriptMoveSettings* UnitMoveCtrlSettings(int unitId);
	const ScriptMoveSettings* FindUnitMoveCtrlSettings(int unitId) const;
	// CScriptMoveType::SetPosition, SetRotation (SetDirVectorsEuler),
	// SetRelativeVelocity, SetRotationVelocity, SetHeading, SetNoBlocking
	bool SetUnitMoveCtrlPosition(int unitId, const Vec3& pos);
	bool SetUnitMoveCtrlRotation(int unitId, const Vec3& rot);
	bool SetUnitMoveCtrlRelativeVelocity(int unitId, const Vec3& relVel);
	bool SetUnitMoveCtrlRotationVelocity(int unitId, const Vec3& rotVel);
	bool SetUnitMoveCtrlHeading(int unitId, int16_t heading);
	bool SetUnitMoveCtrlNoBlocking(int unitId, bool noBlocking);
	// Spring.MoveCtrl.SetGroundMoveTypeData, one key (CGroundMoveType::
	// SetMemberValue, AMoveType's members first): a number or a boolean, as Lua
	// gave it. 0: no such member; 1: set; 2: Recoil has it, the Sim's ground
	// mover has nothing that reads it (counted as set, as in Recoil).
	bool HasGroundMoveType(int unitId) const;
	int SetGroundMoveTypeValue(int unitId, std::string_view key, const float* number, const bool* boolean);
	// Spring.MoveCtrl.SetMoveDef: the unit's MoveDef (index into Defs().moveDefs);
	// its ground mover stops first. False for a unit without one.
	bool SetUnitMoveDef(int unitId, int moveDefIndex);
	int MoveDefIndexByName(std::string_view name) const;   // -1: none
	// -- units, features, projectiles (lua_api_objects.cpp) --
	// Spring.SetAlly: CTeamHandler::SetAlly(first, second, ally), one direction
	// only; AllyTeamsAllied is CTeamHandler::Ally (what the sim's own tests use)
	void SetAllyTeamAlly(int firstAllyTeam, int secondAllyTeam, bool ally);
	bool AllyTeamsAllied(int a, int b) const { return AlliedAllyTeams(a, b); }
	// Spring.SetUnitPosition (CUnit / CBuilding::ForcedMove), SetUnitHeadingAndUpDir
	bool SetUnitPosition(int unitId, const Vec3& pos);
	bool SetUnitHeadingAndUpDir(int unitId, int16_t heading, const Vec3& up);
	// Spring.SetUnitCosts (null: kept) and CUnit::buildTime / cost as the Sim
	// uses them (the definition's unless Lua set them)
	bool SetUnitCosts(int unitId, const float* buildTime, const float* metalCost, const float* energyCost);
	float UnitBuildTime(const Unit& u) const;
	float UnitMetalCost(const Unit& u) const;
	float UnitEnergyCost(const Unit& u) const;
	bool SetUnitMaxHealth(int unitId, float maxHealth);
	bool SetUnitStorage(int unitId, const SResourcePack& storage);           // CUnit::SetStorage
	bool SetUnitMetalExtraction(int unitId, float depth, const float* range);  // false: not an extractor
	bool SetUnitHarvestStorage(int unitId, const SResourcePack& harvested, const SResourcePack& harvestStorage);
	bool SetUnitBuildParams(int unitId, const float* buildDistance, const bool* range3D);   // false: not a CBuilder
	bool SetUnitFlanking(int unitId, const int* mode, const Vec3* dir, const float* moveFactor, const float* minDamage, const float* maxDamage);
	bool SetUnitBuildeeRadius(int unitId, float radius);
	bool SetUnitUseAirLos(int unitId, bool useAirLos);
	// CSolidObject::physicalState (PSTATE_BIT_*; -1: no unit) / SetPhysicalStateBit
	int GetUnitPhysicalState(int unitId) const;
	bool SetUnitPhysicalStateBit(int unitId, int bits);
	// Spring.SetUnitMoveGoal (moveType->StartMoving / StartMovingRaw), SetUnitLandGoal
	// (-1: no unit, 0: not an aircraft), ClearUnitGoal (StopMoving(.., cancelRaw))
	bool SetUnitMoveGoal(int unitId, const Vec3& pos, float radius, bool raw);
	int SetUnitLandGoal(int unitId, const Vec3& pos, float radiusSq);
	bool ClearUnitGoal(int unitId, bool cancelRaw);
	// Spring.SetFactoryBuggerOff (null: kept; `out`: the values after) and Spring.BuggerOff
	bool SetFactoryBuggerOff(int unitId, const bool* perform, const float* offset, const float* radius, const int* relHeading,
	                         const bool* spherical, const bool* forced, FactoryState* out);
	void LuaBuggerOff(const Vec3& pos, float radius, bool spherical, bool forced, int teamId, int excludeUnit,
	                  const std::vector<int>& excludeDefs);
	bool UnitFinishCommand(int unitId);                  // CCommandAI::FinishCommand when it has orders
	bool ForceUnitCollisionUpdate(int unitId);           // AMoveType::UpdateCollisionMap(true)
	int CreateUnitWreck(int unitId, int wreckLevel, int smokeTime);   // CUnit::CreateWreck: the feature or -1
	bool UnitInBuildStance(int unitId) const;
	float UnitCurrentBuildPower(int unitId) const;       // NanoPieceCache::GetBuildPower
	int GetUnitNearestAlly(int unitId, float range);     // CGameHelper::GetClosestFriendlyUnit
	// features: CFeature::ChangeTeam, CreateWreck, maxHealth, SetMass, fireTime / smokeTime (frames)
	bool TransferFeature(int featureId, int team);
	int CreateFeatureWreck(int featureId, int wreckLevel, int smokeTime);
	bool SetFeatureMaxHealth(int featureId, float maxHealth);
	bool SetFeatureMass(int featureId, float mass);
	bool SetFeatureFireTime(int featureId, int frames);
	bool SetFeatureSmokeTime(int featureId, int frames);
	// projectiles: SetPieceProjectileParams (null: kept; a NaN in spinVec keeps that
	// component). SetProjectileIsIntercepted, UnitWeaponFire: lane W (SIM-WEAP)
	bool SetPieceProjectileParams(int projectileId, const int* explFlags, const float* spinAngle, const float* spinSpeed, const float* spinVec);
	// Listener::UnitUnitCollision / UnitFeatureCollision are recorded and made
	// only while this is on (a Lua host turns it on for Script.SetWatchUnit /
	// SetWatchFeature); off, nothing is recorded
	void SetCollisionCallins(bool on) { collisionCallins_ = on; }
	// a unit's model piece (from 0) hit volume, null without one; CGameHelper::ClosestBuildPos
	const CollisionVolume* GetUnitPieceCollisionVolume(int unitId, int modelPiece);
	Vec3 ClosestBuildPos(int team, int unitDefId, const Vec3& worldPos, float searchRadius, int minDistance, int buildFacing);
	// ==== end of lane L ====

private:
	friend struct SimTestAccess;   // (the tests' way to the functions below)

	// What unit scripts may ask the simulation (sim_scripts.cpp).
	struct ScriptHost : UnitScriptHost {
		Sim* sim = nullptr;
		bool GetUnitInfo(int unitId, ScriptUnitInfo& out) const override;
		float GetGroundHeightReal(float x, float z) const override;
		int GetGameFrame() const override;
		void PieceChanges() override { if (sim != nullptr) sim->SettleTargeting(false); }
		int GetMaxUnits() const override;
		bool CobUnitTeamOfQueried() const override { return sim->EngineAtLeast(kEngine2026_11_06); }
		bool HeadingSignedOffset() const override { return sim->HeadingSignedOffset(); }
		bool AreAllied(int allyTeamA, int allyTeamB) const override;
		uint32_t RandInt(uint32_t n) override;
		bool SetUnitValue(int unitId, int val, int param) override;
		void OnScriptEvent(const ScriptEvent& event) override;
		bool LuaCall(const std::string& name, int unitId, int argCount, int* args) override;
		bool WeaponValue(int unitId, int val, int p1, int p2, int& result) override;
	};
	ScriptHost scriptHost_;
	UnitScriptEngine scripts_;
	void CreateUnitScript(Unit& u);
	void HashScripts(StateSink& sink) const;

	Unit* Find(int unitId);
	// A list from a pool for the duration of a call: the same memory every time
	// instead of an allocation, and safe where the call comes back in (Lua).
	struct ScratchList {
		explicit ScratchList(Sim&) {
			std::vector<std::vector<int>>& pool = Pool();
			if (!pool.empty()) { list.swap(pool.back()); pool.pop_back(); list.clear(); }
		}
		~ScratchList() { Pool().push_back(std::move(list)); }
		ScratchList(const ScratchList&) = delete;
		ScratchList& operator=(const ScratchList&) = delete;
		static std::vector<std::vector<int>>& Pool() {
			static thread_local std::vector<std::vector<int>> pool;
			return pool;
		}
		std::vector<int> list;
	};
	// the ally teams of the active teams, ascending (kept until a team or an
	// ally team changes)
	const std::vector<int>& ActiveAllyTeams();
	std::vector<int> activeAllyTeams_;
	uint64_t activeAllyTeamsKey_ = 0;
	void SlowUpdateUnits();
	int CreateUnitInternal(const UnitDef* ud, int team, const Vec3& pos, bool posOnGround, int16_t heading, int facing,
	                       std::string* error, int requestedId, bool beingBuilt, int builderId);

	// builder_cai.cpp: the order logic (CCommandAI, CMobileCAI, CBuilderCAI)
	bool HasMoreMoveCommands(const Unit& u, bool skipFirstCmd = true) const;
	void ExecuteQueue(Unit& u);                 // commandAI->SlowUpdate()
	void FinishCommand(Unit& u);
	bool IsCommandInMap(const Command& c) const;
	bool AllowedCommand(const Unit& u, const Command& c) const;
	bool GiveCommandReal(Unit& u, const Command& c);
	// CCommandAI::GiveCommand(c) for an order the engine itself gives (a
	// factory's orders for a finished unit): the listener's AllowCommand and
	// UnitCommand (fromSynced), then GiveCommandReal (script_move.cpp)
	bool GiveCommandSynced(Unit& u, const Command& c);
	bool BuilderCAIGiveCommandReal(Unit& u, const Command& c);
	void MobileCAIGiveCommandReal(Unit& u, const Command& c);
	void GiveAllowedCommand(Unit& u, const Command& c);
	bool ExecuteStateCommand(Unit& u, const Command& c);
	bool IsNonQueueingCommand(const Unit& u, int cmdID) const;
	// an order the game's Lua made up: the engine's own ids are all below 1000
	bool IsCustomCommand(int cmdID) const { return cmdID >= 1000 && listener_ != nullptr; }
	void ExecuteInsert(Unit& u, const Command& c);
	void ExecuteRemove(Unit& u, const Command& c);
	int GetCancelQueued(const Command& c, const CommandQueue& q) const;
	int CancelCommands(const Command& c, CommandQueue& q, bool& first);
	bool HasOverlapQueued(const Unit& u, const Command& c) const;
	bool ParseBuildInfo(const Command& c, BuildInfo& bi) const;
	void AddCommandDependency(Unit& u, const Command& c);
	void CommandDependentDied(int refId, const std::vector<int>& ids);
	void MobileCAISlowUpdate(Unit& u);
	void MobileCAIExecute(Unit& u);
	void CommandAISlowUpdate(Unit& u);
	void MobileAutoGenerateTarget(Unit& u);
	void ExecuteMove(Unit& u);
	void ExecuteStop(Unit& u);
	void MobileCAIExecutePatrol(Unit& u);
	void MobileCAIExecuteFight(Unit& u);
	void MobileCAIExecuteGuard(Unit& u);
	void PushOrUpdateReturnFight(Unit& u);
	void StartSlowGuard(Unit& u, float speed);
	void StopSlowGuard(Unit& u);
	void SetGoal(Unit& u, const Vec3& pos, float goalRadius);
	void StopMove(Unit& u);
	void StopMoveAndFinishCommand(Unit& u);
	void BuggerOff(Unit& u, const Vec3& pos, float radius);
	void NonMoving(Unit& u);
	int UpdateTargetLostTimer(Unit& u, int targetUnitID);
	// CUnitLoader::NewCommandAI: a builder that is not a factory, mobile or
	// not (a nano turret), has a CBuilderCAI; other units with a move class a
	// CMobileCAI; factories a CFactoryCAI; the rest a plain CCommandAI
	bool IsBuilderCAI(const Unit& u) const { return u.def->isBuilder && !u.def->isFactory; }
	void BuilderCAISlowUpdate(Unit& u);
	void BuilderCAIExecuteStop(Unit& u);
	void ExecuteBuildCmd(Unit& u);
	void ExecuteRepair(Unit& u);
	void ExecuteReclaim(Unit& u);
	void ExecuteGuard(Unit& u);
	void BuilderCAIExecutePatrol(Unit& u);
	void BuilderCAIExecuteFight(Unit& u);
	bool OutOfImmobileRange(const Unit& u, const Command& cmd) const;
	bool TargetInterceptable(const Unit& u, const Unit& unit, float targetSpeed) const;
	int FindReclaimTarget(Unit& u, const Vec3& pos, float radius, uint8_t cmdopt, unsigned recoptions, float bestStartDist = 1.0e30f);
	bool FindReclaimTargetAndReclaim(Unit& u, const Vec3& pos, float radius, uint8_t cmdopt, unsigned recoptions);
	bool FindRepairTargetAndRepair(Unit& u, const Vec3& pos, float radius, uint8_t options, bool attackEnemy, bool builtOnly);
	bool CanRepairUnit(const Unit& builder, const Unit& u) const;
	// CBuilderCaches: which builders are reclaiming something right now
	bool IsUnitBeingReclaimed(const Unit& unit, const Unit* friendUnit);
	void ReclaimFeature(Unit& u, int featureId);
	bool ReclaimObject(Unit& u, const Vec3& objPos, float objRadius, int unitId, int featureId);
	float GetBuildRange(const Unit& u, float targetRadius) const { return u.builder.buildDistance + targetRadius; }
	// builder_resurrect.cpp
	void SetResurrectTarget(Unit& u, Feature& target);
	void SetCaptureTarget(Unit& u, Unit& target);
	void StartRestore(Unit& u, const Vec3& centerPos, float radius);
	bool UpdateResurrect(Unit& u, const Command& fCommand);
	bool UpdateCapture(Unit& u, const Command& fCommand);
	bool IsFeatureBeingReclaimed(int featureId, const Unit* friendUnit) const;
	bool IsFeatureBeingResurrected(int featureId, const Unit* friendUnit) const;
	void ExecuteResurrect(Unit& u);
	void ExecuteCapture(Unit& u);
	void ExecuteRestore(Unit& u);
	bool FindResurrectableFeatureAndResurrect(Unit& u, const Vec3& pos, float radius, uint8_t options, bool freshOnly);
	bool FindCaptureTargetAndCapture(Unit& u, const Vec3& pos, float radius, uint8_t options, bool healthyOnly);
	float f3SqDist(const Unit& u, const Vec3& a, const Vec3& b) const;
	bool IsInBuildRange(const Unit& u, const Vec3& objPos, float objRadius) const;
	bool MoveInBuildRange(Unit& u, const Vec3& objPos, float objRadius, bool checkMoveTypeForFailed = false);
	bool IsBuildPosBlocked(Unit& u, const BuildInfo& bi, int* nanoFrame);
	BuildInfo CurrentBuild(const Unit& u) const;

	// builder.cpp: CBuilder, CUnit::AddBuildPower, CFeature::AddBuildPower
	void InitBuilder(Unit& u);
	void UpdateBuilder(Unit& u);
	bool UpdateBuild(Unit& u, const Command& fCommand);
	bool UpdateReclaim(Unit& u, const Command& fCommand);
	bool CanAssistUnit(const Unit& builder, const Unit& u, const UnitDef* def) const;
	bool StartBuild(Unit& u, BuildInfo& buildInfo, int& featureId, bool& inWaitStance, bool& limitReached);
	void StopBuild(Unit& u, bool callScript = true);
	void SetRepairTarget(Unit& u, Unit& target);
	void SetReclaimTargetUnit(Unit& u, Unit& target);
	void SetReclaimTargetFeature(Unit& u, Feature& target);
	bool ScriptStartBuilding(Unit& u, const Vec3& pos, bool silent);
	void ScriptStopBuilding(Unit& u);
	bool InBuildStance(const Unit& u) const;
	// builder.cpp, "Lua commander": the stand-in for ARMCOM_lus.lua
	void LuaArmCreate(Unit& u);
	void LuaArmGameFrame(Unit& u);
	void LuaArmTick(Unit& u);
	void LuaArmStartMoving(Unit& u);
	void LuaArmStopMoving(Unit& u);
	void LuaArmTurn(Unit& u, float degrees, float degreesPerSecond);
	void LuaArmSleep(Unit& u, float milliseconds, uint8_t kind, uint8_t stage);
	void LuaArmUnitSpeed(Unit& u);
	bool UnitAddBuildPower(Unit& u, Unit& builder, float amount);
	bool AllowedReclaim(const Unit& u, const Unit& builder) const;
	bool FeatureAddBuildPower(Feature& f, Unit& builder, float amount);
	void BuilderDependentDied(int unitId, int featureId, const std::vector<int>& ids);
	void ConstructionDecay(Unit& u);
	void StaticMoveTypeSlowUpdate(Unit& u);
	int NumUnitsByTeamAndDef(int team, int defId) const;
	bool TeamAtUnitLimit(int team) const;

	// factory.cpp: CFactory, CGameHelper::BuggerOff, CGroundBlockingObjectMap::CheckYard
	void InitFactory(Unit& u);
	void UpdateFactory(Unit& u);
	Vec3 CalcBuildPos(Unit& u, int buildPiece);
	bool FactoryInBuildStance(const Unit& u) const;
	void UpdateLuaFactoryStance(Unit& u);
	void LuaFactoryActivate(Unit& u);
	void LuaFactoryTick(Unit& u);
	void FactoryStartBuild(Unit& u, const UnitDef* buildeeDef);
	void FactoryUpdateBuild(Unit& u, Unit& buildee);
	void FactoryFinishBuild(Unit& u, Unit& buildee);
	void FactoryStopBuild(Unit& u);
	unsigned int FactoryQueueBuild(Unit& u, const UnitDef* buildeeDef, const Command& buildCmd);
	bool IsCurrentBuildeeMatchingBuildQueueFront(const Unit& u) const;
	void FactoryDependentDied(int unitId);
	void SendToEmptySpot(Unit& u, Unit& unit);
	void AssignBuildeeOrders(Unit& u, Unit& unit);
	void BuggerOffCircle(const Vec3& pos, float radius, bool spherical, bool forced, int teamId, int excludeUnit);
	bool CheckYard(const Unit& yardUnit, uint8_t mask) const;
	bool CanOpenYard(const Unit& u) const { return CheckYard(u, YARDMAP_YARDINV); }
	bool CanCloseYard(const Unit& u) const { return CheckYard(u, YARDMAP_YARD); }
	bool NoSolidsExact(const Vec3& pos, float radius);
	bool ScriptSetUnitValue(int unitId, int val, int param);
	// a mobile unit on the blocking map (CSolidObject::Block / UnBlock,
	// AMoveType::UpdateGroundBlockMap, CGroundBlockingObjectMap::GroundBlocked)
	void MobileBlock(Unit& u);
	void MobileUnBlock(Unit& u);
	void UpdateGroundBlockMap(Unit& u);
	void UpdatePhysicalState(Unit& u, float eps, bool sendEvents = true);
	void SendPhysicalStateEvents(Unit& u, bool wasInAir, bool wasInWater, bool wasUnderWater);
	void SysUnitsSplit();
	bool GroundBlockedIgnoring(int sx, int sz, int ignoreUnit) const;

	// factory_cai.cpp: CFactoryCAI
	bool FactoryCAIGiveCommandReal(Unit& u, const Command& c);
	void FactoryCAISlowUpdate(Unit& u);
	void FactoryCAIExecuteStop(Unit& u);
	bool FactoryCAIGiveAllowedCommand(Unit& u, const Command& c);
	void GiveWaitCommand(Unit& u, const Command& c);
	void DecreaseQueueCount(Unit& u, const Command& buildCommand);
	void FactoryInsertBuildCommand(Unit& u, size_t& at, const Command& newCmd);
	bool FactoryRemoveBuildCommand(Unit& u, size_t at);
	void BuildeeChangeCheck(Unit& u);

	// terraform.cpp: CBuilder::UpdateTerraform, CBasicMapDamage::RecalcArea
	bool UpdateTerraform(Unit& u);
	bool AssistTerraform(Unit& u);
	float CalculateBuildTerraformCost(const Unit& u, const BuildInfo& buildInfo) const;
	void RecalcArea(int x1, int x2, int z1, int z2);
	void AddHeight(int idx, float amount);
	void SetHeight(int idx, float height);

	// build_placement.cpp: CGameHelper
	Vec3 Pos2BuildPos(const BuildInfo& buildInfo) const;
	float GetBuildHeight(const Vec3& pos, const UnitDef& unitdef) const;
	BuildSquareStatus TestUnitBuildSquare(const BuildInfo& buildInfo, int& featureId, int allyteam, bool synced = true);
	bool MoveClassPasses(int so, const MoveDef& md, const Vec3& pos) const;
	BuildSquareStatus TestBuildSquare(const Vec3& pos, int x1, int x2, int z1, int z2, const BuildInfo& buildInfo,
	                                  const MoveDef* moveDef, int& featureId, int allyteam) const;
	bool CheckTerrainConstraints(const UnitDef& unitDef, const MoveDef* moveDef, float wantedHeight, float groundHeight, float groundSlope) const;
	bool TestBlockSquareForBuildOnly(const Unit& blockingObject, int sqx, int sqz) const;
	void BuggerOffRectangle(const Vec3& mins, const Vec3& maxs, bool forced, int teamId, int excludeUnit);
	int GetClosestFriendlyUnit(const Vec3& pos, float searchRadius, int searchAllyteam);
	void QuadUnitsRect(const Vec3& mins, const Vec3& maxs, std::vector<int>& out);

	// yardmap.cpp: CGroundBlockingObjectMap, CSolidObject blocking
	uint8_t GetGroundBlockingMaskAtPos(const Unit& u, int sqx, int sqz) const;
	void AddGroundBlockingObject(Unit& u, uint8_t mask);
	void RemoveGroundBlockingObject(Unit& u);
	void GetMapPosStatic(const Vec3& position, int xsize, int zsize, int& mx, int& mz) const;
	bool MobileUnitCoversSquare(const Unit& u, int sx, int sz) const;
	int GroundBlockedObject(int sx, int sz, int ignoreUnit, std::vector<int>* all) const;
	void CellInsertUnique(int sqr, int ref);
	void CellErase(int sqr, int ref);

	void UpdateDirVectors(Unit& u);
	void UpdateDirVectors(Unit& u, bool useGroundNormal, bool useObjectNormal = false);
	// (dirSmoothing given: CSolidObject::UpdateDirVectors(g, o, dirSmoothing); the two above use the definition's upDirSmoothing)
	void UpdateDirVectorsSmoothed(Unit& u, bool useGroundNormal, bool useObjectNormal, float dirSmoothing);
	float GroundHeight(const Unit& u, const Vec3& p) const;

	void StartMoving(Unit& u, const Vec3& goal, float goalRadius);
	void StopMoving(Unit& u);
	void StopEngine(Unit& u);
	void Arrived(Unit& u);
	void Fail(Unit& u);
	void StartEngine(Unit& u);
	unsigned int GetNewPath(Unit& u);
	void SyncWaypoints(Unit& u);
	void DeleteUnitPaths(Unit& u);
	bool CanSetNextWayPoint(Unit& u);
	void SetNextWayPoint(Unit& u);
	void SetWaypointDir(Unit& u, const Vec3& cwp);
	bool WantReverse(const Unit& u, const Vec3& wpDir, const Vec3& ffDir) const;
	float MinGoalDistSq(const Unit& u) const;

	void UpdateTraversalPlan(Unit& u);          // one unit's (UpdateTraversalPlans does all)
	bool AdoptNextPath(Unit& u);                // it up to the steering; false: that was all
	void FollowPath(Unit& u);
	void ChangeHeading(Unit& u, int16_t newHeading);
	void ChangeSpeed(Unit& u, float newWantedSpeed, bool wantReverse, bool fpsMode = false);
	// direct_control.cpp
	bool DirectControlOrder(Unit& u, const Command& c);
	void ReleaseDirectControl(Unit& u);
	void UpdateDirectControlAim(Unit& u);       // FPSUnitController::Update
	bool StartDirectJump(Unit& u);              // Zero-K's Jump (DIRECT_JUMP_*)
	void UpdateDirectJump(Unit& u);
	void EndDirectJump(Unit& u);
	bool UpdateDirectGroundControl(Unit& u);    // CGroundMoveType::UpdateDirectControl
	void HoverAirDirectControl(Unit& u, const Vec3& lastPos);   // CHoverAirMoveType::Update's FPS part
	bool StrafeAirDirectControl(Unit& u);       // CStrafeAirMoveType::Update's FPS part
	void UpdateUnitPosition(Unit& u);
	void UpdatePos(const Unit& u, const Vec3& moveDir, Vec3& resultantMove) const;
	void UpdatePreCollisions(Unit& u);
	void UpdateMover(Unit& u);
	void SlowUpdateMover(Unit& u);
	// `collider`: a complex submersible's (lane M), which tests the objects with heights
	bool SquareOpenForMove(const Unit& u, const Vec3& pos, SubmersibleCollider* collider = nullptr) const;
	void BlockStructure(Unit& u, int delta);
	// Takes a unit that stands on the blocking map off it (-1) and puts it
	// back (+1) around a test in which Recoil passes the unit as the collider,
	// so it never blocks itself. No-op for a unit that is not on the map.
	void BlockSelf(const Unit& u, int delta);
	void ReRequestPath(Unit& u, bool forceRequest);

	// transport.cpp
	void UpdateVoidState(Unit& u, bool set);
	void TransportBlock(Unit& u);
	void TransportUnBlock(Unit& u);
	void SetUnitMassInternal(Unit& u, float newMass);
	void MoveTypeSlowUpdate(Unit& u);
	void GiveEngineOrder(int unitId, const Command& c);
	bool CanTransport(const Unit& u, const Unit& unit);
	bool DetachUnitCore(Unit& self, Unit& unit);
	void UpdateControlledDrop(Unit& u);
	void UpdateTransportees(Unit& u);
	void ReleaseTransportees(Unit& u, Unit* attacker, bool selfDestruct, bool reclaimed);
	void TransportUnitDeleted(Unit& unit);
	bool CanLoadUnloadAtPos(const Unit& u, const Vec3& wantedPos, const Unit& unit, float* wantedHeightPtr);
	bool TransportTerrainConstraints(const UnitDef& ud, const MoveDef* moveDef, float wantedHeight, float groundHeight, float groundSlope, float* clampedHeight) const;
	float GetTransporteeWantedHeight(const Unit& u, const Vec3& wantedPos, const Unit& unit, bool* allowedPos);
	int16_t GetTransporteeWantedHeading(const Unit& u, const Unit& unit) const;
	void BuildingForcedMove(Unit& u, const Vec3& newPos);
	void RestoreGround(const Unit& unit);
	void CalculateTerrainType(Unit& u);
	void UpdateTerrainType(Unit& u);
	void GetSolidsExact(const Vec3& pos, float radius, std::vector<int>& out);
	void SetTransportee(Unit& u, Unit* unit);
	void ExecuteLoadOnto(Unit& u);
	void ExecuteLoadUnits(Unit& u);
	void ExecuteUnloadUnits(Unit& u);
	void ExecuteUnloadUnit(Unit& u);
	bool TransportAllowedCommand(Unit& u, const Command& c);
	bool FindEmptySpot(Unit& u, const Unit& unloadee, const Vec3& center, float radius, float spread, Vec3& found);
	int FindUnitToTransport(Unit& u, const Vec3& center, float radius);
	bool LoadStillValid(Unit& u, const Unit& unit);
	bool SpotIsClearIgnoreSelf(Unit& u, const Vec3& pos, const Unit& unloadee);
	void AirSetWantedAltitude(Unit& u, float altitude);
	void TransportFinishCommand(Unit& u);
	void HashTransport(const Unit& u, StateSink& sink) const;

	// air_move.cpp: AAirMoveType, GeneralMoveSystem, CMobileCAI's air parts
	void GeneralMoveConnect(int unitId);
	void GeneralMoveDisconnect(int unitId);
	void UpdateAirUnits();
	// one script-moved unit's frame (CScriptMoveType::Update, as Step runs it)
	void ScriptMoveFrame(Unit& u);
	void InitAirMover(Unit& u);
	float AirBrakingDistance(float speed, float rate) const;
	bool InBounds(const Vec3& p) const;
	float AirGroundHeight(int func, float x, float z) const;
	bool AirUseSmoothMesh(const Unit& u) const;
	void AirSetState(Unit& u, AircraftState newState);
	void ScriptSetCrashing(Unit& u, bool crash);
	void AirSetHeading(Unit& u, int16_t heading, bool useGroundNormal);
	void AirSetHeadingFromDirection(Unit& u);
	void AirUpdateLanded(Unit& u);
	Vec3 AirDragAccelerationVec(const Unit& u, float atmosphericDensity, float waterDensity, float dragCoeff, float frictionCoeff) const;
	void AirLandAt(Unit& u, const Vec3& pos, float distanceSq);
	void AirBlockAt(Unit& u, const Vec3& at);
	void AirUpdateLandingHeight(Unit& u, float newWantedHeight);
	void AirUpdateLanding(Unit& u);
	void AirCheckForCollision(Unit& u);
	void AirDependentDied(int unitId);
	void StopAttackersOf(int unitId);
	void AirStartMoving(Unit& u, const Vec3& pos, float goalRadius);
	void AirStopMoving(Unit& u);
	void AirKeepPointingTo(Unit& u, const Vec3& pos, float distance, bool aggressive);
	bool AirIsMovingTowards(const Unit& u, const Vec3& pos) const;
	float AirGetGoalRadius(const Unit& u) const;
	void AirExecuteMove(Unit& u);
	bool AirStateCommand(Unit& u, const Command& c);
	void AirSlowUpdate(Unit& u);
	void HashAir(const Unit& u, StateSink& sink) const;
	// hover_air_move.cpp: CHoverAirMoveType
	bool AirUnitIsBusy(const Unit& u) const;
	bool AirUnitHasLoadCmd(const Unit& u) const;
	bool HoverAirCanLand(const Unit& u, bool busy) const;
	void HoverAirInit(Unit& u);
	void HoverAirSetGoal(Unit& u, const Vec3& pos, float distance);
	void HoverAirSetState(Unit& u, AircraftState newState);
	void HoverAirSetAllowLanding(Unit& u, bool allowLanding);
	void HoverAirStartMoving(Unit& u, const Vec3& pos, float goalRadius);
	void HoverAirKeepPointingTo(Unit& u, const Vec3& pos, float distance, bool aggressive);
	void HoverAirExecuteStop(Unit& u);
	void HoverAirStopMoving(Unit& u);
	void HoverAirUpdateLanded(Unit& u);
	void HoverAirUpdateTakeoff(Unit& u);
	void HoverAirUpdateHovering(Unit& u);
	void HoverAirUpdateFlying(Unit& u);
	void HoverAirUpdateLanding(Unit& u);
	void HoverAirUpdateHeading(Unit& u);
	void HoverAirUpdateBanking(Unit& u, bool noBanking);
	void HoverAirUpdateVerticalSpeed(Unit& u, float curRelHeight, float curVertSpeed);
	bool HoverAirUpdateAirPhysics(Unit& u);
	void HoverAirUpdateMoveRate(Unit& u);
	void HoverAirUpdate(Unit& u);
	bool HoverAirCanLandAt(const Unit& u, const Vec3& pos) const;
	void HoverAirForceHeading(Unit& u, int16_t h);
	void HoverAirTakeoff(Unit& u);
	void HoverAirLand(Unit& u);
	void HoverAirHandleCollisions(Unit& u, bool checkCollisions);
	// strafe_air_move.cpp: CStrafeAirMoveType
	void StrafeAirInit(Unit& u);
	void StrafeAirSetState(Unit& u, AircraftState newState);
	void StrafeAirSetMaxSpeed(Unit& u, float speed);
	float StrafeAirBrakingDistance(const Unit& u, float speed, float rate) const;
	float StrafeElevatorDeflection(const Unit& u, const Vec3& goalDir, float groundHeight, float wantedHeight, bool isAttacking) const;
	Vec3 StrafeControlSurfaceAngles(const Unit& u, const Vec3& goalDir, const Vec3& yprInputLocks, float groundHeight, float wantedHeight,
	                                float goalDotRight, float goalDotFront, bool isAttacking) const;
	void StrafeAirHandleCollisions(Unit& u, bool checkCollisions);
	void StrafeAirUpdateManeuver(Unit& u);
	void StrafeAirUpdateAttack(Unit& u);
	bool StrafeAirUpdateFlying(Unit& u, float wantedHeight, float wantedThrottle);
	void StrafeAirUpdateTakeOff(Unit& u);
	void StrafeAirUpdateLanding(Unit& u);
	bool StrafeAirUpdateAirPhysics(Unit& u, float rudder, float elevator, float aileron, float throttle, const Vec3& thrustVector);
	Vec3 StrafeAirFindLandingPos(Unit& u, Vec3 landPos);
	// air_cai.cpp: CAirCAI (strafing aircraft; hovering ones have a CMobileCAI or CBuilderCAI)
	bool HasAirCAI(const Unit& u) const { return u.isAir && u.def->IsStrafingAirUnit(); }
	bool AirIsFighter(const Unit& u) const;
	bool AirCAIGiveCommandReal(Unit& u, const Command& c);
	void AirCAISlowUpdate(Unit& u);
	bool AirCAIAutoGenerateTarget(Unit& u);
	void AirCAIExecuteMove(Unit& u);
	void AirCAIExecuteFight(Unit& u);
	void AirCAIExecuteAttack(Unit& u);
	void AirCAIExecuteAreaAttack(Unit& u);
	void AirCAIExecuteGuard(Unit& u);
	void AirCAISelectNewAreaAttackTargetOrPos(Unit& u, const Command& ac);
	void QueryEnemyUnits(const Vec3& pos, float searchRadius, int searchAllyteam, std::vector<int>& out);
	int GetClosestEnemyAircraft(const Vec3& pos, float searchRadius, int searchAllyteam);
	void GetEnemyUnits(const Vec3& pos, float searchRadius, int searchAllyteam, std::vector<int>& found);
	void StrafeAirStartMoving(Unit& u, const Vec3& pos, float goalRadius);
	void StrafeAirStopMoving(Unit& u);
	void StrafeAirKeepPointingTo(Unit& u, const Vec3& pos, float distance, bool aggressive);
	float StrafeAirGetGoalRadius(const Unit& u) const;
	void StrafeAirTakeoff(Unit& u);
	void StrafeAirLand(Unit& u);
	void StrafeAirUpdate(Unit& u);
	void StrafeAirSlowUpdate(Unit& u);

	// collisions.cpp
	void InitQuadField();
	void GetQuads(Vec3 pos, float radius, std::vector<int>& out) const;
	void MovedUnit(Unit& u);
	void RemoveUnitFromQuads(Unit& u);
	void UpdateCollisionMap(Unit& u);
	void QuadUnitsExact(const Vec3& pos, float radius, std::vector<int>& out) { QuadUnitsExact(pos, radius, ownCollisionScratch_, out); }
	void QuadSolidsExact(const Vec3& pos, float radius, std::vector<int>& out) { QuadSolidsExact(pos, radius, ownCollisionScratch_, out); }
	// (these write nothing but their own lists: any thread may ask)
	struct CollisionScratch;
	void QuadUnitsExact(const Vec3& pos, float radius, CollisionScratch& scratch, std::vector<int>& out) const;
	void QuadSolidsExact(const Vec3& pos, float radius, CollisionScratch& scratch, std::vector<int>& out) const;
	bool FoundBefore(const Unit& o, CollisionScratch& scratch) const;
	bool IsNonBlocking(const Unit& collidee, const Unit& collider, bool heightChecks) const;
	bool StructureAt(int sx, int sz, const Unit& ignore) const;
	bool TestMoveSquare(const Unit& u, const Vec3& pos, const Vec3& dir, bool testTerrain, bool testObjects, bool centerOnly) const;
	void UpdateObstacleAvoidance(Unit& u, CollisionScratch& scratch);
	void HandleObjectCollisions(Unit& u, CollisionScratch& scratch);
	void HandleUnitCollisions(Unit& u, float colliderSpeed, float colliderRadius, float colliderStretch, CollisionScratch& scratch);
	void HandleUnitCollisionsAux(Unit& collider, const Unit& collidee);
	bool HandleStaticObjectCollision(Unit& collider, const Vec3& collideePos, float colliderRadius, float collideeRadius,
	                                 const Vec3& separationVector, bool canRequestPath, bool checkYardMap, bool checkTerrain);
	void HandleFeatureCollisions(Unit& collider, float colliderSpeed, float colliderRadius);      // (with lists of its own)
	void HandleFeatureCollisions(Unit& collider, float colliderSpeed, float colliderRadius, CollisionScratch& scratch);

	// features.cpp
	Feature* FindFeature(int featureId);
	void BlockFeature(Feature& f, bool on);
	void AddFeatureToQuads(Feature& f);
	void RemoveFeatureFromQuads(Feature& f);
	// `spherical`: in space (CQuadField's default) or in the plane
	void QuadFeaturesExact(const Vec3& pos, float radius, std::vector<int>& out, bool spherical = false) { QuadFeaturesExact(pos, radius, quadScratch_, out, spherical); }
	void QuadFeaturesExact(const Vec3& pos, float radius, std::vector<int>& quads, std::vector<int>& out, bool spherical) const;
	bool FeatureIsNonBlocking(const Feature& collidee, const Unit& collider, bool heightChecks) const;
	bool FeatureCrushResistant(const MoveDef& colliderMD, const Feature& collidee) const;
	void ProcessFeatureCrushEvents();
	void KillFeature(Feature& f, const Unit* crusher);
	void RemoveDyingFeatures();
	// CFeatureHandler: SetFeatureUpdateable, Update / UpdateFeature;
	// CFeature: Update, UpdatePosition, UpdateVelocity; CSolidObject: Block,
	// FootPrintOnGround, GetDragAccelerationVec, UpdatePhysicalState
	void SetFeatureUpdateable(Feature& f);
	void UpdateFeatures();
	bool UpdateFeaturePosition(Feature& f);
	void FeatureBlock(Feature& f);
	void UpdateFeaturePhysicalState(Feature& f, float eps);
	bool FootPrintOnGround(const Vec3& pos, float radius, int buildFacing, int xsize, int zsize) const;
	// synced_rng.cpp
	void UpdatePosErrorParams(Unit& u, bool updateError, bool updateDelta);
	void CreateNanoParticle(Unit& u);
	// weapon.cpp
	void LoadWeapons(Unit& u);
	bool CanUpdateWeapons(const Unit& u) const;
	void SetStunned(Unit& u, bool stun);
	bool SlowUpdateParalysis(Unit& u);
	void SlowUpdateStunned(Unit& u);
	void SlowUpdateWeapons(Unit& u);
	void UpdateWeaponVectors(Unit& u);
	void DoSeismicPing(Unit& u);
	void HashWeapons(const Unit& u, StateSink& sink) const;
	void HashUnit(const Unit& u, StateSink& sink, std::vector<std::pair<const char*, uint64_t>>* parts = nullptr) const;
	// weapon_base.cpp: CWeaponLoader::InitWeapons, CWeapon and what CUnit does with its weapons
	void InitWeapons(Unit& u);
	void InitWeapon(Unit& u, Weapon& w, const UnitDefWeapon* defWeapon);
	void WeaponInit(Unit& u, Weapon& w);
	void WeaponUpdateRange(Weapon& w, float val);
	void WeaponUpdateWeaponPieces(Unit& u, Weapon& w, bool updateAimFrom = true);
	void WeaponUpdateWeaponVectors(Unit& u, Weapon& w);
	void UpdateWeapons(Unit& u);
	void WeaponUpdate(Unit& u, Weapon& w);
	void WeaponSlowUpdate(Unit& u, Weapon& w);
	void WeaponSlowUpdateDraws(Unit& u, Weapon& w);    // its first half: the draws and the script's pieces
	void WeaponSlowUpdateTarget(Unit& u, Weapon& w);   // the rest: whom it aims at
	// slow_targets.cpp: the second halves of a slice of slow updates, which take most of its
	// time and change nothing but their own unit's weapons, wait and are done together by the
	// workers; but before anything changes that they read (SettleTargeting).
	bool WeaponsMayBeAsked(int weaponDefId) const;
	enum class Wait { No, IfNotAsked, Yes };
	Wait WeaponsCanWait(const Unit& u) const;
	void RunWaitingWeapons();
	void PrepareTargetingRun();
	// The searches for an enemy that the slice's orders will want (GetClosestValidTarget),
	// made beforehand by the workers, each on a copy of its unit; good for as long as
	// nothing they looked at changes (targetingEpoch_).
	struct SearchAhead { int unitId = -1; uint64_t epoch = 0; Vec3 pos; float radius = 0.0f; int found = -1; };
	void SearchTargetsAhead(size_t first, size_t last);
	std::vector<SearchAhead> searchAhead_;
	SearchAhead* slowAhead_ = nullptr;  // the one of the unit whose slow update it is
	uint64_t targetingEpoch_ = 0, placesEpoch_ = 0;
	uint64_t searchAheadEpoch_ = ~uint64_t(0);
	size_t searchAheadFirst_ = 0;
	struct WaitingWeapons { int unitId; uint64_t weapons; };   // (a bit a weapon)
	std::vector<WaitingWeapons> waitingWeapons_, runningWeapons_;
	void RunWeapons(Unit& u, uint64_t weapons);
	void LetWeaponsWait(Unit& u, uint64_t weapons);
	int slowUnit_ = -1;                 // whose slow update it is
	bool weaponsMayWait_ = false;       // a slice of slow updates is under way, with workers
	std::vector<Weapon> slowWeapons_;
	bool notAsking_ = false, askLater_ = false;   // (AskLater)
	bool weaponsRunning_ = false;       // the workers are at it: no scratch of units' own
#ifdef BARSIM_CHECK_CACHES
	std::vector<std::vector<Weapon>> waitingTruth_;
#endif
	void WeaponUpdateWantedDir(Unit& u, Weapon& w);
	float WeaponGetPredictedImpactTime(const Weapon& w, const Vec3& p) const;
	void WeaponUpdateAim(Unit& u, Weapon& w);
	bool WeaponCheckAimingAngle(const Unit& u, const Weapon& w) const;
	bool WeaponCanCallAimingScript(const Weapon& w, bool validAngle) const;
	bool WeaponCallAimingScript(Unit& u, Weapon& w, bool waitForAim);
	bool WeaponCanFire(const Unit& u, const Weapon& w, bool ignoreAngleGood, bool ignoreTargetType, bool ignoreRequestedDir) const;
	void WeaponUpdateFire(Unit& u, Weapon& w);
	bool WeaponUpdateStockpile(Unit& u, Weapon& w);
	// stockpiling (weapon_stockpile.cpp) and interception (intercept_handler.cpp)
	void StockpileChanged(Unit& u, Weapon& w, int oldCount);
	bool ExecuteStockpileCommand(Unit& u, const Command& c);
	void InterceptHandlerUpdate(bool forced);
	void AddInterceptTarget(int projectileId);
	void WeaponUpdateInterceptTarget(Unit& u, Weapon& w);
	bool WeaponHaveDeniedInterceptTarget(const Weapon& w) const;
	void WeaponProjectileUpdateInterception(int projectileId);
	void ProjectileDependentDied(int projectileId);
	void RemoveInterceptorWeapons(int unitId);
	void HashInterceptState(StateSink& sink) const;
	void WeaponUpdateSalvo(Unit& u, Weapon& w);
	bool WeaponAttack(Unit& u, Weapon& w, const WeaponTarget& newTarget);
	void WeaponSetAttackTarget(Unit& u, Weapon& w, const WeaponTarget& newTarget);
	void WeaponDropCurrentTarget(Weapon& w);
	bool WeaponAllowAutoTarget(Unit& u, Weapon& w);
	bool WeaponAutoTarget(Unit& u, Weapon& w);
	void WeaponHoldIfTargetInvalid(Unit& u, Weapon& w);
	bool WeaponTryTarget(Unit& u, const Weapon& w, const WeaponTarget& trg);
	bool WeaponTryTarget(Unit& u, const Weapon& w, const Vec3& tgtPos, const WeaponTarget& trg, bool preFire);
	bool WeaponTryTargetRotateUnit(Unit& u, Weapon& w, const Unit& unit, bool userTarget, bool manualFire);
	bool WeaponTryTargetRotatePos(Unit& u, Weapon& w, Vec3 tgtPos, bool userTarget, bool manualFire);
	bool WeaponTryTargetHeading(Unit& u, Weapon& w, int16_t heading, const WeaponTarget& trg);
	void WeaponFire(Unit& u, Weapon& w, bool scriptCall);
	void WeaponFireImpl(Unit& u, Weapon& w, bool scriptCall);
	void WeaponAdjustTargetPosToWater(const Unit& u, const Weapon& w, Vec3& tgtPos, bool attackGround) const;
	Vec3 WeaponGetUnitPositionWithError(const Unit& u, const Weapon& w, const Unit& unit) const;
	Vec3 WeaponGetUnitLeadTargetPos(const Unit& u, const Weapon& w, const Unit& unit);
	Vec3 WeaponGetLeadTargetPos(const Unit& u, const Weapon& w, const WeaponTarget& target);
	Vec3 WeaponGetLeadVec(const Unit& u, const Weapon& w, const Unit& unit) const;
	float WeaponGetAccuratePredictedImpactTime(const Unit& u, const Weapon& w, const Unit& unit) const;
	float WeaponGetSafeInterceptTime(const Weapon& w, const Unit& unit, float predictMult) const;
	float WeaponExperienceErrorScale(const Unit& u, const Weapon& w) const;
	float WeaponMoveErrorExperience(const Unit& u, const Weapon& w) const;
	float WeaponAccuracyExperience(const Unit& u, const Weapon& w) const { return w.accuracyError * WeaponExperienceErrorScale(u, w); }
	float WeaponSprayAngleExperience(const Unit& u, const Weapon& w) const { return w.sprayAngle * WeaponExperienceErrorScale(u, w); }
	Vec3 WeaponSalvoErrorExperience(const Unit& u, const Weapon& w) const { return w.salvoError * WeaponExperienceErrorScale(u, w); }
	const Vec3& WeaponGetAimFromPos(const Weapon& w, bool useMuzzle) const;
	DamageArray WeaponDynamicDamages(const Weapon& w, const Vec3& startPos, const Vec3& curPos) const;
	bool UnitAttackUnitInternal(Unit& u, Unit* targetUnit, bool isUserTarget, bool wantManualFire);
	bool UnitAttackGroundInternal(Unit& u, const Vec3& pos, bool isUserTarget, bool wantManualFire);
	void UnitDropCurrentAttackTargetInternal(Unit& u);
	void WeaponDependentDied(int unitId, const std::vector<int>& ids);
	void PushWeaponFiredEvent(const Unit& u, const Weapon& w, const Vec3& dir, const Vec3& target);
	// weapon_targeting.cpp
	unsigned WeaponLosStatus(const Unit& target, int allyTeam) const;
	Vec3 UnitAimPos(const Unit& u) const;
	Vec3 UnitErrorPos(const Unit& u, int allyTeam, bool aiming) const;
	bool WeaponTargetUnderWater(const Vec3& tgtPos, const WeaponTarget& target) const;
	bool WeaponTargetInWater(const Vec3& tgtPos, const WeaponTarget& target) const;
	bool WeaponTestTarget(const Unit& owner, const Weapon& w, const Vec3& tgtPos, const WeaponTarget& trg) const;
	bool WeaponTestRange(const Unit& owner, const Weapon& w, const Vec3& tgtPos, const WeaponTarget& trg) const;
	bool WeaponCheckTargetAngleConstraint(const Unit& owner, const Weapon& w, const Vec3& worldTargetDir, const Vec3& worldWeaponDir) const;
	float WeaponGetRange2D(const Weapon& w, float boost, float ydiff) const;
	float WeaponGetShapedWeaponRange(const Weapon& w, const Vec3& dir, float maxLength) const;
	Vec3 WeaponGetTargetBorderPos(const Weapon& w, const Unit* targetUnit, const Vec3& rawTargetPos, const Vec3& rawTargetDir);
	bool WeaponHaveFreeLineOfFireBase(Unit& owner, const Weapon& w, const Vec3& srcPos, const Vec3& tgtPos, const WeaponTarget& trg);
	bool WeaponHaveFreeLineOfFire(Unit& owner, const Weapon& w, const Vec3& srcPos, const Vec3& tgtPos, const WeaponTarget& trg);
	size_t GenerateWeaponTargets(Unit& weaponOwner, const Weapon& weapon, int avoidUnitId, std::vector<std::pair<float, int>>& targets);
	// trace_ray.cpp: CQuadField::GetQuadsOnRay, TraceRay::*, CGround::TrajectoryGroundCol
	int WorldPosToQuadFieldIdx(const Vec3& p) const;
	void GetQuadsOnRay(const Vec3& start, const Vec3& dir, float length, std::vector<int>& queryQuads) const;
	bool QuadInsertUnitIf(Unit& unit, const Vec3& wpos);
	bool QuadRemoveUnitIf(Unit& unit, const Vec3& wpos);
	bool RayMissesUnit(const Unit& u, const Vec3& pos, const Vec3& dir, float dirSq, float length) const;
	bool TraceRayBlocked(const Vec3& pos, const Vec3& dir, float traceLength, int traceFlags, int allyTeam, const Unit& owner);
	bool anyTransported_ = false;       // some unit was ever in a transport (so a death has to look for passengers)
	// the unit in `owner`s way last time, if it is in one of the quads
	const Unit* RayBlockerIn(const Unit& owner, const std::vector<int>& quads);
	std::vector<int> rayBlockers_;      // owner id -> what was in its way last; only an order of trying, not synced state
	float TraceRay(const Vec3& pos, const Vec3& dir, float traceLength, int traceFlags, int allyTeam, const Unit* owner, int& hitUnit,
	               int& hitFeature, CollisionQuery* hitColQuery);
	bool TestConeHelperUnit(const Vec3& tstPos, const Vec3& tstDir, float length, float spread, const Unit& obj);
	bool TestConeHelperFeature(const Vec3& tstPos, const Vec3& tstDir, float length, float spread, const Feature& obj);
	bool TestTrajectoryConeHelper(const Vec3& tstPos, const Vec3& tstDir, float length, float linear, float quadratic, float spread,
	                              float baseSize, const Unit* unit, const Feature* feature);
	bool TestCone(const Vec3& from, const Vec3& dir, float length, float spread, int allyteam, int traceFlags, const Unit* owner);
	bool TestTrajectoryCone(const Vec3& from, const Vec3& dir, float length, float linear, float quadratic, float spread, int allyteam,
	                        int traceFlags, const Unit* owner);
	float GetApproximateHeight(float x, float z) const;
	float TrajectoryGroundCol(const Vec3& trajStartPos, const Vec3& trajTargetDir, float length, float linCoeff, float qdrCoeff) const;
	// weapon_beam.cpp: CBeamLaser
	void BeamLaserInit(Unit& u, Weapon& w);
	Vec3 BeamLaserGetFireDir(Unit& u, Weapon& w, bool scriptCall);
	void BeamLaserFireInternal(Unit& u, Weapon& w, Vec3 curDir);
	// weapon_cannon.cpp: CCannon
	void CannonInit(Unit& u, Weapon& w);
	void CannonUpdateRange(Weapon& w, float val);
	Vec3 CannonGetWantedDir(Weapon& w, const Vec3& targetVec);
	Vec3 CannonCalcWantedDir(const Weapon& w, const Vec3& targetVec) const;
	bool CannonHaveFreeLineOfFire(Unit& owner, const Weapon& w, const Vec3& srcPos, const Vec3& tgtPos, const WeaponTarget& trg);
	void CannonFireImpl(Unit& u, Weapon& w, bool scriptCall);
	// weapon_missile.cpp: CMissileLauncher, CLaserCannon
	bool MissileHaveFreeLineOfFire(Unit& owner, const Weapon& w, const Vec3& srcPos, const Vec3& tgtPos, const WeaponTarget& trg);
	void MissileFireImpl(Unit& u, Weapon& w, bool scriptCall);
	void LaserCannonUpdateRange(Weapon& w, float val);
	void LaserCannonFireImpl(Unit& u, Weapon& w, bool scriptCall);
	// weapon_projectile.cpp: CWeaponProjectile and its subclasses
	int LoadWeaponProjectile(Unit* owner, const Weapon* w, Projectile p);
	void UpdateWeaponProjectile(Projectile& p);
	void WeaponProjectileExplode(Projectile& p, int hitUnitId, int hitFeatureId, const Vec3& impactPos, Vec3 impactDir);
	void WeaponProjectileGroundCollision(Projectile& p);
	void UpdateLaserProjectile(Projectile& p);
	void LaserProjectileCollisionCommon(int projectileId, const Vec3& oldPos);
	void UpdateMissileProjectile(Projectile& p);
	// weapon_starburst.cpp: CStarburstLauncher, CStarburstProjectile
	void StarburstFireImpl(Unit& u, Weapon& w, bool scriptCall);
	void MissileProjectileInit(Projectile& p);
	Projectile* MutableProjectile(int projectileId);
	void StarburstProjectileInit(Projectile& p);
	// CTorpedoLauncher / CTorpedoProjectile, CWeaponProjectile::UpdateGroundBounce (weapon_torpedo.cpp)
	void TorpedoFireImpl(Unit& u, Weapon& w, bool scriptCall);
	void UpdateTorpedoProjectile(Projectile& p);
	void WeaponProjectileUpdateGroundBounce(Projectile& p);
	// CPlasmaRepulser (weapon_shield.cpp)
	Weapon* ShieldWeapon(Unit& u);
	void ShieldInit(Unit& u, Weapon& w);
	void ShieldMovedRepulser(Unit& u, Weapon& w);
	void ShieldRemoveRepulser(Unit& u, Weapon& w);
	bool ShieldIsActive(const Unit& u, const Weapon& w) const;
	bool ShieldCanIntercept(const Unit& u, const Weapon& w, unsigned interceptedType, int allyTeam) const;
	void ShieldUpdate(Unit& u, Weapon& w);
	void ShieldSlowUpdate(Unit& u, Weapon& w);
	static void ShieldSetRechargeDelay(Weapon& w, int delay, bool overwrite);
	bool ShieldIncomingProjectile(int unitId, int weaponNum, int projectileId, const Vec3& hitPos);
	bool ShieldIncomingBeam(int unitId, int weaponNum, Unit& emitterOwner, Weapon& emitter, const Vec3& startPos, const Vec3& hitPos, float damageMultiplier);
	void CheckShieldCollisions(int projectileId, const Vec3& ppos0, const Vec3& ppos1);
	bool BeamMeetsShields(Unit& emitterOwner, Weapon& emitter, const Vec3& start, const Vec3& dir, float length, float damageMultiplier, float& beamLength,
	                      std::pair<int, int>* hitShield = nullptr);   // (SIM-WEAP: which one took it)
	// CLightningCannon / CLightningProjectile (weapon_lightning.cpp), CFlameThrower / CFlameProjectile (weapon_flame.cpp)
	void LightningFireImpl(Unit& u, Weapon& w, bool scriptCall);
	void LightningDisplacementDraws();
	void UpdateLightningProjectile(Projectile& p);
	void FlameFireImpl(Unit& u, Weapon& w, bool scriptCall);
	void FlameProjectileInit(Projectile& p);
	void FlameProjectileGroundCollision(Projectile& p);
	void UpdateFlameProjectile(Projectile& p);
	void UpdateStarburstProjectile(Projectile& p);
	// weapon_bomb.cpp: CBombDropper (AircraftBomb)
	void BombDropperInit(Weapon& w);
	float BombPredictedImpactTime(const Unit& u, const Weapon& w, const Vec3& impactPos) const;
	bool BombTestRange(const Unit& u, const Weapon& w, const Vec3& tgtPos) const;
	void BombFireImpl(Unit& u, Weapon& w);
	// weapon_dgun.cpp: CDGunWeapon, CFireBallProjectile
	void DGunFireImpl(Unit& u, Weapon& w, bool scriptCall);
	void UpdateFireBallProjectile(Projectile& p);
	bool keepFrameStartProjectiles_ = false;           // (not synced state)
	std::function<void()> frameStartHook_;
	std::vector<Projectile> frameStartProjectiles_;
	// mobile_attack_cai.cpp: CMobileCAI's and CCommandAI's attack orders
	void CommandAIExecuteAttack(Unit& u);
	void CommandAIWeaponFired(Unit& u, const Weapon& w, bool searchForNewTarget, bool raiseEvent = true);
	bool CommandAICanWeaponAutoTarget(const Unit& u, const Weapon& w) const;
	void MobileCAIExecuteAttack(Unit& u);
	void MobileCAIExecuteObjectAttack(Unit& u);
	void MobileCAIExecuteGroundAttack(Unit& u);
	bool MobileCAIGenerateAttackCmd(Unit& u);
	bool MobileCAIFightWithWeapons(Unit& u, bool beforeLine);
	bool IsValidAttackTarget(Unit& u, const Unit* enemy, Weapon* weapon);
	bool SkipCrashingTarget(const Unit* target) const;
	void StopAttackingTargetIf(Unit& u, const std::function<bool(const Command&)>& removeCmd);
	bool SkipParalyzeTarget(const Unit& u, const Unit* target) const;
	int GetClosestValidTarget(const Vec3& pos, float searchRadius, int searchAllyteam, Unit& owner);
	void ClearTargetLock(Unit& u, const Command& c);
	void KeepPointingTo(Unit& u, const Vec3& pos, float distance, bool aggressive);
	void SetMainHeading(Unit& u);

	// ---- combat ----
	// damage.cpp: CUnit::DoDamage and what it calls
	void InitUnitCombat(Unit& u);
	void UpdateUnitCombat(Unit& u);
	void DoDamage(Unit& u, const DamageArray& damages, const Vec3& impulse, Unit* attacker, int weaponDefID, int projectileID);
	void ApplyDamage(Unit& u, Unit* attacker, const DamageArray& damages, float& baseDamage, float& experienceMod);
	float GetFlankingDamageBonus(Unit& u, const Vec3& attackDir);
	void UnitApplyImpulse(Unit& u, const Vec3& impulse);
	void AddExperience(Unit& u, float exp);
	void ChangeTeamReset(Unit& unit);
	void StopAttackingAllyTeam(Unit& u, int ally);
	void NoteExperienceGrade(int unitId, float oldExperience, float newExperience);
	float expGrade_ = 0.0f;             // globalUnitParams.expGrade
	void SetLastAttacker(Unit& u, const Unit& attacker);
	Vec3 UnitMidPos(const Unit& u) const;
	// CSolidObject::Move(dv, relative = true) and UpdateMidAndAimPos
	void UnitMove(Unit& u, const Vec3& dv);
	void UpdateMidAndAimPos(Unit& u);
	SYNC_ONLY(void SyncUnitPreInit(const Unit& u);)
	Mat44 UnitTransformMatrix(const Unit& u) const;
	void SetUnitVelocityAndSpeed(Unit& u, const Vec3& v);
	void AutoHeal(Unit& u);
	void HashCombat(StateSink& sink, HashSections& parts) const;
	void PushCombatEvent(CombatEvent::Type type, int a, int b, int c, int weaponDef, float f, float g, const Vec3& pos);
	// explosion.cpp: CGameHelper
	void DoExplosionDamageUnit(int unitId, int ownerId, const Vec3& expPos, float expRadius, float expSpeed, float expEdgeEffect,
	                           bool ignoreOwner, const DamageArray& damages, int weaponDefID, int projectileID);
	void DoExplosionDamageFeature(int featureId, int ownerId, const Vec3& expPos, float expRadius, float expEdgeEffect,
	                              const DamageArray& damages, int weaponDefID, int projectileID);
	void DamageObjectsInExplosionRadius(const ExplosionParams& params, float expRad, int weaponDefID);
	void GetUnitsAndFeaturesColVol(const Vec3& pos, float radius, std::vector<int>& units, std::vector<int>& features);
	void HelperUpdate();
	int EngineWeaponDefId(int weaponDefIndex) const;
	// map_damage.cpp: CBasicMapDamage
	void MapDamageInit();
	void MapDamageExplosion(const Vec3& pos, float strength, float radius, float& maxHeightDiff);
	void MapDamageUpdate();
	// unit_death.cpp: CUnit::KillUnit / ForcedKillUnit, self-destruct, wrecks
	void KillUnitInternal(Unit& u, Unit* attacker, bool selfDestruct, bool reclaimed, int weaponDefID, bool forced = false);
	void SlowUpdateSelfD(Unit& u, bool& killed);
	void UnitCreateWreck(Unit& u, int wreckLevel, int smokeTime);
	void ScriptEmitWeaponSfx(Unit& u, int sfxType, const Vec3& absPos, const Vec3& relDir);
	void ScriptExplode(Unit& u, int piece, int flags);
	// feature_damage.cpp: CFeature::DoDamage, CreateWreck, CFeatureHandler::CreateWreckage
	struct FeatureLoadParams {
		const Unit* parentUnit = nullptr;
		const UnitDef* unitDef = nullptr;
		int featureDef = -1;
		Vec3 pos;
		Vec3 speed;
		int team = -1;
		int allyTeam = -1;
		int16_t heading = 0;
		int facing = 0;
		int wreckLevels = 0;
		int smokeTime = 0;
	};
	int CreateWreckage(const FeatureLoadParams& cparams);
	int LoadFeature(const FeatureLoadParams& params);
	void InitFeatureCombat(Feature& f);
	void FeatureStartFire(int featureId);
	void FeatureDoDamage(int featureId, const DamageArray& damages, const Vec3& impulse, Unit* attacker, int weaponDefID, int projectileID);
	int FeatureCreateWreck(Feature& f, int wreckLevel, int smokeTime);
	void DeleteFeature(Feature& f);
	Vec3 FeatureMidPos(const Feature& f) const;
	SYNC_ONLY(void SyncFeatureMove(Feature& f, const Vec3& dv);)
	Mat44 FeatureTransformMatrix(const Feature& f) const;
	void FeatureUpdateDirVectors(Feature& f);
	void FeatureSetVelocity(Feature& f, const Vec3& v);
	bool UpdateFeaturePositionFull(Feature& f);
	// skid.cpp: CGroundMoveType::CanApplyImpulse, UpdateSkid, CheckCollisionSkid, CalcSkidRot
	bool CanApplyImpulse(Unit& u, const Vec3& impulse);
	void UpdateSkid(Unit& u);
	void CheckCollisionSkid(Unit& u);
	void CalcSkidRot(Unit& u);
	bool OnSlope(const Unit& u, float minSlideTolerance) const;
	Vec3 GetDragAccelerationVec(const Unit& u, float dragCoeff, float frictionCoeff) const;
	// projectile.cpp: CProjectileHandler, CPieceProjectile
	void ProjectileHandlerUpdate();
	int AddProjectile(Projectile p);
	void CheckProjectileCollisions();
	void UpdatePieceProjectile(Projectile& p);
	void PieceProjectileCollision(Projectile& p, int unitId, int featureId, bool ground);
	void PieceProjectileCollisionTail(Projectile& p, bool ground);
	void CheckProjectileUnitFeatureCollisions(size_t index, bool passesBy);
	// Which projectiles certainly pass by every unit and feature (a worker's look at the
	// world as it is, good for as long as placesEpoch_ and the projectile stay).
	struct PasserBy { Vec3 pos, speed; float radius; int id, ownerId; bool passes; };
	std::vector<PasserBy> passersBy_;
	void FindPassersBy(size_t first);
	bool PassesBy(const Projectile& p) const;
	// collision_handler.cpp: CCollisionHandler, CheckProjectileCollisionFlags
	bool DetectHitUnit(const Unit& u, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* cq = nullptr,
	                   bool forceTrace = false, const CollisionVolume* vol = nullptr);
	bool DetectHitFeature(const Feature& f, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* cq = nullptr,
	                      bool forceTrace = false);
	bool IntersectPieceTree(const Unit& u, const Mat44& m, const Vec3& p0, const Vec3& p1, CollisionQuery* cq);
	CollisionVolume LocalModelBoundingVolume(const Unit& u, LocalModel& lm);
	void UpdateModelBounds(Unit& u);
	// unit_trap_check.cpp
	void RegisterUnitTrapCheck(int object);
	void UpdateUnitTrapChecks();
	std::vector<int> unitTrapChecks_;   // objects that appeared since the last check
	void EnsurePieceVolumes(const Unit& u, const LocalModel& lm) const;
	bool CheckProjectileCollisionFlags(const Projectile& p, const Unit& u) const;
	// CProjectile::Collision(unit) / Collision(feature) by projectile type
	void ProjectileCollision(int projectileId, int unitId, int featureId);
	void WeaponProjectileCollision(Projectile& p, int unitId, int featureId);
	bool ObjectInCell(int sx, int sz, int ref) const;
	// CTeamHandler::Ally(a, b): allyTeams[a].allies[b]; without Spring.SetAlly
	// every ally team is allied with itself only (lane L: allyAllies_)
	bool AlliedAllyTeams(int a, int b) const {
		if (allyAllies_.empty()) return a == b;
		if (a < 0 || b < 0 || a >= allyAlliesN_ || b >= allyAlliesN_) return a == b;
		return allyAllies_[size_t(a * allyAlliesN_ + b)] != 0;
	}
	// ground_trace.cpp: CGround::LineGroundCol (synced)
	float LineGroundCol(Vec3 from, Vec3 to) const;

	// unit_los.cpp: CUnit's side of line of sight; CLosHandler's unit queries
	void InitUnitLos(Unit& u);
	void UnitChangeLos(Unit& u);
	void UpdateUnitLosStates();
	void UnitUpdateLosStatus(Unit& u, int at);
	void UnitSetLosStatus(Unit& u, int at, unsigned newStatus);
	unsigned UnitCalcLosStatus(const Unit& u, int at) const;
	void LosUpdate();
	void LosUpdateUnit(ILosType& lt, Unit& u);
	void LosRemoveUnit(Unit& u, bool delayed);
	void LosUnitDeleted(Unit& u);
	void LosUpdateHeightMapSynced(int x1, int z1, int x2, int z2);
	void LosEnsureAllyTeam(int allyTeam);
	void LosTargfacActivated(Unit& u, bool on);
	void LosSeismicPing(Unit& u, float rx, float rz, float pingSize);
	bool UnitIsUnderWater(const Unit& u) const;
	void PushLosEvent(LosEvent::Type type, int unit, int allyTeam, const Vec3& pos = Vec3(), float strength = 0.0f);
	void HashLos(StateSink& sink) const;
	// cloak.cpp: CUnit::SlowUpdateCloak, GetNewCloakState, ScriptDecloak
	void SlowUpdateCloak(Unit& u, bool stunCheck);
	bool GetNewCloakState(Unit& u, bool stunCheck);
	bool ScriptDecloak(Unit& u, int objectUnitId, int weaponNum);
	LosHandler los_;

	CombatCallins combatCallins_;
	CombatRules combatRules_;
	std::vector<CombatEvent> combatEvents_;
	std::vector<ScriptFx> scriptFx_;    // (FX-26; not synced, not hashed)
	std::array<std::vector<WaitingDamage>, 128> waitingDamages_;
	// CBasicMapDamage
	float mapHardness_ = 100.0f;
	std::array<float, 256> rawHardness_{};
	std::array<float, 256> invHardness_{};
	std::array<float, CRATER_TABLE_SIZE + 1> craterTable_{};
	bool mapDamageReady_ = false;
	std::vector<MapDamageExplo> explosionUpdateQueue_;
	size_t explUpdateQueueIdx_ = 0;
	// CProjectileHandler: synced projectiles in the engine's order, and the
	// ids still free (one is drawn from the synced stream per projectile)
	std::vector<Projectile> projectiles_;
	// CInterceptHandler: every interceptor weapon (unit id, weapon number) in
	// the order the weapons were made, every interceptable projectile in the
	// order they were launched
	std::vector<std::pair<int, int>> interceptorWeapons_;
	std::vector<int> interceptables_;
	// CQuadField::Quad::repulsers: (unit, weapon number) per cell that has any
	std::map<int, std::vector<std::pair<int, int>>> quadRepulsers_;
	std::vector<int> projectileFreeKeys_;
	bool projectileKeysSeeded_ = false;
	SimObjectIDPool featureIdPool_;     // empty = the next id up (see SetUnitIdPool)
	std::vector<int> deletedFeatureIds_;   // CFeatureHandler::deletedFeatureIDs
	const FeatureLoadParams* createFeatureParams_ = nullptr;
	float fellTreeDamage_ = -1.0f;      // FellTree: the damage KillFeature takes instead of a crusher's mass
	std::vector<int> explosionUnitCache_, explosionFeatureCache_;

	Vec3 CalculatePushVector(float colliderSpeed, float colliderRadius, float collideeSpeed, float collideeRadius,
	                         const Vec3& separationVect, const Unit& collider, const Unit& collidee) const;

	// team.cpp (CTeam, CTeamHandler)
	Team& TeamRef(int team);
	void TeamSlowUpdate(Team& team);
	void TeamHandlerGameFrame(int frameNum);
	void HandleFrameExcess();

	// economy.cpp: the resource side of CUnit. Construction calls these: a
	// build step is UseResources (all or nothing, recorded as pull either
	// way) or IssueResourceOrder; reclaim income is AddResources / AddMetal
	// with useIncomeMultiplier = false; a finished unit goes through
	// FinishedBuilding, which activates it and adds its storage.
	void InitUnitEconomy(Unit& u);
	void FinishedBuilding(Unit& u, bool postInit);
	void ReleaseUnitEconomy(Unit& u);
	void SlowUpdateUnit(Unit& u);
	void UpdateResources(Unit& u);
	bool UseMetal(Unit& u, float metal);
	void AddMetal(Unit& u, float metal, bool useIncomeMultiplier = true);
	bool UseEnergy(Unit& u, float energy);
	void AddEnergy(Unit& u, float energy, bool useIncomeMultiplier = true);
	bool AddHarvestedMetal(Unit& u, float metal);
	void SetStorage(Unit& u, const SResourcePack& newStorage);
	bool HaveResources(const Unit& u, const SResourcePack& pack) const;
	bool UseResources(Unit& u, const SResourcePack& pack);
	void AddResources(Unit& u, const SResourcePack& pack, bool useIncomeMultiplier = true);
	bool IssueResourceOrder(Unit& u, SResourceOrder* order);
	void Activate(Unit& u);
	void Deactivate(Unit& u);
	void ForcedKillUnit(Unit& u, bool selfDestruct, bool reclaimed, int attackerId = -1, bool byReclaim = false, int weaponDefID = 0);
	void QueueDeleteUnits();
	void DeleteUnits();
	void HashEconomy(StateSink& sink) const;
	mutable int hashFaults_ = 0;
	mutable HashSections hashRing_[STATE_HASH_RING];
	mutable size_t hashRingAt_ = 0;
	// wind and tidal (EnvResourceHandler)
	void AddGenerator(Unit& u);
	void DelGenerator(Unit& u);
	void UpdateWind(Unit& u, float x, float z, float strength);
	void UpdateEnvResources();

	// extractor.cpp (CExtractorBuilding)
	float ExtractRangeOf(const UnitDef& ud) const;
	void GetUnitsInQuads(const Vec3& pos, float radius, std::vector<int>& out);
	void ResetExtraction(Unit& u);
	void ExtractionRateChanged(const Unit& u);   // script->ExtractionRateChanged(metalExtract)
	bool IsNeighbour(const Unit& u, const Unit& other) const;
	void SetExtractionRangeAndDepth(Unit& u, float range, float depth);
	void AddNeighbour(Unit& u, int neighbourId);
	void RemoveNeighbour(Unit& u, int neighbourId);
	void ReCalculateMetalExtraction(Unit& u);

	std::vector<Team> teams_;           // indexed by team number
	MetalMap metalMap_;
	uint64_t metalMapEdits_ = 0;        // digest of SetMetalAmount calls, for the state hash
	EnvResourceState env_;
	float maxExtractionRange_ = 0.0f;
	std::vector<int> unitsToBeRemoved_; // dead units to delete at the next unit update
	std::vector<int> extractorScratch_;

	Map map_;
	SmoothHeightMesh smoothGround_;     // what aircraft fly over
	std::vector<int> generalMoveUnits_; // unit ids in GeneralMoveSystem's storage order (aircraft and structures)
	DefTable defs_;
	GameRules rules_;
	PathFinder path_;
	qtpfs::NodeLayers pathLayers_;
	bool pathingFinalized_ = false;

	// What the path manager may ask about a path's owner.
	struct OwnerSource : qtpfs::PathOwnerSource {
		Sim* sim = nullptr;
		bool GetOwnerInfo(int ownerId, qtpfs::OwnerInfo& out) const override;
		bool OwnerRawSearchChangesMap(int ownerId) const override;
		void BeginOwnerRawSearch(int ownerId) override;
		void EndOwnerRawSearch(int ownerId) override;
	};
	OwnerSource ownerSource_;
	qtpfs::PathManager pathManager_;
	// construction
	ConstructionCallins callins_;
	Listener* listener_ = nullptr;
	GameHooks* gameHooks_ = nullptr;   // SetGameHooks
	std::vector<ComputerPlayer*> computerPlayers_;   // AddComputerPlayer
	CombatCallins hostCombatCallins_;                 // what SetCombatCallins was given (combatCallins_ adds the listener)
	bool inFrameStart_ = false;                       // inside listener_->GameFrame (not synced state)
	GameResult gameResult_;
	// The ground move system's entities (Sim::registry's GroundMoveType
	// storage) in storage order. The single-threaded passes over it
	// (UpdatePreCollisions, with the skids; Update) go from the last to the
	// first, as entt iterates; removal puts the last in the removed one's place.
	std::vector<int> groundMoveOrder_;
	void GroundMoveConnect(const Unit& u);
	void GroundMoveDisconnect(int unitId);
	const float* createFeatureY_ = nullptr;   // CreateFeatureAt: the height asked for
	void UpdateScriptMove(Unit& u);     // script_move.cpp
	bool factoryUnblocking_ = false;    // stand-in for BAR's unit_factory_unblocking gadget
	int engineVersion_ = kEngine2026_06_08;   // SetEngineVersion
	float mapGravity_ = 130.0f;               // the map's own gravity (Init), for ApplyEngineVersion
	SimObjectIDPool unitIdPool_;        // empty = lowest free id (see SetUnitIdPool)
	std::vector<uint8_t> yardmapStatus_;        // per square, YardmapSquareStates
	// structures and features per blocked square, in the order they were put
	// there (a feature as id + RECOIL_MAX_UNITS); squares with nothing are absent
	std::map<int, std::vector<int>> blockingCells_;
	// per square: 1 while blockingCells_ has it (a lookup the complex
	// submersibles' object query skips for the many empty squares)
	std::vector<uint8_t> blockingCellUsed_;
	std::vector<UnitEvent> unitEvents_;
	std::vector<FactoryEvent> factoryEvents_;
	// CBuilderCaches: ids of builders whose reclaim order got as far as its
	// target (pruned when asked, as in Recoil)
	std::set<int> reclaimers_;
	std::set<int> featureReclaimers_;
	std::set<int> resurrecters_;        // CBuilderCaches::resurrecters
	std::vector<int> buildScratch_;
	bool heightMapUpdated_ = false;     // CReadMap::hmUpdated
	// map_bounds.cpp
	void UpdateHeightBounds();
	void TempHoldFire(Unit& u, int cmdID);
	bool processingHeightBounds_ = false;
	float tempMinHeight_ = 0.0f, tempMaxHeight_ = 0.0f;
	uint64_t heightMapEdits_ = 0;       // digest of terrain changes, for the state hash

	std::vector<Unit> units_;           // indexed by id; id == -1 marks a free slot
	std::vector<int> active_;           // live ids in creation order
	size_t slowUpdateCursor_ = 0;
	int frame_ = -1;                    // the first Step() simulates frame 0
	int actingPlayer_ = -1;             // direct_control.cpp
	bool directControlAllowed_ = true;
	int directControlled_ = 0;          // units under direct control now (nothing to do while 0)
	int directJumps_ = 0;               // driven walkers in the air (DirectJump), driven or let go
	bool ready_ = false;
	bool stepped_ = false;
	std::vector<int> allyOfTeam_;       // empty = every team is its own ally team

	// Recoil's quad field: unit ids per 128-elmo cell, in insertion order
	int quadSize_ = 128;
	int numQuadsX_ = 1, numQuadsZ_ = 1;
	std::vector<std::vector<int>> quadUnits_;
	// How many units of an ally team a cell holds (ally team modulo 8: a count
	// of another one only makes a search look). Derived: a search for one side's
	// units passes by the cells that have none without touching a unit.
	struct QuadAllies { uint16_t n[8] = {}; };
	std::vector<QuadAllies> quadAllies_;
	bool QuadMayHave(int qi, int allyTeam) const { return quadAllies_[size_t(qi)].n[allyTeam & 7] != 0; }
	// The cells with units of an ally team (modulo 8; the ninth: with any unit) as
	// bits, 64 cells to a word, whole words to a row.
	static constexpr int QUAD_ANY = 8;
	std::vector<uint64_t> quadBits_[9];
	int quadRowWords_ = 1;
	void QuadBit(int list, int qi, bool on) {
		uint64_t& word = quadBits_[list][size_t((qi / numQuadsX_) * quadRowWords_ + (qi % numQuadsX_) / 64)];
		const uint64_t bit = uint64_t(1) << ((qi % numQuadsX_) % 64);
		word = on ? (word | bit) : (word & ~bit);
	}
	// GetQuads, of them those that hold a unit of the list as each one's turn comes
	// (`cell` may change who stands where)
	template <typename Cell>
	void ForQuadsWith(int list, Vec3 pos, float radius, Cell&& cell) const {
		float maxSqLength;
		int minX, minZ, maxX, maxZ;
		if (!QuadSpan(pos, radius, minX, minZ, maxX, maxZ, maxSqLength)) return;
		const float qs = float(quadSize_);
		for (int z = minZ; z <= maxZ; ++z) {
			const uint64_t* const row = quadBits_[list].data() + size_t(z) * size_t(quadRowWords_);
			const float dz = pos.z - (float(z * quadSize_) + qs * 0.5f);
			const float dzSq = dz * dz;
			for (int x = minX; x <= maxX; ) {
				const uint64_t rest = row[x / 64] >> (x % 64);
				if (rest == 0) {
					x = (x / 64 + 1) * 64;
					continue;
				}
				x += std::countr_zero(rest);
				if (x > maxX) break;
				const float dx = pos.x - (float(x * quadSize_) + qs * 0.5f);
				if (dx * dx + dzSq < maxSqLength) cell(z * numQuadsX_ + x);
				++x;
			}
		}
	}
	bool QuadSpan(Vec3& pos, float radius, int& minX, int& minZ, int& maxX, int& maxZ, float& maxSqLength) const;
	void QuadAdd(int qi, Unit& u);
	void QuadDrop(int qi, Unit& u);             // the last one takes its place, as in the engine
	uint32_t queryStamp_ = 0;
	std::vector<int> quadScratch_;

	// The parts of a step that are independent per unit (worker_pool.h)
	// The units, in active_'s order, that a deleted unit or feature (-1: none) may mean
	// something to: those the *DependentDied functions change. Workers look through them all
	// once, where each of those functions did.
	const std::vector<int>& DependentsOf(int unitId, int featureId);
	std::vector<std::vector<uint32_t>> dependentsFound_;   // a list a worker: indices in active_
	std::vector<uint32_t> dependentsAt_;
	std::vector<int> dependents_;
	WorkerPool workers_;
	// What one worker collects while units work out their pushes: its queries,
	// and what happens in order afterwards (with the place of the unit it is of)
	struct FeatureMoveEvent { int unitId = -1, featureId = -1; Vec3 moveImpulse; };
	struct CollisionScratch {
		std::vector<int> quads, units, features;
		std::vector<uint32_t> stamps;      // per unit: the last query that found it
		uint32_t stamp = 0;
		size_t order = 0;
		std::vector<std::pair<size_t, std::pair<int, int>>> crush;
		std::vector<std::pair<size_t, FeatureMoveEvent>> moves;
		// (lane L, only with collisionCallins_) unit-unit and unit-feature contacts
		std::vector<std::pair<size_t, std::pair<int, int>>> unitHits, featureHits;
	};
	std::vector<CollisionScratch> collisionScratch_;
	std::vector<std::pair<int, int>> unitCollisionEvents_, featureCollisionEvents_;   // lane L
	// The quad field as it is while units work out steering and pushes: what a
	// query tests, cell by cell, without going to the units themselves.
	struct QuadEntry {
		Vec3 pos;
		float radius;
		int id;
		uint16_t cells;
		uint16_t mobile;        // has a move class
		float collRadius;       // of its footprint, as collisions take it
		float separation;       // UnitDef::separationDistance
	};
	std::vector<QuadEntry> quadEntries_;
	// for collisions: the numbers of the first, cheap test in rows of their own
	std::vector<float> quadX_, quadZ_, quadReach_, quadSep_;
	std::vector<uint32_t> quadStarts_;          // where a cell's begin (one more: where the last's end)
	void SnapshotQuads(bool collisions = true);
	template <typename Hit>
	void QuerySnapshot(const Vec3& pos, float radius, CollisionScratch& scratch, Hit&& hit) const;
	// `near` is a cheap test of a row of entries that lets everything through `hit`
	// would take: near(first, count, flags)
	template <typename Near, typename Hit>
	void QuerySnapshotNear(const Vec3& pos, float radius, CollisionScratch& scratch, Near&& near, Hit&& hit) const;
	template <typename Cell>
	void ForQuads(Vec3 pos, float radius, Cell&& cell) const;
	CollisionScratch ownCollisionScratch_;
	std::vector<uint8_t> traversal_;            // per active unit: how far its traversal plan goes
	void HandleAllObjectCollisions();
	void CommitCollisionEvents();
	void UpdateTraversalPlans();

	// features, in creation order; featureIndex_[id] is the position in
	// features_ or -1
	std::vector<Feature> features_;
	std::vector<int> featureIndex_;
	std::vector<std::vector<int>> quadFeatures_;      // feature ids per quad, in insertion order
	void HandleMovingFeatureCollision(Unit& collider, const Feature& collidee, float colliderSpeed, float colliderRadius, float collideeRadius,
	                                  const Vec3& separationVect, CollisionScratch& scratch);
	void ProcessFeatureMoveEvents();
	std::vector<FeatureMoveEvent> featureMoveEvents_;       // found this frame (feature_push.cpp)
	std::vector<std::pair<int, int>> featureCrushEvents_;   // (unit id, feature id) found this frame
	std::vector<int> featureScratch_;
	std::vector<int> updateFeatures_;                 // CFeatureHandler::updateFeatures, ids in queue order
	bool updatingFeatures_ = false;
	uint32_t featureRevision_ = 0;
	int nextFeatureId_ = 0;
	int dyingFeatures_ = 0;
	SyncedRNG rng_;                                   // Recoil's gsRNG: every synced draw of the match
	std::vector<int> felledFeatures_;                 // trees felled this frame, for ConstructionCallins::featureDestroyed

	// ---- the frame's systems (sim.cpp, in Step's order; barsim/systems.h) ----
	struct SystemEntry { void (Sim::*run)(); SystemInfo info; };
	static const SystemEntry kSystems[SYSTEM_COUNT];
	void (*systemDone_)(void* data, size_t system) = nullptr;
	void* systemDoneData_ = nullptr;
	void SysFrameStart();
	void SysGameFrame();
	void SysDyingFeatures();
	void SysExplosions();
	void SysHeightBounds();
	void SysSmoothMesh();
	void SysMapDamage();
	void SysDeleteUnits();
	void SysTraversalPlans();
	void SysHeadings();
	void SysUnitPositions();
	void SysPreCollisions();
	void SysCollisions();
	void SysMovers();
	void SysAircraft();
	void SysTrapChecks();
	void SysQueueDeletes();
	void SysUnitLosStates();
	void SysSlowUpdates();
	void SysUnits();
	void SysWeaponVectors();
	void SysWeapons();
	// 2026.11.06 (854eeec45): the physical-state call-ins of SysUnitsSplit wait for the weapon vectors
	struct DeferredStateEvent { int unit; uint8_t changed; };
	std::vector<DeferredStateEvent> deferredStateEvents_;
	void SendDeferredPhysicalStateEvents();
	void SysPaths();
	void SysProjectiles();
	void SysFeatures();
	void SysUnitScripts();
	void SysPostAnimation();
	void SysEnvironment();
	void SysSight();
	void SysIntercepts();
	void SysTeams();
	void SysPlayers();
	void SysGameFramePost();
	// (check build: the sections' digests before a sampled frame and after each
	// system; per system and section, how often a section changed)
	bool CheckSystemsBegin();
	void CheckSystem(size_t index);
	HashSections SectionDigests() const;
	bool sysCheckFrame_ = false;
	HashSections sysCheckLast_;
	std::vector<uint32_t> sysChanged_;                // [system * HASH_SECTIONS + section]
	int sysCheckFrames_ = 0;

	// ---- SIM-WEAP (lane W of SIM-FULL: Recoil's weapon features BAR does not
	// use; docs/SIM_RECOIL_FEATURE_INVENTORY.md). Nothing here runs for BAR's
	// definitions, and none of it is hashed unless it is used. ----
	// weapon_beam.cpp: CBeamLaser's sweep fire
	void BeamLaserUpdatePosAndMuzzlePos(Unit& u, Weapon& w);
	float BeamLaserSweepTargetDist2D(const Weapon& w) const;
	Vec3 BeamLaserGetSweepFireDir(Unit& u, Weapon& w);
	void BeamLaserUpdateSweep(Unit& u, Weapon& w);
	void WeaponUpdateBase(Unit& u, Weapon& w);          // CWeapon::Update (weapon_base.cpp)
	// weapon_emg.cpp: CEmgCannon / CEmgProjectile, CRifle
	void EmgCannonFireImpl(Unit& u, Weapon& w, bool scriptCall);
	void UpdateEmgProjectile(Projectile& p);
	void RifleFireImpl(Unit& u, Weapon& w, bool scriptCall);
	// weapon_shield.cpp: a repulsor's push (CWeaponProjectile::ShieldRepulse and
	// the subclasses' overrides: 0 = untouched, 1 = bounced at once, 2 = pushed this frame)
	int ProjectileShieldRepulse(Projectile& p, const Vec3& shieldPos, float shieldForce, float shieldMaxSpeed);
	bool ShieldIsRepulsing(const Weapon& w, int projectileId) const;
	std::vector<std::pair<int, int>> repulsorWeapons_;   // (unit id, weapon number) of every repulsor; not state
	// weapon_flare.cpp: CUnit::IncomingMissile, CFlareProjectile
	void UnitIncomingMissile(Unit& u, int missileId);
	void UpdateFlareProjectile(Projectile& p);
	std::vector<int> flareUnits_;                        // units that can drop flares; not state
	// a projectile's death, for what SIM-WEAP's features keep of it (CObject's
	// death dependences: DEPENDENCE_INCOMING, DECOYTARGET, REPULSED)
	void WeapProjectileDied(int projectileId, ProjectileType type);
	void WeapUnitDeleted(int unitId);
	// ==== lane L (SIM-LUA): private state of the blocks above ====
	// -- terrain --
	std::vector<float> mapFileCorner_;                // empty: originalCorner (Lua has not changed it)
	std::vector<uint16_t> buildingMask_;              // empty: 1 everywhere (BuildingMaskMap)
	std::map<int, std::string> terrainTypeNames_;     // Spring.SetTerrainTypeData's name
	std::map<int, bool> terrainTypeTracks_;           // and receiveTracks
	void LuaTerrainEdit(uint64_t a, uint64_t b);      // into heightMapEdits_, for the state hash
	// -- MoveCtrl --
	std::map<int, ScriptMoveSettings> scriptMoveSettings_;   // by unit id; Enable / Disable erase
	// CScriptMoveType::Update with settings (false: the unit has none, the
	// plain UpdateScriptMove runs), its CheckLimits and CheckNotify (true: the
	// listener's MoveCtrlNotify disabled MoveCtrl), CSolidObject::
	// SetDirVectorsEuler and UpdateDirVectors with a given smoothing
	bool ScriptMoveFrameWithSettings(Unit& u);
	bool ScriptMoveCheckLimits(Unit& u, ScriptMoveSettings& s);
	bool ScriptMoveCheckNotify(Unit& u, ScriptMoveSettings& s);
	void ScriptMoveSetDirVectorsEuler(Unit& u, const Vec3& angles);
	void ScriptMoveUpdateDirVectors(Unit& u, bool useGroundNormal, bool useObjectNormal, float dirSmoothing);
	// the settings and a MoveDef other than the definition's, into StateHash
	// (nothing when there are none)
	void HashScriptMove(const Unit& u, StateSink& sink) const;
	// -- units, features, projectiles --
	std::vector<uint8_t> allyAllies_;   // [a * allyAlliesN_ + b]: allies[b] of ally team a; empty = identity
	int allyAlliesN_ = 0;
	struct UnitLuaCosts { float buildTime = -1.0f, metal = 0.0f, energy = 0.0f; };
	std::map<int, UnitLuaCosts> unitLuaCosts_;   // Spring.SetUnitCosts
	static constexpr int BUILD_POWER_MASK_BITS = GAME_SPEED / 2;   // NanoPieceCache::MASK_BITS
	void LuaObjectsUnitDeleted(int unitId);
	void HashLuaObjects(StateSink& sink) const;
	bool collisionCallins_ = false;
	void ProcessCollisionCallins();
	// ==== end of lane L ====

	// ---- lane M (SIM-MOVE, R-0277): movement, transport, pathfinding ----
	// Recoil features BAR does not use. Keep this lane's declarations here.
	// kamikaze.cpp: CUnit::SlowUpdateKamikaze
	void SlowUpdateKamikaze(Unit& u, bool scanForTargets);
	// transport_unload.cpp: CMobileCAI's UNLOAD_DROP and UNLOAD_LANDFLOOD
	void UnloadUnitsLand(Unit& u);
	void UnloadUnitsDrop(Unit& u);
	void UnloadUnitsLandFlood(Unit& u);
	void UnloadUnitDrop(Unit& u);
	void UnloadUnitLandFlood(Unit& u);
	bool FindEmptyDropSpots(Unit& u, Vec3 startpos, Vec3 endpos, std::vector<Vec3>& dropSpots);
	void GetEnemyUnitsNoLosTest(const Vec3& pos, float searchRadius, int searchAllyteam, std::vector<int>& found);
	// submersible.cpp: the blocking map's objects with heights, for complex
	// submersibles (barsim/path.h)
	struct ObjectQuerySource : BlockingObjectQuery {
		const Sim* sim = nullptr;
		int RangeIsBlockedWithHeights(const MoveDef& md, int xmin, int xmax, int zmin, int zmax, float colliderY,
		                              BlockingObjectQuery::Cache& cache) const override;
		bool ObjectSquares(const MoveDef& md, int x1, int z1, int x2, int z2, uint8_t* out) const override;
		uint8_t ObjectBlockType(const MoveDef& md, int ref, bool colliderInWater, float colliderY) const;
	};
	ObjectQuerySource objectQuery_;
	// the path layer of the unit's own move class (CSolidObject::moveDef, which
	// Spring.MoveCtrl.SetMoveDef may change), not its definition's: what
	// Recoil's pathManager and CGroundMoveType are given (owner->moveDef->pathType)
	int UnitPathType(const Unit& u) const {
		return (u.moveDef != nullptr) ? int(u.moveDef - defs_.moveDefs.data()) : u.def->moveDef;
	}
};

}  // namespace barsim
