// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// A thin wrapper that exposes barsim::Sim to GDScript as `BarSimNative`. It
// holds no game logic: everything it returns comes straight from the core.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/plane.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/quaternion.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/transform3d.hpp>
#include <godot_cpp/variant/vector3.hpp>
#include <godot_cpp/variant/vector4.hpp>

#include "barsim/command_gadgets.h"
#include "barsim/command_frame_gadgets.h"
#include "barsim/command_spawn_drop.h"
#include "barsim/fair_ai.h"
#include "barsim/sim.h"
#include "barsim/worker_pool.h"
#if __has_include("barsim/transport.h")
#define BARSIM_HAS_TRANSPORT 1
#endif
#include "barsim_lua/host.h"
#include "barsim_published.h"
#include "barsim_step_ahead.h"

namespace godot {

class Node3D;

class BarRecoilWatch;

class BarSimNative : public RefCounted {
	GDCLASS(BarSimNative, RefCounted)
	friend class BarBattleFx;                // barsim_battle_fx.h: draws from the columns of the last rows
	friend class BarLockstepGame;            // barsim_net.h: steps it frame by frame of a network match
	friend class BarRecoilWatch;             // barsim_recoil_watch.h: draws the runner's simulation of a watched Recoil match

protected:
	static void _bind_methods();

public:
	~BarSimNative();
	// What the last snapshot was made from (hud_look.h reads it).
	const barsim_godot::UnitsView& told_units() const { return units_.told; }
	// Definitions must be loaded before any init_* call.
	bool load_defs_json(const String& text);

	// Each init_* (re)starts the world on new terrain. False on error; see last_error().
	bool init_flat(int64_t mapx, int64_t mapy, double height);
	bool init_heights(int64_t mapx, int64_t mapy, const PackedFloat32Array& corners);
	bool init_smf(const PackedByteArray& smf, bool override_heights, double min_height, double max_height);

	// Optional terrain data, applied to the next init_* call.
	void set_water_damage(double damage);
	// mapinfo gravity in elmos per second squared (Map::gravity; 130 unless set)
	void set_gravity(double gravity);
	void set_terrain_type(int64_t index, double tank, double kbot, double hover, double ship);
	void set_type_map(const PackedByteArray& types);

	String last_error() const;
	bool is_ready() const;

	int64_t create_unit(int64_t unit_def_id, int64_t team, double x, double z, int64_t heading);
	bool destroy_unit(int64_t unit_id);
	// Sim::KillUnit, as the runner's "destroy" order (the engine's /remove):
	// the unit is dead now, reported destroyed, and deleted on a later frame.
	bool kill_unit(int64_t unit_id);
	// Generic order entry: engine command id, parameters and option bits.
	bool give_order(int64_t unit_id, int64_t command_id, const PackedFloat32Array& params, int64_t options);
	// AI-FAIR: Command's fair opponent plays `team` (barsim/fair_ai.h); options "level"
	// ("easy", "medium"), "gaia_team", "factory" ("bot", "vehicle"). Before the first step.
	bool fair_ai_add(int64_t team, const Dictionary& options);
	Dictionary fair_ai_stats(int64_t team) const;

	void step(int64_t frames);
	// step(1) on a thread of its own (barsim_step_ahead.h). Until it is done
	// whatever else is asked of the simulation waits for it, but for
	// ground_height, which answers from before the step. end_step waits for it.
	void begin_step();
	// Up to `frames` steps one after another, fewer where somebody asks for the simulation meanwhile
	// (not if `whole`).
	void begin_steps(int64_t frames, bool hashed, bool whole);
	// The same, and the state's hash after it on that thread too; begin_hash: only the
	// hash of the state as it is. thread_hash: what the last of them found, "" if that
	// was another frame.
	void begin_step_hashed();
	void begin_hash();
	String thread_hash(int64_t frame) const;
	void end_step();
	bool is_stepping() const;
	// {"steps", "worked_usec" (on the thread), "waited_usec" (for it), "prepared",
	// "remade"} so far.
	Dictionary step_thread_stats() const;
	int64_t frame() const;
	int64_t unit_count() const;
	String state_hash() const;

	// Unit rows in the shape the game client already consumes from its backend.
	// Features (trees, rocks, wrecks). Definitions load after load_defs_json
	// and before init; features are created after init.
	bool load_feature_defs_json(const String& text);
	int64_t create_feature(const String& def_name, double x, double z, int64_t heading, int64_t requested_id, int64_t team);
	// Sim::CreateFeatureAbove: the same, `height_above_ground` elmos above the
	// ground, as a map's feature placer creates its features (BAR's: 5). The
	// feature falls to the ground in the first frames of the match.
	int64_t create_feature_above(const String& def_name, double x, double z, double height_above_ground, int64_t heading, int64_t requested_id, int64_t team);
	// Sim::FinalizePathing: brings the pathfinder up to date with everything
	// placed so far. A match start calls it once the map's features exist and
	// before its units do, as Recoil does when a match has loaded.
	void finalize_pathing();
	// Sim::QueuedPathUpdates: blocks of the pathfinder's quad trees still waiting.
	int64_t queued_path_updates() const;
	// Whether a feature definition is geothermal (a vent), -1 for an unknown name.
	int64_t feature_def_geothermal(const String& def_name) const;
	// Bit 0: on the blocking map, bit 1: units collide with it; -1 for an unknown id.
	int64_t feature_blocking_state(int64_t feature_id) const;
	bool destroy_feature(int64_t feature_id);
	bool set_feature_blocking(int64_t feature_id, bool blocking, bool collidable);
	int64_t feature_count() const;
	int64_t feature_revision() const;
	Array features() const;
	// The rows of features() that differ from the last call of this function
	// and the ids that are gone: {"rows", "removed" (PackedInt32Array), "count",
	// "still" (PackedInt32Array: those of the rows that stand and look as before)}.
	// With `all` every row.
	Dictionary feature_changes(bool all);

	Array units() const;
	Dictionary unit(int64_t unit_id) const;

	// Economy. Ally teams and the metal map go in after init and before any
	// unit; team resources, tidal and wind at any time.
	bool set_ally_team(int64_t team, int64_t ally_team);
	// (mapx/2)*(mapy/2) values, row-major: metal per metal square.
	bool set_metal_map(const PackedFloat32Array& amounts);
	// Sim::SetMaxMetal: the map's maxMetal, the step metal amounts set later
	// are rounded down to.
	void set_max_metal(double max_metal);
	void set_extractor_radius(double radius);
	void set_tidal(double strength);
	void set_wind(double min_strength, double max_strength);
	// Spring.SetTeamResource: "m"/"e" the amount, "ms"/"es" the storage.
	bool set_team_resource(int64_t team, const String& what, double value);
	PackedInt32Array team_ids() const;
	// What Spring.GetTeamResources returns, per resource: current, storage,
	// and the last finished 30-frame interval's pull, income and expense
	// (30 frames = one second, so these are per second). Empty if no such team.
	Dictionary team_resources(int64_t team) const;
	// Presentation rows (barsim_native_fx.cpp).
	void set_presentation_looks(const Dictionary& looks);
	Array projectile_rows(int64_t ally_team);
	// The same, sorted for who draws them: {"rows" (all), "weapons" (those that
	// are no flying pieces), "new_pieces", "gone_pieces" (ids)}. A bound piece's
	// turn to trail smoke comes every `trail_period` frames (BarBattleFx).
	Dictionary projectile_frame(int64_t ally_team, int64_t trail_period);
	// A flying piece's own node: moved by place_pieces, `frames_ahead` of the
	// last simulation frame along its velocity and spin.
	bool bind_piece(int64_t projectile_id, Object* node, const Vector3& scale, const Vector3& center);
	// A flying piece nobody draws: its row stays as it was when it was thrown.
	void leave_piece(int64_t projectile_id);
	void place_pieces(double frames_ahead);
	Dictionary effect_rows(int64_t ally_team, int64_t sequence);
	// Whether these are the rows of the last effect_rows (what BarBattleFx draws).
	bool made_effects(const Array& rows) const;
	// CTeam::statHistory, one row every 15 s and the running one last: columns
	// "frame", "metal_produced", ... (floats, oldest first); {} for no such team.
	Dictionary team_stats(int64_t team) const;
	// What the unit made and used per second, its switch and its storage.
	Dictionary unit_economy(int64_t unit_id) const;
	// What Spring.GetUnitIsBuilding returns: the unit being worked on, or -1.
	int64_t unit_is_building(int64_t unit_id) const;
	// Command ids of the first `limit` orders in the unit's queue.
	PackedInt32Array unit_queue(int64_t unit_id, int64_t limit) const;
	// The queue tags of the same orders (what CMD_REMOVE names an order by).
	PackedInt32Array unit_queue_tags(int64_t unit_id, int64_t limit) const;
	// The first `limit` orders of a unit's queue: {"command_id", "options",
	// "params" (PackedFloat32Array), "tag"}, for drawing the queue.
	Array unit_orders(int64_t unit_id, int64_t limit) const;
	double wind_strength() const;

	// Construction. Set-up as sim/tools/barsim_run.cpp does it for a scenario.
	// Unit scripts: `dir` holds model_pieces.json and scripts/ as written by
	// sim/oracle/export_scripts.py. After load_defs_json and before init; every
	// unit created afterwards gets its script (see Sim::SetScriptLibrary).
	bool load_script_library(const String& dir);
	// Sim::SetUnitIdPool: Recoil's shuffled unit ids. After init, before any unit.
	bool set_unit_id_pool(int64_t seed, int64_t draws_before);
	// Stand-ins for BAR Lua gadgets that change what the engine does, the same
	// five the runner knows ("barGadgets", barsim/command_gadgets.h):
	// "unit_reclaim_fix", "unit_mex_upgrade_reclaimer", "unit_factory_unblocking",
	// "unit_refund_on_lab_reclaimed" and "unit_prevent_lab_hax2", the stream
	// and combat ones, and "unit_preaim", "unit_continuous_aim" and
	// "unit_dgun_behaviour", which act inside a frame (barsim/command_frame_gadgets.h;
	// leave the first two out when BAR's own gadgets run in Lua). The list
	// replaces the one before. False,
	// and nothing changed, for a name it does not know.
	bool set_bar_gadgets(const PackedStringArray& names);
	// Sim::TakeUnitEvents since the last call: {"type": "created" | "finished"
	// | "destroyed", "frame", "unit_id", "unit_def_id", "team_id", "position",
	// "facing", "builder_id", and for "destroyed" also "attacker_id" and
	// "reclaimed"}.
	Array take_unit_events();
	// What a builder is doing: the unit it builds, what it reclaims, whether it
	// is levelling ground, what its script is, whether its yard is open, whether
	// it is off the blocking map until finished and whether it is dead. Empty
	// for an unknown unit.
	Dictionary unit_builder(int64_t unit_id) const;
	// A factory's production state, empty for anything else: {"unit_id",
	// "repeat" (Sim::GetUnitRepeat), "building_unit_id" (-1 = none),
	// "building_unit_def_id", "build_progress" (of that unit, 0 without one),
	// "yard_open", "in_build_stance", "waiting" (a WAIT at the front of the
	// queue), "queue_size" (entries, cancelled ones included), "build_queue"
	// (Sim::GetRealBuildQueue: Array of [unit_def_id, count] runs in order),
	// "counts" (Sim::GetFactoryCounts: {unit_def_id: queued}), "rally"
	// (Sim::GetFactoryRallyOrders: Array of {"command_id", "options",
	// "params"}), "script" ("none", "cob", "cob_lua_stand_in" for a factory
	// whose Lua script BAR runs in place of the .cob, or "null")}.
	Dictionary unit_factory(int64_t unit_id) const;
	// The same for what is only shown: while a step is under way, as it stood before that step
	// (nobody waits for it; what is asked for the first time does). Exact when none is.
	Dictionary seen_unit(int64_t unit_id);
	Dictionary seen_builder(int64_t unit_id);
	Dictionary seen_factory(int64_t unit_id);
	Array seen_orders(int64_t unit_id, int64_t limit);
	Dictionary seen_result();
	int64_t seen_command_descs_revision();
	// Sim::Pos2BuildPos and Sim::TestUnitBuildSquare: {"position", "status"
	// (0 blocked, 1 occupied, 2 reclaimable, 3 open), "feature_id"}.
	// With `ally_team` >= 0 (and line of sight on) a site that only a unit this
	// ally team does not see stands on counts as open, as for its build orders.
	Dictionary test_build_square(int64_t unit_def_id, double x, double z, int64_t facing, int64_t ally_team);
	// Corner heights that changed since the last call (or since init), as
	// tiles of tile_size x tile_size corners: {"tile_x", "tile_z", "x1", "z1",
	// "width", "height", "samples" (row-major)}, in ascending tile order.
	// With `ally_team` >= 0 and line of sight on, a corner's new height is held
	// back until the corner is in that ally team's sight (CReadMap's unsynced
	// height map, HeightMapUpdateLOSCheck): the samples are what it has seen.
	Array take_changed_height_tiles(int64_t tile_size, int64_t ally_team);
	// Every piece of the unit's model as the script engine holds it right now:
	// what Recoil's LocalModelPiece::GetModelSpaceMatrix gives per piece, in
	// LocalModel order (depth first, children in file order). {"unit_id",
	// "generation" (how many units have had this id, so a recycled id is told
	// apart), "frame", "model" (lower-case model path), "piece_count", "hash"
	// (of all matrices and visibility flags), "matrices" (16 floats per piece,
	// column major, model space), "visible" (one byte per piece, the script's
	// show/hide)}. When `known_hash` equals the current hash the two arrays are
	// left out. Empty for an unknown unit and for a sim without a script
	// library or a unit whose model it does not know. Reads a copy: the
	// simulation's state, cached transforms included, is not touched.
	Dictionary unit_piece_pose(int64_t unit_id, int64_t known_hash) const;

	// ---- a match as BAR starts one: the synced random stream, combat, Lua ----
	// DefTable::LoadCombatDefsJsonText (combat_defs.json: weapons, armor classes,
	// hit volumes, death explosions, corpses). After load_defs_json and before
	// load_feature_defs_json and init, as the runner loads it.
	bool load_combat_defs_json(const String& text);
	// Sim::SetMapHardness: mapinfo maphardness and each terrain type's hardness.
	void set_map_hardness(double map_hardness, const PackedFloat32Array& terrain_type_hardness);
	// Sim::SetSyncedRandomSeed: the match seed. After init and before any unit
	// and before lua_start (which puts the stream back here once BAR's Lua has
	// loaded: Recoil's NETMSG_RANDSEED).
	bool set_synced_random_seed(int64_t seed);
	bool set_group_paths(bool on);
	bool set_direct_control_allowed(bool on);
	int64_t unit_direct_controller(int64_t unit_id) const;
	int64_t synced_random_position() const;
	// Sim::SetWindVector: the wind the match starts with.
	void set_wind_vector(double x, double z);
	// Sim::SetUnitParalyzeDamage (Spring.SetUnitHealth{paralyze = value}).
	bool set_unit_paralyze_damage(int64_t unit_id, double value);
	// A start unit in a match whose gadgets do not run in Lua: BAR's
	// game_initial_spawn drop (barsim/command_spawn_drop.h, as the runner):
	// MoveCtrl on, `paralyze_damage` (unless negative), every blocking flag off
	// until frame 90.
	bool start_unit_spawned(int64_t unit_id, double paralyze_damage);
	// Creates the Lua host (sim/lua) that runs BAR's own gadgets on this sim.
	// After init, the ally teams, the metal map, the id pool and the seed, and
	// before any feature or unit. `config`: {"vfs_dir", "lua_defs_dir",
	// "gadgets" (PackedStringArray of file base names), "mod_options"
	// ({String: String}), "teams" (Array of {"team", "ally_team", "side",
	// "leader", and for a team a Lua AI plays "is_ai" (bool), "lua_ai" (the
	// short name in the game's LuaAI.lua, "SimpleAI") and "ai_name"}),
	// "gaia_team", "player_team", "spectator", "echo"}. Returns {"ok", "error",
	// "gadgets" (those the handler holds after loading), "load_failures"}.
	// GamePreload and GameStart are called by step() just before frame 0. The
	// gadget stand-ins chosen with set_bar_gadgets stay installed next to it
	// (the caller leaves out the ones Lua runs).
	Dictionary lua_start(const Dictionary& config);
	// lua_start's "start_pos_type" (CGameSetup::startPosType; 2: chosen in the game)
	// and "start_boxes" ({ally team: [left, top, right, bottom]} as shares of the
	// map: the start script's startrect) say how the commanders are placed. With 2,
	// each player places his team's before the first step (BAR's pregame):
	// start_position is NETMSG_STARTPOS, asked of BAR's gadgets (AllowStartPosition:
	// inside the box, ground the start unit can stand on) and kept by the team if
	// they allow it; BAR's game_initial_spawn places the AIs' and anyone's not
	// placed (GuessStartSpot) in GameStart. The first start_position runs
	// GamePreload first (Recoil loads, then the pregame); step() runs it otherwise.
	// Returns whether it was taken; false after the first step.
	// lua_start's "start_polygons" ({ally team: PackedFloat64Array [x0, z0, ...] in elmos},
	// STARTBOX-2): boxes that are polygons; a start outside its ally team's is refused
	// here before BAR's gadgets are asked, as BAR's newer AllowStartPosition does.
	bool start_position(int64_t player, int64_t team, int64_t ready, double x, double z);
	// The map's own LuaGaia (BAR's maps: the feature placer), run once as a
	// secondary host with the same data directories. Returns the number of
	// features the sim has afterwards, -1 on failure (see last_error()).
	int64_t lua_run_gaia();
	bool lua_active() const;
	PackedStringArray lua_errors() const;
	String lua_api_gaps() const;
	// What BAR's gadgets asked for with Spring.SpawnCEG since the last call
	// (LuaHost::TakeEffectEvents), in order: rows of {"frame", "name" (no
	// "custom:"), "position", "direction", "radius", "damage"}. Presentation
	// only: nothing in the simulation depends on it. Empty without Lua.
	Array take_lua_effects();
	// (FX-26) The unit-script lights and distortions since the last call: 4 numbers each (unit
	// id, which of its kind's lights from 1, a parameter, 1 for a distortion). Presentation only.
	PackedFloat32Array take_script_fx();
	// (FX-27) Where BAR's tree feller spawned its treeburn flames since the last call (x, y, z,
	// size; native effects only), for Command's rendered fire on the burning tree.
	PackedFloat32Array take_tree_burns();
	std::vector<float> tree_burns_;
	// (FX-26) Where a unit's named piece (and a point on it) was last drawn; empty when not drawn.
	PackedFloat32Array unit_piece_point(int64_t unit_id, const String& piece, const Vector3& off) const;
	// Who is spraying nano particles this frame, for the client to draw
	// (CBuilder::CreateNanoParticle; nothing synced): one row per builder or
	// factory with a build, repair or reclaim target, {"unit_id", "team_id",
	// "kind" ("build" | "reclaim"), "target_position" (the target's midpoint),
	// "target_radius", "nano_pieces" (model piece indices the script has
	// named, PackedInt32Array; may be empty)}.
	Array nano_emitters() const;
	// LuaHost::RunString in the synced state: {"ok", "result"}.
	Dictionary lua_eval(const String& code);
	// The same for code that only reads: what the last step prepared still holds.
	Dictionary lua_read(const String& code) const;
	// The same in LuaRules' unsynced half (tests, tools: what a Lua AI such as STAI
	// thinks); {"ok": false} when that half does not run. Nothing synced is touched.
	Dictionary lua_read_unsynced(const String& code) const;
	// BAR's own definition files run in a Lua state of their own (a second
	// host on a scratch sim, so nothing is drawn from this match's stream):
	// "name<TAB>explosiongenerator" per weapon definition, one per line. The
	// engine does not show Lua a weapon's explosion generator, so the exported
	// definitions lack it. Empty on failure (see last_error()).
	String lua_weapon_effects(const String& vfs_dir, const String& lua_defs_dir);
	// Sim::Projectiles: {"projectile_id", "piece" (bool), "weapon" (bool),
	// "type" ("piece", "explosive" (a Cannon's shell), "beam_laser" (a beam's
	// row: it does not move, "position" is its start and "target_position"
	// its end, and it lives "ttl" more frames), "laser" (a LaserCannon's
	// bolt: "cur_length", "max_length", "intensity"), "missile", "fire_ball"
	// (the D-gun's ball), "starburst" (a vertical-launch missile)),
	// "weapon_num" (the owner's weapon, from 0), "ttl", "start_position",
	// "target_position", "target_unit_id" (-1 = none),
	// "weapon_def_id" (engine id, -1 for a piece), "owner_id", "owner_def_id",
	// "team_id" (the owner's, -1 when it is gone), "ally_team_id", "position",
	// "velocity", "direction", "radius", "gravity", "age", "piece_index",
	// "model_piece_index" (a flying piece's index in its model's piece order,
	// -1 for a weapon or once the owner is gone), "explode_flags",
	// "spin_angle", "spin_axis"}.
	// With `ally_team` >= 0 and line of sight on only those that ally team may
	// draw (CProjectileDrawer::CanDrawProjectile: its own, or in its sight; a
	// beam when either end is), and the owner's and the target's unit id are
	// -1 for a unit it does not know of.
	Array projectiles(int64_t ally_team) const;
	// Sim::TakeCombatEvents since the last call: {"type" ("explosion",
	// "unit_damaged", "feature_damaged", "feature_created",
	// "projectile_created", "projectile_destroyed", "crater", "self_destruct",
	// "piece_exploded", "weapon_fired", "beam_fired", "script_sfx"), "frame",
	// "a", "b", "c", "weapon_def_id", "f", "g", "position", "direction",
	// "target"}; what a, b, c, f and g mean per type is in barsim/combat.h
	// (CombatEvent).
	Array take_combat_events();
	// Spring.AddUnitDamage(unit, damage, 0, attacker): Sim::AddUnitDamage, the
	// same damage whatever the armor class (cheats, tools and tests).
	bool add_unit_damage(int64_t unit_id, double damage, int64_t attacker_id);
	// Spring.SetUnitHealth(unit, health): Sim::SetUnitHealth (capped at the
	// unit's maximum; BAR's "/luarules halfhealth" cheat is this for every
	// unit, and the runner's "halfhealth" order).
	bool set_unit_health(int64_t unit_id, double health);
	// One weapon definition by the engine's id, as the core loaded it: {"id",
	// "name", "type", "damage_area_of_effect"}. Empty when unknown.
	Dictionary weapon_def(int64_t engine_id) const;
	// Sim::GetGameResult, what BAR's own rules have decided (game_end and
	// game_team_com_ends in Lua; nothing ever ends without them): {"over",
	// "frame" (-1 until over), "winning_ally_teams" (PackedInt32Array; empty
	// while undecided, and for a draw), "team_deaths" (Array of {"team",
	// "frame"}, in order)}.
	Dictionary game_result() const;
	// A unit's weapons in mount order: {"weapon_num", "weapon_def_id" (engine
	// id), "range", "reload_frame" (the next frame it can fire),
	// "target_type" ("none", "unit", "pos", "intercept"), "target_unit_id",
	// "target_position", "user_target", "salvo_left", "unported_salvos" (shots
	// of a weapon class the sim does not fire yet)}. Empty for an unknown unit.
	Array unit_weapons(int64_t unit_id) const;
	// What the UI sends to LuaRules (Spring.SendLuaRulesMsg): gadgets hear
	// RecvLuaMsg before the next frame. False without Lua.
	bool send_lua_rules_msg(const String& message);
	// A Lua AI that thinks in LuaRules' unsynced half (STAI), run on this machine
	// (lua_start's "local_ai_controller"): what it sent since the last call, as
	// [frame, bytes] rows for the match record; replay_ai_message hands a recorded
	// one to the gadgets as the AI's (player 0's) message; finish_ai_catch_up ends a
	// resumed match's catch-up, after which the AI's own messages count again.
	Array take_ai_messages();
	void finish_ai_catch_up();
	bool replay_ai_message(const PackedByteArray& bytes);
	bool runs_local_ai() const;
	// NETMSG_LUAMSG's limit (a 16-bit size with an 8-byte header)
	static constexpr size_t MAX_AI_MESSAGE = 65535 - 8;
	// Recoil's native Skirmish AIs (BARb) through sim/ai_host (lane A): each AI in a
	// process of its own, given Recoil's events where its EngineOutHandler gives them
	// and answered from this Sim; what it orders comes back as Recoil's network packets
	// (NETMSG_AICOMMAND, AISHARE, STARTPOS), applied before the next frame. After
	// lua_start, before the first step: {"host" (barsim_ai_host), "ais": [{"team",
	// "library", "data_dir", "options": {}}], "vfs_dir", "lua_defs_dir", "constants"
	// (lua_constants.json), "def_export" (optional: Recoil's answers for these unit
	// and weapon definitions; "def_export_features" true: its features too, the
	// export's map only), "write_dir", "setup_script",
	// "sides" {team: side}, "deliver" (false: a network match's lockstep carries the
	// packets, BarLockstepGame), "catch_up" (a resumed match: what the AIs order is
	// dropped until finish_ai_catch_up)} -> {"ok", "running", "error"}.
	// The packets go into the match record (take_skirmish_ai_packets: [frame, text]),
	// whose replay gives them back (apply_skirmish_ai_packet) without the AIs: BARb is
	// not frame-reproducible even on Recoil (sim/ai_host/README.md, P1).
	Dictionary skirmish_ai_start(const Dictionary& config);
	// Recoil's map damage on or off for the match (GameSetup DisableMapDamage, BAR's mod
	// option disablemapdamage: the dummy map damage; Sim::CombatRules::mapDamage). Before
	// the first step.
	bool set_map_damage(bool enabled);
	Array take_skirmish_ai_packets();
	bool apply_skirmish_ai_packet(const String& text);
	// {"running", "packets", "applied", "refused"}
	Dictionary skirmish_ai_status() const;
	void skirmish_ai_stop();
	static constexpr size_t MAX_AI_PACKET = 4096;   // a packet's text (PlayerAction::MAX_MESSAGE)
	// The unit's command list as BAR's gadgets left it (custom orders with their
	// names, states, tooltips; hidden and disabled entries): [] while Lua has not
	// built it, then the engine's list stands. Each: command_id, command_type, name,
	// action, cursor, texture, tooltip, queueing, hidden, disabled, show_unique,
	// only_texture, params (a state: params[0] the current index, then the names).
	Array unit_command_descs(int64_t unit_id) const;
	int64_t command_descs_revision() const;   // changes when any unit's Lua command list does
	// A player's sharing through BAR's rules (LuaHost::ShareResources asks
	// AllowResourceTransfer; SetShareLevel asks AllowResourceLevel). The first
	// returns {"metal", "energy"} as moved. Without Lua nothing happens.
	Dictionary share_resources(int64_t from_team, int64_t to_team, double metal, double energy);
	// A player gives a unit (NETMSG_SHARE): Sim::ChangeUnitTeam, not captured.
	// The orders BAR's clients then give are the caller's.
	bool give_unit(int64_t unit_id, int64_t to_team);
	// LuaHost::PlayerResigned: the local player becomes a spectator, what becomes
	// of his team is BAR's rules'. False without Lua.
	bool resign();
	// Recoil's /take in a match of one player: every allied team but `team` gives it all it
	// has (in it they are the AIs'); how many teams gave. Online: BarLockstepGame::take.
	int64_t take(int64_t team);
	bool set_share_level(int64_t team, double metal_level, double energy_level);
	// BAR's own definition files, run as for lua_weapon_effects: {"weapons"
	// (that function's answer), "unit_sfx" ("name<TAB>generator,generator,..."
	// per unit definition with sfxtypes.explosiongenerators, in their order:
	// what a script's EmitSfx(1024 + n) names), "error"}.
	Dictionary lua_def_effects(const String& vfs_dir, const String& lua_defs_dir);

	// ---- line of sight (sim/README.md, "For the client (line of sight)") ----
	// Sim::EnableLos with sensor_defs.json's text: unit sensor values and mod
	// rules. After init and before lua_start and any unit. `num_ally_teams`:
	// highest ally team + 1, Gaia's included.
	bool enable_los(const String& sensor_defs_json, int64_t num_ally_teams);
	bool los_enabled() const;
	// Sim::SetGlobalLos: the ally team sees everything that is not cloaked.
	bool set_global_los(int64_t ally_team, bool on);
	// {"width", "height", "square_elmos"}; empty without line of sight.
	Dictionary los_grid_info() const;
	// Changes whenever the grid may answer differently.
	int64_t los_grid_revision(int64_t ally_team) const;
	// Sim::GetLosGrid as four bytes a square, 0 or 255: in sight, on radar, in
	// air sight, jammed by this ally team. Row by row from z = 0.
	PackedByteArray los_grid_rgba(int64_t ally_team) const;
	// from + (to - from) * amount per byte (the fog texture between two grids).
	PackedByteArray mix_bytes(const PackedByteArray& from, const PackedByteArray& to, double amount) const;
	bool is_pos_in_los(double x, double y, double z, int64_t ally_team) const;
	bool is_pos_in_air_los(double x, double y, double z, int64_t ally_team) const;
	// Sim::GetUnitVisibility: {"in_los", "in_radar", "prev_los", "cont_radar",
	// "typed", "ghost", "cloaked", "position" (where it is believed to be)}.
	// Everything in sight without line of sight. Empty for an unknown unit.
	Dictionary unit_visibility(int64_t unit_id, int64_t ally_team) const;
	// Sim::TakeLosEvents since the last call: {"type" ("entered_los",
	// "left_los", "entered_radar", "left_radar", "cloaked", "decloaked",
	// "seismic_ping"), "frame", "unit_id", "ally_team_id", "position", "strength"}.
	Array take_los_events();
	// The unit rows an ally team may be sent: its own and allied units in full,
	// enemies in sight without their orders and states (when line of sight is
	// on), radar contacts as {"unit_id", "visibility" "radar", "position" (the
	// believed one), "team_id", "ally_team_id", "enemy", "typed" and, typed,
	// "unit_def_id"}, nothing of anything else. Every row has "visibility" and
	// "enemy" (another ally team's and not neutral).
	Array known_units(int64_t ally_team);
	// The same rows made from nothing, whatever was told before (tests compare).
	Array known_units_anew(int64_t ally_team) const;
	// Of the last known_units call: the rows of a team's living units in sight, in the
	// same order. The same Array until one comes, goes, dies or changes hands.
	Array own_rows(int64_t team);
	// Counts the known_units calls after which those lists were other ones.
	int64_t unit_sides() const { return sides_; }
	// Icons over the units of the last known_units call: MultiMesh rows (transform,
	// colour, custom data: 20 floats), `lift` above them; of units in sight only with
	// `in_sight`. `table`: definition -> Vector2(atlas cell, -1 none; size), `colors`:
	// team -> Color. {"count", "buffer" (as long as `capacity` instances, or a new
	// capacity), "all" (unit ids, -1 of a contact), "ids", "px" (of units in sight, their
	// icon's width: size * `width`)}; what the tables lack: {"unknown_defs", "unknown_teams"}.
	Dictionary unit_icon_rows(bool in_sight, const Dictionary& table, const Dictionary& colors, double lift, double width, int64_t capacity) const;
	// The units of the last known_units call as a small map shows them, for
	// quad_batch_v1.gd: runs of pictures and, between them, {"plain": {"kind" ("radar",
	// "own", "other_los"), "xz", "selected", "def", "team"}} of those without one, in the
	// units' order. `options`: "map" (Vector2, its size), "rect" (Rect2 on the canvas),
	// "icons" (definition -> [Rect2 region of the atlas, width on the canvas];
	// [] none), "colors" (team -> Color), "selected" (PackedInt32Array), "selected_color",
	// "team" (the viewer's, -1 a spectator's). What lacks is as in unit_icon_rows.
	Dictionary unit_map_quads(const Dictionary& options) const;
	// A draw_texture_rect_region for each of `colors` (eight numbers of `rects` each).
	static void draw_quads(const RID& canvas_item, const RID& atlas, const PackedFloat32Array& rects, const PackedColorArray& colors);
	// What has been told by differences, against the simulation as it stands now (to be
	// asked right after known_units; tests and the periodic check of a debug build): a
	// line for each difference, at most 32. Rows, lists, the drawn units' places.
	PackedStringArray verify_published() const;
	// (tests) Spoils one thing that is kept from step to step, which verify_published
	// must then find: "row", "position", "told", "own", "contacts", "ghosts", "rig",
	// "seen", "cover", "ground", "piece", "texels", "shadows". False: there is none.
	bool spoil_published(const String& what);
	// Which rows of the last known_units call differ from the call before in
	// anything but where the unit is: {"serial" (counts the calls), "changed"
	// and "removed" (unit ids), "index" (unit id -> its row)}. A unit that has only moved is in neither.
	Dictionary unit_changes() const;
	// The units of the last known_units call whose self-destruct countdown runs.
	PackedInt32Array self_destructing() const;
	PackedInt32Array stunned_units() const;   // (FX-21: who crackles; drawn only)
	PackedFloat32Array unit_jets() const;     // (FX-22: aircraft engines in flight, as drawn)
	// (FX-23) BAR's unit lights: the table (sim/data.nosync/unit_lights.json "units"), each
	// light's lamp ready for a MultiMesh with colours (16 floats a lamp), and the strongest
	// near a place (for real lights: 14 floats each)
	int64_t set_unit_light_defs(const Dictionary& units);
	PackedFloat32Array unit_lamps(double now_frames) const;
	PackedFloat32Array unit_lights_near(const Vector3& at, int64_t most, double now_frames) const;
	// (FX-25) BAR's engine flames (airjets: name -> [[piece, r, g, b, width, length]]) and unit
	// heat shimmer (distortions, as the lights), and each drawn unit's shimmer (16 floats each)
	int64_t set_unit_airjet_defs(const Dictionary& airjets);
	int64_t set_unit_heat_defs(const Dictionary& distortions);
	PackedFloat32Array unit_heat() const;
	// Buildings the ally team has seen and does not see now (Recoil's ghosted
	// buildings): as they were when last seen, whether or not they still stand,
	// until their place is seen again. {"ghost_key", "unit_def_id", "team_id",
	// "position", "heading_radians", "build_progress"}. As of the last
	// known_units call, for its ally team.
	Array ghosts();

	// Spring.GetUnitStockpile: {"count", "queued", "progress" (0 to 1, of the
	// missile being made)}. Empty for a unit without a stockpile weapon, and
	// with a core that has no stockpiles yet.
	Dictionary unit_stockpile(int64_t unit_id) const;

	// ---- piece poses written onto model nodes (barsim_native_rigs.cpp) ----
	// Ties a unit to its model's nodes: one Node3D pivot per model piece in
	// LocalModel order and its mesh node (null without one). False when the
	// piece counts differ. A rig of a unit that is gone drops out by itself.
	bool bind_unit_rig(int64_t unit_id, const Array& pivots, const Array& meshes);
	void unbind_unit_rig(int64_t unit_id);
	void clear_unit_rigs();
	// (A second call in the same frame, when the camera has moved, takes only
	// the units that have come into view.)
	// Takes every bound unit's pose of this frame. Units outside the camera's
	// `frustum` (Camera3D.get_frustum; empty = everything) keep what they show,
	// those further than `far_distance` from `camera` follow every
	// `far_interval` frames and are not blended. Returns how many were taken.
	// Ties a unit to its own node and its model's root: position and heading go
	// on the node (its bars and ground decals stay upright), what is left of the
	// unit's axes (an aircraft's bank and pitch, a tank on a slope) on the model.
	bool bind_unit_body(int64_t unit_id, Object* node, Object* model_root);
	// Draws a bound unit's pieces through batches instead of its nodes:
	// `batch_of_piece` (-1 = nothing to draw), each mesh's transform relative to
	// its piece and the model root's relative to the unit. Batches are numbers
	// of the caller's (one per mesh and material). An empty list goes back to
	// the nodes.
	bool set_unit_batches(int64_t unit_id, const PackedInt32Array& batch_of_piece, const Array& mesh_transforms, const Transform3D& root);
	// The batches whose content changed since the last call, as of the last
	// apply_unit_rigs: [batch, instances, MultiMesh buffer (12 floats per
	// instance, padded to a power of two)] for each.
	Array take_unit_batches();
	// Draws a bound unit as a whole: every instance of the `skins` named (numbers
	// of the caller's, one per merged mesh and material) is a unit, whose piece
	// transforms are rows of one texture. `slot_of_piece`: which piece transform
	// of the merged mesh a piece is (-1: it has no mesh); `color` and `damage` go
	// with the unit. An instance's custom data holds the first texel of the
	// unit's block: a texel of colour (rgb) and damage (a), then three per slot,
	// the rows of the mesh's transform in the world (all zero: hidden). An empty
	// `skins` goes back to the nodes.
	bool set_unit_skin(int64_t unit_id, const PackedInt32Array& skins, const PackedInt32Array& slot_of_piece, const Array& mesh_transforms, const Transform3D& root, const Color& color, double damage);
	// What changed since the last call, as of the last apply_unit_rigs: {"rows",
	// "data" (RGBA floats, SKIN_TEXTURE_WIDTH texels a row; empty: nothing
	// moved), "skins": [number, instances, MultiMesh buffer (16 floats each)]}.
	Dictionary take_unit_skins();
	// The skins' pieces for the ray scene, whose rays run no vertex shader (RENDER-PLAN-1). Each row: skin number, the
	// multimesh's and the piece mesh's RIDs, and the slot of each of that mesh's surfaces. Told to the RenderingServer
	// where they have moved; how many transforms were. After take_unit_skins(), which says who is in a skin.
	int64_t put_ray_pieces(const Array& rows, bool all);
	// The first texel of a skinned unit's block, -1 for any other.
	int64_t unit_skin_block(int64_t unit_id) const;
	// The soft shadow under a unit on the ground is drawn by the caller from
	// unit_shadows instead of the unit's own decal, which is shown only where
	// that cannot be (over water). `reach`: the shadow's radius, 0: none.
	bool set_unit_shadow(int64_t unit_id, Object* decal, double reach);
	// MultiMesh buffer (transform and custom data: 16 floats each) of the
	// shadows as of the last apply_unit_rigs: boxes of twice `reach` a side, 36
	// high, at the unit; custom data: the ground's slope in x and z, reach.
	PackedFloat32Array unit_shadows() const;
	// The same, empty when they are as last taken ([0.0]: there is none any more).
	PackedFloat32Array take_unit_shadows();
	// Counts whatever the rigs drew anew (a place, a pose, who shows): while it stays,
	// nothing that stands by them has moved.
	int64_t unit_rig_touches() const { return rig_touches_; }
	// MultiMesh rows (12 floats) of those of `nodes` that show: boxes of `sizes` where they are.
	PackedFloat32Array box_rows(const Array& nodes, const PackedVector3Array& sizes) const;
	// Marks over `nodes` (unit size, where they are), each with its four numbers of `custom`: MultiMesh rows of
	// 16 floats, `room` of them, zeros after the last (command_unit_marks_v1.gd's bars, in one call).
	PackedFloat32Array mark_rows(const Array& nodes, const PackedFloat32Array& custom, int64_t room) const;
	// How far along a ray the ground is (command_map_loader.gd's heights and triangles, looked up `step` apart, then
	// halved to): -1 it starts below it, -2 it meets none, -3 a height is not known.
	static double ray_ground(const PackedFloat32Array& heights, int64_t width, int64_t depth, const Vector4& bounds, const Vector3& origin, const Vector3& ray, double near_t, double far_t, double step);
	// The number of units with nodes, then those whose nodes may be within `margin` and
	// `spread` (a distance for each unit along it) of a ray: a first, rough choice.
	PackedInt32Array unit_nodes_by_ray(const Vector3& from, const Vector3& way, double spread, double margin) const;
	// The number of units with nodes, then those whose nodes are nearer than `reach` to (x, z).
	PackedInt32Array unit_nodes_near(double x, double z, double reach) const;
	PackedVector3Array grass_feet(const Array& ids, const Dictionary& units, const Vector3& camera, int64_t limit) const;
	PackedFloat32Array unit_movers(int64_t frame, int64_t every, double slow, double fast, double near, const Vector3& camera);
	// Writes the pieces of a batched unit onto its (hidden) nodes, for a reader
	// of those nodes (debris, nano spray).
	void sync_unit_nodes(int64_t unit_id);
	// Who is in view, by where the units were last sampled; asks nothing of the
	// simulation.
	void cull_unit_rigs(const Array& frustum);
	// The smaller views of the match that are drawn too (a live map, a second camera),
	// each [where its camera is, its frustum's planes...]: who they see is drawn as well,
	// and not hidden under the main view's icons. Takes effect with the next sample or cull.
	void watch_unit_rigs(const Array& views);
	// What detail the rigs are drawn with from now on, by their size on the screen
	// (screen_detail_v1.gd): {"camera" (Vector3), "pixels" (of one elmo, one elmo
	// away; 0: everything in full), "rates" (PackedFloat32Array: pixels, frames;
	// a unit smaller than `pixels` takes its pose every so many frames, the last
	// pair that holds), "icons" (how much the icons show, 0 to 1), "from", "to" (of
	// that: where a unit under its icon begins to fade and is gone), "ratio" (how
	// many times as wide as the unit its icon must be)}.
	void set_rig_detail(const Dictionary& detail);
	// Bodies that give as they speed up, brake and turn, and kick back when they fire
	// (GEN-2's springs, motion_batch.h): {"on", "sway", "most", "kick", "kick_tilt",
	// "omega", "kick_omega", "damping" (1 by default; less: the body overshoots and
	// bounces, the Toon art style's)}. Off by default: then nothing drawn differs.
	void set_rig_motion(const Dictionary& motion);
	Dictionary rig_motion_stats() const;
	// ANIM-1, drawn only (nothing of the simulation is written; by simulation time, so
	// the same at any number of threads): {"tracks" (tracks roll by side: turning in
	// place rolls them opposite ways), "feet" (legs reach the ground under each foot,
	// the body lowered and leant with the slope), "wrecks" (a unit that is gone dissolves
	// over "wreck_frames" frames, 18 by default)}. Off by default: then nothing drawn differs.
	void set_rig_animation(const Dictionary& animation);
	// {"tracks", "feet", "wrecks", "legged" (bound units with legs), "feet_placed" (of
	// the last apply), "ghosts" (dissolving now), "ghosts_made" (since the start)}.
	Dictionary rig_animation_stats() const;
	// How wide a unit is, in elmos.
	void set_unit_extent(int64_t unit_id, double extent);
	// The damage a skinned unit shows; false for any other.
	bool set_unit_damage(int64_t unit_id, double damage);
	// The units with an icon on the screen now, and how wide it is in pixels: only
	// these may be left out under it.
	void set_unit_icons(const PackedInt32Array& unit_ids, const PackedFloat32Array& pixels);
	// `buffer` (MultiMesh rows of `stride` floats, one for each of `unit_ids`) with
	// the units' places between their last two frames, `lift` above them.
	// Accessibility: whose units these are, as marks on the screen (command_icon_view_v1.gd): one round
	// each, smaller with distance; those that would touch, of one side, one round all of them. From
	// the icons' rows, their side in the red (+2, +4). 16 numbers a mark: a place, the side, its pixels.
	PackedFloat32Array side_marks(const PackedInt32Array& unit_ids, const PackedFloat32Array& buffer, int64_t stride, const Transform3D& camera, const Projection& lens, const Vector2& screen, double least);
	std::unordered_map<int32_t, int32_t> marks_with_;   // unit id -> the first unit of its mark, last time
	PackedFloat32Array place_unit_icons(const PackedInt32Array& unit_ids, const PackedFloat32Array& buffer, int64_t stride, double lift) const;
	// {"shown", "covered" (under icons, not drawn), "fading", "sampled"}: units.
	Dictionary rig_detail_counts() const;
	// Threads that share the rigs' work (1: none; results are the same).
	// One unless told: on a machine whose cores are all taken a helper that is put
	// aside half way holds up the main thread (12 ms a step instead of 8 at load 120).
	void set_rig_threads(int64_t threads) { rig_pool_.SetThreads(int(std::clamp<int64_t>(threads, 1, 8))); }
	int64_t sample_unit_rigs(const Array& frustum, const Vector3& camera, double far_distance, int64_t far_interval);
	// Writes the pieces that move, `alpha` of the way from the pose before to
	// the last one (as PiecePoseView.interpolate). Returns the pieces written.
	int64_t apply_unit_rigs(double alpha);

	// What macOS says of a file without opening it: [flags (stat's st_flags),
	// bytes]; empty for none. SF_DATALESS (0x40000000): its bytes are elsewhere.
	static PackedInt64Array file_metadata(const String& path);
	// A file of the game's data folder as the simulation reads it (barsim::ReadDataFile:
	// packed files unpacked, any other as it is); null when it cannot be read. The one way
	// the scripts read such a file (foundation/sim_data_file_v1.gd).
	static Variant read_data_file(const String& path);
	// BAR's multiplier mod options (multiplier_*) applied to a set of definition
	// files (barsim_lua/multiplied_defs.h): {vfs_dir, data_dir, lua_dir,
	// base_mod_options, mod_options, out_dir, ai_def_export (optional: Recoil's
	// AI definition answers, patched to out_dir/ai_def_export.json)} -> {ok, error, checked, changed,
	// mismatches (the first 20)}. BAR's own Lua runs natively; nothing is read
	// from a recording.
	static Dictionary make_multiplied_defs(const Dictionary& spec);
	int64_t unit_def_id(const String& name) const;
	Dictionary unit_def(int64_t unit_def_id) const;
	int64_t unit_def_count() const;
	double ground_height(double x, double z) const;
	// A ring on the ground as line pairs, made as command_order_overlay_v1.gd's
	// _add_ring makes it in GDScript (the same doubles, the same heights, the
	// same floats): `segments` lines, 2 * segments points.
	PackedVector3Array ground_ring(const Vector3& center, double radius, int64_t segments, double lift) const;
	Dictionary map_info() const;

private:
	struct RowKeys;
	const RowKeys& row_keys() const;
	mutable std::shared_ptr<RowKeys> row_keys_;
	Dictionary unit_row(const barsim::Unit& u) const;
	Dictionary feature_row(const barsim::Feature& f) const;

	barsim::DefTable defs_;
	bool defs_loaded_ = false;
	void keep_thread_hash();
	uint64_t thread_hash_ = 0;
	int64_t thread_hash_frame_ = -1;
	barsim_godot::StepAhead ahead_;          // (before what it guards: destroyed after)
	barsim_godot::SettledPtr<barsim::Sim> sim_{ahead_};
	void keep_ground_view();
	std::vector<float> ground_view_;         // corner heights before the step under way
	std::string error_;
	float water_damage_ = 0.0f;
	std::array<barsim::TerrainType, 256> terrain_types_{};
	PackedByteArray type_map_;

	std::shared_ptr<barsim::ScriptLibrary> script_library_;
	barsim::BarGadgets gadgets_;
	float gravity_ = -1.0f;                 // < 0: the map's default
	std::vector<barsim::Sim::UnitEvent> events_;
	std::vector<float> height_shadow_;      // corner heights as last reported
	std::vector<int32_t> unit_generations_; // by unit id: units created with that id so far
	std::vector<barsim::CombatEvent> combat_events_;
	// what effect_rows has not shown yet, and the client's data for its rows
	std::vector<barsim::CombatEvent> fx_events_;
	struct FxLooks {
		struct Explosion { Dictionary row; Variant dry, wet; int ceg = -1; float aoe = 0, damage = 0; };
		struct Fire { Dictionary row; Variant audio; int salvo_gap = 1; bool sound_trigger = false, beam = false; float damage = 0; };
		std::vector<String> ceg_names;          // of effects, by the number the columns have
		std::unordered_map<std::string, int> ceg_ids;
		std::map<int, std::vector<int>> unit_sfx_cegs;
		int ceg_id(const String& name);
		uint64_t serial = 0;                    // (no two are alike: what is kept by these numbers holds for it alone)
		std::map<int, Dictionary> projectiles;
		std::map<int, Explosion> explosions;
		std::map<int, Fire> fires;
		std::map<int, Array> unit_sfx;          // unit def id -> its explosion generators, as source_ceg records
		std::map<int, double> damages;
		Dictionary piece, unknown, unknown_explosion, piece_explosion, unknown_fire, script_sfx, shield_hit, wreck_smoke, lua_ceg;
		Variant beam_unknown_type;
		Array team_colors;
	};
	std::unique_ptr<FxLooks> fx_;
	struct FxRow {
		Dictionary row, position, velocity, direction, spin_axis, target;
		int serial = 0, weapon_def = 0, owner = -1, age = 0, team = -1, owner_shown = -2, target_shown = -2, model_piece = -1;
		bool piece = false, unread = false;
		// a flying piece and its node
		uint64_t node = 0;
		Vector3 scale, center, at, speed, axis;
		float spin = 0.0f, spin_speed = 0.0f;
		// where its values lie in its dictionaries (find_fx_slots), written there
		enum { PX, PY, PZ, VX, VY, VZ, DX, DY, DZ, AT, SPEED, DIR, TTL, AGE, SLOTS };
		Variant* slots[SLOTS] = {};
		bool slots_looked = false;
	};
	// beside the rows, for who draws from them in here (barsim_battle_fx.cpp):
	// the weapon projectiles (in fx_weapons_' order), the flying pieces whose turn
	// it is to smoke, and what went off (`row`: its place in the effect rows)
	struct FlyingColumn {
		int id = 0, def = -1, ttl = 0;
		float gravity = 0, cur_length = 0;
		bool beam_event = false;
		Vector3 at, speed, dir, target;
	};
	struct TrailColumn { int id = 0, age = 0; Vector3 at, speed; };
	struct EffectColumn {
		enum { LUA_CEG = 1000 };
		int kind = 0;                       // CombatEvent's type, or LUA_CEG
		int row = 0, def = -1, owner = -1, ceg = -1, sfx = 0;
		int64_t sequence = 0;
		bool known = false, sound = false, flash = false, fire = false;
		float damage = 0, aoe = 0, radius = 0;
		Vector3 at, dir, target;
	};
	std::vector<FlyingColumn> fx_flying_;
	std::vector<TrailColumn> fx_trails_;
	std::vector<EffectColumn> fx_effects_;
	Array fx_weapons_, fx_new_pieces_;
	PackedInt32Array fx_gone_pieces_;
	std::unordered_map<int, FxRow> fx_rows_;
	std::unordered_map<int, FxRow> fx_made_;   // rows of what is new, by projectile id (prepare_fx)
	FxRow make_fx_row(const barsim_godot::FlyingView& p) const;
	void find_fx_slots(FxRow& r) const;
	struct {
		Array rows;
		Dictionary shields;
		std::vector<EffectColumn> columns;
		int64_t fires = 0, beams = 0, sfx = 0, skipped = 0, lua = 0, wrecks = 0;
	} made_;                                // effect rows nobody has asked for yet
	int effects_ally_ = -2;                 // effect_rows' ally team, -2: never called
	void make_effects(int ally_team);
	void prepare_fx();
	int fx_serial_ = 0;
	std::map<int64_t, int32_t> fx_last_shot_;   // owner and weapon -> frame of its last shot (salvo start sounds)
	std::map<std::string, Dictionary> fx_cegs_;
	bool fx_visible(const barsim::Vec3& pos, int ally) const;
	int fx_known(int unit_id, int ally) const;
	barsim_godot::SettledPtr<barsim::lua::LuaHost> lua_host_{ahead_};   // after sim_: destroyed first
	bool lua_game_started_ = false;
	bool lua_preloaded_ = false;           // GamePreload has run (start_position or step)
	std::map<int, std::vector<double>> start_polygons_;   // lua_start's "start_polygons"
	bool inside_start_polygon(int team, float x, float z) const;
	void lua_game_preload();
	void take_local_ai_messages();
	bool ai_controller_ = false;           // lua_start's "local_ai_controller"
	bool ai_catch_up_ = false;             // a resumed match catching up: the AI's messages are dropped
	bool ai_deliver_ = true;               // lua_start's "local_ai_deliver": false in a network match, whose
	                                       // lockstep carries them (BarLockstepGame takes ai_messages_)
	std::vector<std::pair<int, std::string>> ai_messages_;   // [frame, message] not yet taken
	// native Skirmish AIs (skirmish_ai_start); destroyed before lua_host_, whose listener it fronts
	struct SkirmishAis;
	struct SkirmishAisDelete { void operator()(SkirmishAis* ais) const; };   // (barsim_native_ai.cpp: the type is whole there)
	std::unique_ptr<SkirmishAis, SkirmishAisDelete> skirmish_;
	std::vector<std::pair<int, std::string>> ai_packets_;    // [frame, packet text] not yet taken
	bool ai_packets_deliver_ = true;
	bool ai_packets_catch_up_ = false;
	int64_t ai_packets_applied_ = 0, ai_packets_refused_ = 0;
	// one packet (aih::PacketText's JSON) applied now, as barsim_run's NetReplay does;
	// `from_player` >= 0: only one the player may send (he leads the AI's team)
	bool apply_ai_packet(const std::string& text, int from_player);
	void skirmish_take_packets();
	void skirmish_after_frame();
	bool seed_set_ = false;
	barsim::BarFrameGadgets frame_gadgets_;   // set_bar_gadgets: the stand-ins inside a frame (barsim/command_frame_gadgets.h)
	barsim::SpawnDropStandIn spawn_drop_;     // start_unit_spawned: game_initial_spawn's drop
	std::vector<std::unique_ptr<barsim::FairAI>> fair_ais_;   // fair_ai_add: the sim calls them each frame
	uint64_t seed_ = 0;
	std::string lua_vfs_dir_, lua_defs_dir_;
	std::vector<barsim::lua::TeamSetup> lua_teams_;   // as lua_start was given them
	uint64_t lua_stream_seed_ = 0, lua_stream_pos_ = 0;   // the stream before the Lua hosts loaded

	bool start(barsim::Map map);
	void reset_match_view();                 // what start() forgets of the match before
	// A watched Recoil match (BarRecoilWatch): the simulation is the runner's, read
	// only while the runner waits; nothing here steps, orders or takes its events.
	bool watch_adopt(barsim::Sim* sim, BarRecoilWatch* watch);
	void watch_release();
	BarRecoilWatch* watch_ = nullptr;
	void apply_gadgets();
	void drain_events();
	void collect_combat_events();
	bool unit_known(int unit_id, int ally_team) const;

	// What the snapshots tell (barsim_published.h), made on the step's thread
	// where there is one: prepare_published, after a step begun by begin_step.
	barsim_godot::Published<barsim_godot::UnitsView> units_;
	barsim_godot::Published<barsim_godot::FlightView> flight_;
	bool ground_moved_ = true, ground_untold_ = true, ground_untold_known_ = false;   // of the step prepared last: against ground_view_, height_shadow_
	int64_t ahead_frame_ = -1;           // the frame the step under way ends on; -1 not known
	uint64_t prepared_touches_ = 0, prepared_ = 0, remade_ = 0;
	void prepare_published();                // on the step's thread
	enum class Ask { Unit, Builder, Factory, Orders, Result, Revision };
	struct Seen { Variant value; uint64_t asked = 0; };
	using SeenKey = std::pair<Ask, std::pair<int64_t, int64_t>>;
	std::map<SeenKey, Seen> seen_;                          // main thread only
	std::vector<std::pair<SeenKey, Variant>> seen_next_;    // what the step's thread makes of those asked for lately
	uint64_t seen_begins_ = 0;
	Variant answer(const SeenKey& key) const;
	Variant seen(const SeenKey& key);
	void keep_seen();                        // before a step begins
	void prepare_seen();                     // after it, on its thread
	// Brings units_.told / flight_.told up to the simulation as it stands.
	void take_units(int ally_team);
	void take_flight(int ally_team);
	std::vector<barsim::LosEvent> los_events_;

	struct RigPiece {
		uint64_t pivot = 0, mesh = 0;       // instance ids
		float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0}, scale = 1.0f;
		Transform3D from, to, written;
		float applied = -1.0f;              // how far of the way it was last written, 1 = there
		bool known = false, due = false, ever = false, vis_due = false;
		int8_t visible = -1;
		int parent = -1;
		int batch = -1;
		Transform3D mesh_rel;               // the mesh relative to the piece
		Transform3D world;                  // of the piece, batched units only
		int slot = -1;                      // of the unit's merged mesh, skinned units only
	};
	// What a sample reads of the simulation, for one unit: made on the step's thread
	// where there is one, taken by the main thread (read_rig, take_rig).
	struct RigRead {
		struct Moved { int piece; float pos[3], rot[3], scale; Transform3D to; };
		struct Shows { int piece; bool visible; };
		int frame = -1;
		bool pieces = false;                // its pieces were read too
		bool known = false, inside = false, tilted_up = false;
		bool same = false;                  // nothing that was read differs from what the rig took last
		Vector3 pos, right, up, front;
		Quaternion turn;
		float yaw = 0.0f, speed = 0.0f, ground = 0.0f, slope_x = 0.0f, slope_z = 0.0f;
		float grid[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};   // the ground around a legged unit (set_rig_animation "feet")
		bool grid_read = false;
		Vector3 velocity;                   // elmos a frame (for the body's sway, set_rig_motion)
		bool sways = false;                 // moves on the ground: it may sway and kick back
		uint8_t bobs = 0;                   // how it rides what holds it up (set_rig_animation "waves"): RigBob
		uint8_t idles = 0;                  // how it stands when still (set_rig_animation "idle", FX-15): RigIdle
		bool busy = false;                  // aiming, a target, building: its script turns its turret (FX-16)
		bool glance_moved = false;          // its script turned the glance piece or the head this step
		int8_t rotor_axis = -1;             // the axis its script turned the rotor about this step, -1 none
		bool flying = false;                // an aircraft not on the ground (FX-22)
		bool still = false;                 // not moving this step
		float bob_phase = 0.0f;             // (from where it is and its id: a swell passes, neighbours differ a little)
		int reload = 0;
		std::vector<Moved> moved;
		std::vector<Shows> shows;
	};
	// (FX-23) one of BAR's unit lights: point 0, beam 1 (far its far end), cone 2 (far its
	// direction, theta its half angle); a colour below 0 is the team's
	struct LightDef { int kind = 0; std::string piece; Vector3 off, far; float radius = 10, color[4] = {1, 1, 1, 1}, color2[3] = {1, 1, 1}, colortime = 0, theta = 0.5f; };
	struct UnitRig {
		RigRead read;
		bool read_pieces = false;           // the step's thread reads its pieces too
		int32_t generation = 0;
		int frame = -1;                     // of the last sample
		bool moving = false;
		std::vector<RigPiece> pieces;
		int dust_frame = -1000;             // when and where unit_movers last looked at it
		Vector3 dust_at;
		uint64_t node = 0, root = 0;        // instance ids of the unit's node and its model's root
		Node3D* body = nullptr;             // (the node itself; only while its instance id still names one)
		Vector3 pos_from, pos_to;
		float yaw_from = 0.0f, yaw_to = 0.0f;
		Quaternion turn_from, turn_to;      // the unit's axes
		bool body_known = false, body_moving = false, tilted = false, tilt_written = false;
		float body_applied = -1.0f;
		bool hidden = false;                // inside a transport: not drawn
		bool batched = false, shown = false, drawn = false, stale = true;
		Transform3D root_rel;
		uint64_t shadow = 0;                // instance id of its shadow's decal
		float shadow_reach = 0.0f, slope_x = 0.0f, slope_z = 0.0f;
		bool shadow_on_ground = false;
		// drawn as instances of merged meshes (set_unit_skin)
		bool skinned = false;
		std::vector<int> skins;
		int block = -1, slots = 0;          // first texel and number of piece transforms
		float look[4] = {1, 1, 1, 0};
		// for what moves on a hull: how far its tracks have rolled (elmos, backwards
		// counts back) and the frame a weapon of it last fired. By simulation time: the
		// roll and the turn (radians) at the last two samples, drawn between them.
		float travel = 0.0f, turned = 0.0f;
		double roll_from = 0.0, roll_to = 0.0, turn_from_sum = 0.0, turn_to_sum = 0.0;
		float track_half = 0.0f;            // how far its tracks are from its middle (elmos)
		// legs (set_rig_animation "feet"): each [joint..., foot] by piece index, whether
		// the foot touches with its tip (spiders), the pieces each joint carries
		struct Leg { std::vector<int> chain; std::vector<std::vector<int>> carried; bool tip = false; Vector3 tip_at; };
		std::vector<Leg> legs;
		bool biped = false;
		float grid[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
		float grid_step = 0.0f;
		Vector3 grid_at;
		bool grid_known = false;
		// gone from the simulation and dissolving (set_rig_animation "wrecks")
		bool ghost = false;
		int ghost_frame = 0;
		int fired = 0, reload = 0;
		// how its body gives (set_rig_motion): pitch, roll (radians), kick back (elmos);
		// view only, nothing of the simulation reads it
		// sway_x, sway_v: the springs at the last sample (the start of the step being
		// drawn); the drawn pose is them a fraction of a step later (sway_pose)
		double sway_x[3] = {0, 0, 0}, sway_v[3] = {0, 0, 0}, sway_goal[3] = {0, 0, 0};
		float sway_pose[3] = {0, 0, 0};
		Vector3 sway_velocity;
		bool sway_known = false, swaying = false;
		// riding the swell, a hovercraft's cushion, a gunship holding in the air
		// (set_rig_animation "waves", ANIM-2): on top of what its script does, a pure
		// function of simulation time; view only
		uint8_t bob = 0;                    // RigBob of the last sample, 0 none
		float bob_phase = 0.0f;
		int bob_frame = 0;                  // the simulation frame its pose is drawn from (sampled or at rest)
		// standing with life (set_rig_animation "idle", FX-15): a bot breathes and shifts its
		// weight, a commander the same, heavier; an engine idles under a vehicle. Grows in as
		// it comes to rest and goes as it moves off; view only
		uint8_t idle = 0;                   // RigIdle of the last sample, 0 none
		int idle_level = 0;                 // frames of rest, up to IDLE_RAMP; falls fast when it moves
		uint32_t idle_hash = 0;             // (its id, mixed: its own pace and phase)
		// looking around while it stands (FX-16): the piece its script turns to aim (aimy1,
		// else turret, else torso) glances from side to side, a head under it a little ahead
		// of it; it gives way to the script the moment the unit aims, builds or its script
		// turns that piece itself. View only
		int glance_piece = -1, glance_head = -1;
		int glance_level = 0;               // frames of glancing, up to GLANCE_RAMP; falls fast when busy
		int glance_script_frame = -1000;    // when its script last turned the glance piece or the head
		bool glance_busy = false;           // of the last sample: aiming, building
		float glance_now[5] = {0, 0, 0, 0, 0};   // where the glance piece, the head and glance_more look, as last drawn
		// a factory's other nano heads (FX-17): each looks about on its own, like the first
		int glance_more[3] = {-1, -1, -1};
		// walking with weight (FX-17, set_rig_motion): a biped's body rolls over the foot it
		// stands on, its shoulders twist against its stride and it leans into its pace, all
		// from where its own script has put its feet; view only
		float walk_speed = 0.0f;            // elmos a frame, of the last sample
		// a parked aircraft's rotor or fan turning over slowly (FX-17, "idle")
		int rotor_piece = -1;
		float rotor_now = 0.0f;             // its turn as last drawn (radians)
		int rotor_since = 0;                // the frame its rest began
		// an aircraft's engines in flight (FX-22, BAR's airjets): its thrust (or jet) pieces,
		// where they were last drawn, and which way is back; read by unit_jets()
		int8_t jet_piece[6] = {-1, -1, -1, -1, -1, -1};
		uint8_t jet_count = 0;
		bool flying = false, jets_drawn = false;
		Vector3 jet_at[6];
		Vector3 jet_back;
		// (FX-25: BAR's own flame for each engine where its table has the unit: colour, width,
		// length, and it points along its piece; jet_way where each was last drawn)
		bool jets_tabled = false, jets_on_ground = false;
		float jet_look[6][5] = {};          // r g b width length
		Vector3 jet_way[6];
		// its lights (FX-23, BAR's unit lights): which of light_defs_[def] on which piece, and
		// where each was last drawn (its place; a cone's direction or a beam's far end)
		struct Lamp { LightDef d; int piece = -1; Vector3 at, far; };
		std::vector<Lamp> lamps;
		bool lamps_drawn = false;
		// its heat shimmer (FX-25, BAR's unit distortions): placed as its lamps are
		std::vector<Lamp> heats;
		bool heats_drawn = false;
		float team[3] = {1, 1, 1};
		int8_t rotor_axis = -1;             // which of its axes its script spins it about in the air (x, y, z), -1 not seen yet
		// its size on the screen (set_rig_detail)
		float extent = 0.0f, icon_px = 0.0f, icon_next = 0.0f;
		uint8_t cover = 0;                  // sixteenths it has faded under its icon
		bool covered = false;               // wholly: neither posed nor drawn
		bool cover_hid = false;             // (its own nodes, where it is drawn by those)
		Vector3 raw_right, raw_up, raw_front, shadow_at;
		float shadow_ground = 0.0f;
		bool raw_known = false, shadow_known = false;
		// left by the threads for the main one to do
		Transform3D node_to;
		// nothing to be blended any more, and what the last look at it found: while
		// nothing differs and the view is the same one, it is left alone
		bool calm = false;
		uint32_t view = 0;                  // rig_view_ when it was last looked at
		int64_t interval = 1;
		bool node_due = false, vis_due = false, piece_vis_due = false, sampled = false, wrote = false, cover_changed = false, taken_ready = false;
	};
	struct RigDetail {
		Vector3 camera;
		float pixels = 0.0f, icons = 0.0f, from = 0.5f, to = 1.0f, ratio = 1.0f;
		std::vector<float> rates;
	} rig_detail_;
	barsim::WorkerPool rig_pool_;
	void helper_priority(int worker) const;
	template <typename F>
	void rig_run(size_t count, size_t block, size_t minimum, F&& f) {
		rig_pool_.Run(count, block, minimum, [&](int worker, size_t begin, size_t end) {
			helper_priority(worker);
			f(begin, end);
		});
	}
	std::vector<std::pair<int, UnitRig*>> rig_list_;
	int rig_reads_frame_ = -1;              // whose snapshot was taken as the step left it: nobody changes it before the rigs are sampled
	float rig_alpha_ = 1.0f;
	uint32_t rig_view_ = 1;                 // counts what decides who is seen and how: camera, detail, icons, bindings
	struct { Vector3 camera; double far_distance = -1; int64_t far_interval = 0; } rig_sampled_for_;
	std::atomic<int64_t> rig_touches_{0};              // counts what was drawn anew
	int64_t shadows_taken_ = -1, bounds_taken_ = -1, rays_taken_ = -1;
	bool rig_sleep_ = std::getenv("BAR_RIG_NO_SLEEP") == nullptr;
	int64_t rig_asleep_ = 0;                // of the last sample
	PackedFloat32Array shadows_kept_;
	bool rig_icons_ = false;
	int64_t rig_sampled_ = 0, rig_ready_ = 0, rig_applies_ = 0, rig_shared_usec_ = 0, rig_nodes_usec_ = 0;
	struct RigMotion {
		bool on = false;
		float sway = 0.004f, most = 0.08f, kick = 0.6f, kick_tilt = 0.03f, omega = 7.0f, kick_omega = 14.0f;
		float damping = 1.0f;      // 1: settles without overshoot; under 1 it bounces (an art style's)
		// (FX-20: what FX-15..17 draw, each its own switch, for measuring what it costs: "life"
		// the standing life (breathing, looking about, parked aircraft, rotors), "walk" the
		// walk's weight; state goes on either way, only the drawing stops)
		bool life = true, walk = true;
	} rig_motion_;
	std::atomic<int64_t> rig_swaying_{0};
	struct RigAnimation {
		bool tracks = false, feet = false, wrecks = false, waves = false, idle = false;
		int wreck_frames = 18;
	} rig_anim_;
	enum RigBob : uint8_t { BobNone = 0, BobShip = 1, BobHoverWater = 2, BobHoverLand = 3, BobAir = 4 };
	std::atomic<int64_t> rig_bobbing_{0};
	static Transform3D bob_pose(const UnitRig& rig, float a);
	enum RigIdle : uint8_t { IdleNone = 0, IdleBot = 1, IdleCommander = 2, IdleVehicle = 3, IdleTurret = 4, IdleAircraft = 5, IdleFactory = 6 };
	static constexpr int IDLE_RAMP = 40;
	static constexpr int GLANCE_RAMP = 30;
	std::atomic<int64_t> rig_idling_{0};
	std::atomic<int64_t> rig_glancing_{0};
	static Transform3D idle_pose(const UnitRig& rig, float a);
	static float idle_glance(const UnitRig& rig, float a, int which);
	static bool glance_free(const UnitRig& rig, int frame);
	static void chain_pieces(UnitRig& rig, const Transform3D& body);
	static Transform3D walk_pose(const UnitRig& rig, float* twist);
	static float idle_rotor(const UnitRig& rig, float a);
	std::atomic<int64_t> rig_walking_{0};
	void find_glance(UnitRig& rig, const barsim::ModelDef* def) const;
	std::atomic<int64_t> rig_feet_placed_{0};
	int64_t rig_ghosts_made_ = 0, rig_ghost_serial_ = 0;
	void find_legs(UnitRig& rig, const barsim::ModelDef* def) const;
	std::unordered_map<std::string, std::vector<LightDef>> light_defs_;
	void find_lamps(UnitRig& rig, const std::string& def_name, const barsim::ModelDef* def) const;
	struct JetDef { std::string piece; float look[5]; };
	std::unordered_map<std::string, std::vector<JetDef>> jet_defs_;
	std::unordered_map<std::string, std::vector<LightDef>> heat_defs_;
	void find_jets(UnitRig& rig, const std::string& def_name, const barsim::ModelDef* def) const;
	void rebind_unit_fx();
	void lamp_colour(const UnitRig& rig, int id, const LightDef& d, double now, float out[4]) const;
	float ground_of(const UnitRig& rig, float x, float z) const;
	void place_feet(UnitRig& rig, const Transform3D& body);
	bool ghost_rig(UnitRig& rig, int frame);   // whether it is still to be drawn
	void sway_rig(UnitRig& rig, const RigRead& r, int passed, bool blend, bool fired);
	void pose_sway(UnitRig& rig, float a);
	bool cover_rig(UnitRig& rig) const;     // whether how far it has faded changed
	void tell_cover(UnitRig& rig);
	bool rig_in_view(UnitRig& rig, const Vector3& at);
	struct RigWatch { Vector3 camera; std::vector<Plane> planes; };
	const RigWatch* rig_watched(const Vector3& at) const;   // the first small view that sees it
	void read_rig(int id, UnitRig& rig, bool pieces) const;   // (writes rig.read alone: any thread)
	bool rest_rig(int id, UnitRig& rig, int frame, int passed);
	void take_planes(const Array& frustum);
	void prepare_rigs();                    // on the step's thread
	void sample_rig(int id, UnitRig& rig, int frame, int passed, const Vector3& camera, double far_distance, int64_t far_interval);
	int64_t apply_rig(UnitRig& rig, float a, bool own_nodes);
	struct RigBatch {
		std::vector<float> data;
		bool dirty = false, filled = false;
	};
	std::map<int, UnitRig> rigs_;
	// Every rig in order, and those with lights, heat or engines: kept until a rig comes or goes (rigs_changed_),
	// so that who asks for those each frame does not walk all of them.
	struct RigLists { std::vector<std::pair<int, UnitRig*>> all, lit, hot, jets; };
	mutable RigLists rig_lists_;
	mutable bool rigs_changed_ = true;
	const RigLists& rig_lists() const;
	void relist(int id);
	std::vector<RigBatch> rig_batches_;
	struct RigSkin {
		bool dirty = false, filled = false, fading = false;
		std::vector<int> blocks;                          // its units' as last taken
		float low[3] = {0, 0, 0}, high[3] = {0, 0, 0};   // of where its units are, in whole BOUNDS_STEPs
	};
	std::vector<RigSkin> rig_skins_;
	std::vector<float> skin_texels_;        // whole texture rows
	std::map<int, std::vector<int>> skin_free_;   // texels -> blocks of that size no unit has
	int skin_used_ = 0;                     // texels handed out so far
	bool skin_moved_ = false;
	void touch_rigs() { ++rig_view_; ++rig_touches_; }
	void leave_batches(UnitRig& rig);
	void write_skin(const UnitRig& rig);   // (its own block only: any thread)
	void free_skin(UnitRig& rig);
	std::vector<Plane> rig_planes_;
	std::vector<RigWatch> rig_watches_;
	int rig_sample_frame_ = -1;
	UnitRig* rig_of(int64_t unit_id);

	// the rows of units_.told, in its order, and once more as the list handed out
	// (`slots`: where the row's numbers that change every step lie, as long as the
	// engine keeps a Dictionary's values in place; see steady_slots)
	struct UnitRow {
		enum { PX, PY, PZ, VX, VY, VZ, HEADING, RADIANS, SPEED, HEALTH, SLOTS };
		Dictionary row, position, velocity;
		Variant* slots[SLOTS] = {};
	};
	std::vector<UnitRow> unit_rows_;
	static bool steady_slots();
	void find_slots(UnitRow& kept) const;
	Array make_ghost_rows() const;
	void verify_rigs(PackedStringArray& said) const;
	bool spoil_rigs(const String& what);
	int64_t sides_ = 0;
	std::map<int, Array> own_rows_;         // team -> its living units' rows, as of the last known_units
	Array ghost_rows_;
	bool ghost_rows_known_ = false;
	Array rows_;
	Dictionary new_unit_row(const barsim_godot::UnitView& v, bool los) const;
	void update_unit_row(UnitRow& kept, const barsim_godot::UnitView& v, bool own_side) const;
	Array rows_contacts_;
	Dictionary rows_index_;                 // unit id -> its row
	barsim_godot::FeaturesView features_;
	std::vector<barsim_godot::FeatureSeen> features_told_;   // by feature id
	bool features_fresh_ = false;
	int64_t features_revision_ = -1;         // as of the last feature_changes
};

}  // namespace godot
