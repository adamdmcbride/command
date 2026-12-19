// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// The client's combat effects (command_engine_combat_fx_v1.gd, command_weapon_fx_v1.gd), run
// here where the backend is in this process: the same looks, numbers and limits,
// read from what BarSimNative keeps of the last projectile_frame and effect_rows
// beside their rows. What a thing looks like is the client's own data
// (set_presentation_looks); the nodes and materials are the client's too.
// Presentation only: it reads the simulation's ground height and nothing else.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/callable.hpp>

#include "barsim_fx_rows.h"
#include "effect_budget.h"

namespace godot {

class BarSimNative;

class BarBattleFx : public RefCounted {
	GDCLASS(BarBattleFx, RefCounted)

protected:
	static void _bind_methods();

public:
	enum BatchKind { PLASMA, BEAM, THRUSTER, BOLT, DGUN, LIGHTNING, DISTORTION, BATCHES };

	// `rows`: the CEG renderer's native rows. `setup`: {"textures": {name:
	// [x, y, width, height, layer]}, "thrusters": [numbers], "thruster_names":
	// {cegTag: index}, "budget" (piece trails a frame), "period", "max_lights",
	// "max_flying", "max_smokers", "spawn" (name, at, direction,
	// damage, radius: an effect not to be run here), "resolve" (name: told of
	// each effect named by an event, once; whether there is one)}. Callables: `effect_of(name)` a CEG's number in
	// `rows` (-1: there is none, -2: not to be run here), `colormap_of(text)` a colour map's row (-2:
	// no more fit), `lights_of(row)` a weapon's {"explosion", "muzzle", "flying"},
	// `trailed(row)` whether the trail batch draws this weapon's trail.
	void configure(const Ref<BarFxRows>& rows, const Dictionary& setup, const Callable& effect_of, const Callable& colormap_of, const Callable& lights_of, const Callable& trailed);
	// `node`: shown while the batch has something to draw.
	void set_batch(int64_t kind, const Ref<MultiMesh>& multimesh, Object* node, int64_t capacity);
	void set_lights(const Array& nodes);
	void set_enabled(bool lights, bool distortion);
	// (Command's Cinematic art style draws a wreck's flames itself: BAR's flame sprites off)
	void set_smoker_flames(bool on) { smoker_flames_ = on; }
	// (and lays its own puffs along a missile's way: BAR's smoke ribbon off)
	void set_smoke_ribbons(bool on) { smoke_ribbons_ = on; }
	// (and a flamethrower's flames: BAR's flame sprites off, their lights and heat kept)
	void set_flame_sprites(bool on) { flame_sprites_ = on; }
	// (and its lightning: BAR's thin bolts off)
	void set_lightning_bolts(bool on) { lightning_bolts_ = on; }
	// (and the smoke a damaged unit's script puts out, SFX_WHITE_SMOKE and SFX_BLACK_SMOKE)
	void set_script_smoke(bool on) { script_smoke_ = on; }
	// What is smaller than that on the screen when it goes off is not made: lights
	// by how far they reach, bent air by its radius (0: all are). Particles: the
	// rows' own (BarFxRows::set_detail).
	void set_detail(double one, const Vector3& camera, double light_px, double distortion_px) { one_ = float(one); camera_ = camera; light_px_ = float(light_px); distortion_px_ = float(distortion_px); }
	// Which effects may be made (null: all, as without one). `classes`: a class of
	// the budget for each of "big_explosion" (its area `big` or more), "explosion",
	// "trail", "sfx", "piece_trail", "smoker", "distortion"; what is left out is not
	// asked about. Projectiles, beams and their lights never are.
	void set_budget(const Ref<EffectBudget>& budget, const Dictionary& classes, double big);
	void set_seed(int64_t seed) { rng_ = uint64_t(seed) * 2 + 1; }
	void clear();

	// One projectile frame of the simulation: {"marked" (rows for the projectile
	// batch), "drawn" (those of them drawn here), "trailed", "hero"}.
	void begin_frame();
	Dictionary projectiles(BarSimNative* sim, bool new_frame, double now);
	void end_frame();
	// The rows of the last effect_rows: {"left" (to be drawn by the caller),
	// "scars", "sounds", "big" (rows), "named", "resolved", "fires"}.
	Dictionary effects(BarSimNative* sim, const Array& rows, double now);
	// A flying piece that trails smoke.
	void add_piece(int64_t id, double radius, double fire, double life, int64_t phase);
	void drop_pieces(const PackedInt32Array& ids);
	bool piece_trail(int64_t id, int64_t age, const Vector3& at, const Vector3& speed, double now);
	void piece_trails(BarSimNative* sim, double now);
	// Between the frames: beams, distortion, lights, smoking wrecks. Bit n: batch
	// n has something to draw.
	int64_t process(double now);
	void update_smokers(double now);

	void add_plasma(int64_t id, const Vector3& pos, const Vector3& velocity, double gravity, double size, const Vector3& color, const Dictionary& light, double now);
	bool add_thruster(const String& tag, const Vector3& pos, const Vector3& velocity, const Vector3& dir, double now);
	void add_bolt(const Vector3& pos, const Vector3& dir, const Vector3& velocity, double length, double thickness, double core, const Vector3& color, const Vector3& color2, const Dictionary& light, double now);
	void add_dgun(const Vector3& pos, const Vector3& velocity, double radius, int64_t age, const Dictionary& light, double now);
	void add_lightning(int64_t id, const Vector3& from, const Vector3& to, double thickness, const Vector3& color);
	void add_beam(int64_t owner, int64_t weapon, const Vector3& from, const Vector3& to, const Vector3& color, const Dictionary& visuals, double now);
	void add_light(const Vector3& at, const Dictionary& light, double now);
	void add_flying_light(const Vector3& at, const Dictionary& light);
	void add_distortion(const Vector3& at, double radius, double life, double strength, int64_t kind, double ramp_up, double decay, double start_radius, double now);
	void add_smoker(const Vector3& at, double duration, double size, bool burning, double now);
	// Counts since configure, by name.
	Dictionary counts() const;
	// For tests: what is drawn ({"batches": [floats of each], "lights", "flying", "smokers"}).
	Dictionary drawn() const;

private:
	struct Light {
		float radius = 0, color_time = 1, a = 0, life = 0, lift = 0;
		Vector3 color, color2;
		bool any = false;
	};
	struct Lights { Light explosion, muzzle, flying; };
	enum Type { UNKNOWN, CANNON, AIRCRAFT_BOMB, EMG_CANNON, TORPEDO, DGUN_BALL, LASER_CANNON, BEAM_LASER, LIGHTNING_CANNON, MISSILE, STARBURST, FLAME, SHIELD, MELEE };
	struct Look {
		Type type = UNKNOWN;
		bool has_model = false, hero = false, no_gap = true, smoke_trail = false, paralyzer = false, unit_explosion = false, by_velocity = false;
		bool trailed_asked = false, trailed = false, scars = false;
		int trail = -1, thruster = -1;
		String trail_name;
		Vector3 color, color2, beam_color;
		float intensity = 0.9f, size = 4, collision_size = 1, gl4_size = 0, damage_aoe = 0, damage = 0;
		float stages = 5, separation = 1, size_decay = 0, alpha_decay = 1, duration = 0.05f, thickness = 2, core = 0.25f, bolt_thickness = 1.5f;
		float smoke_period = 1, smoke_color = 0.65f, smoke_time = 60, smoke_size = 7, size_growth = 0.5f, edge = 0.15f, visual_aoe = 0, range = 300, flare = 7;
		Variant row;                        // a row of it, for who is asked about it
	};
	struct Batch {
		Ref<MultiMesh> multimesh;
		uint64_t node = 0;
		std::vector<float> data;
		int count = 0, capacity = 0;
	};
	struct Flying {
		int slots[2] = {-1, -1};
		Vector3 start, last_smoke;
		int age = 0, serial = 0;
		float life = 0;
		bool flame = false, lit = false;
	};
	struct Beam { int64_t key; Vector3 from, to, color; float width, flare, range, para, ghost; double seen; };
	struct LiveLight { Vector3 at; Light light; double born; float left, weight; };
	struct Distortion { Vector3 at; float v[9]; int64_t budget; };
	struct Piece { float radius, fire, life; int phase; };
	struct Smoker { Vector3 at; double until, next; float size, duration; bool burning; int64_t budget; };

	float one_ = 0.0f, light_px_ = 0.0f, distortion_px_ = 0.0f;
	Vector3 camera_;
	bool too_small(const Vector3& at, double size, float px) const { return one_ > 0.0f && px > 0.0f && size * one_ < double(px) * camera_.distance_to(at); }
	double randf() { return double(next()) / 4294967295.0; }
	uint32_t next();
	int randi_range(int from, int to) { return from + int(next() % uint32_t(to - from + 1)); }
	Vector3 unit_ball();
	enum RowKind { PROJECTILE, SHOT, EXPLOSION };
	const Look& look_of(int def, RowKind kind, const Dictionary& row);
	const Lights& lights_of(int def, const Dictionary& row);
	static Light light_of(const Dictionary& d);
	int effect_of(const String& name);
	int colormap(int& kept, const char* text);
	bool put(int kind, const Vector3& a, const Vector3& b, const Vector3& c, const Vector3& origin, const Vector3& color, float alpha, const Vector3& custom = Vector3(), float custom_w = 0.0f);
	void upload(int kind);
	bool thruster(int index, const Vector3& pos, const Vector3& velocity, const Vector3& dir, double now);
	void light(const Vector3& at, const Light& light, double now);
	void flying_light(const Vector3& at, const Light& light);
	void beam(int64_t key, const Vector3& from, const Vector3& to, const Vector3& color, float thickness, float flare, float range, bool paralyzer, double now);
	void explosion_distortion(const Vector3& at, const Look& look, double now);
	void muzzle_distortion(const Vector3& at, float damage, float aoe, double now);
	int slot_of(Flying& f, int which);
	void release(Flying& f);
	void ribbon(int slot, const Vector3& head, const Vector3& dir, float length, float growth, float shade, float ttl, float fall, double now);
	void stages(int slot, const Vector3& pos, const Vector3& dir, const Vector3& velocity, float radius, const Vector3& color, float alpha, float count, float separation, float size_decay, float alpha_decay, bool no_gap, float gravity, const float* texture, double now);
	struct Puff {
		Vector3 pos, emit = Vector3(0, 1, 0), gravity, rot, anim = Vector3(1, 1, 30);
		float airdrag = 1, speed = 0, speed_spread = 0, rot_spread = 0, life = 30, life_spread = 0, size = 1, size_spread = 0, growth = 0;
		int count = 1, rows = 0, row = 0, colormap = 0;
		const float* texture = nullptr;
	};
	void puff(const Puff& p, double now);
	void set_light(int index, const Vector3& at, float radius, const Vector3& tint, float a);

	Ref<BarFxRows> rows_;
	Callable effect_source_, colormap_source_, light_source_, trail_source_, spawn_source_, resolve_source_;
	std::unordered_map<std::string, int> effects_;
	struct Named { int effect; bool resolved; };
	std::unordered_map<int, Named> ceg_effects_;       // by BarSimNative's number of the name
	std::unordered_map<int, Look> looks_[3];             // by kind of row: projectile, shot, explosion
	std::unordered_map<int, Lights> lights_;
	Batch batches_[BATCHES];
	std::vector<float> thrusters_;                     // 16 floats each
	std::unordered_map<std::string, int> thruster_names_;
	struct Textures { float plasma[5], flare[5], explo[5], flame[5], smoketrail[5], heatcloud[5], smoke[5], fire[5], graysmoke[5], bubble[5]; } tex_;
	std::unordered_map<int, Flying> flying_;
	std::vector<Beam> beams_;
	std::vector<LiveLight> live_;
	std::vector<std::pair<Vector3, Light>> flying_lights_;
	std::vector<uint64_t> nodes_;
	std::vector<bool> node_shown_;
	std::vector<Distortion> distortions_;
	bool distortions_dirty_ = false, lights_enabled_ = true, distortion_enabled_ = true, colormaps_full_ = false;
	std::unordered_map<int, Piece> pieces_;
	std::vector<Smoker> smokers_;
	uint64_t looks_serial_ = 0;                        // whose looks these are
	bool take_looks(const BarSimNative* sim);
	int serial_ = 0, trails_left_ = 0, budget_ = 48, period_ = 2, max_lights_ = 40, max_flying_ = 16, max_smokers_ = 128;
	bool smoker_flames_ = true, smoke_ribbons_ = true, flame_sprites_ = true, lightning_bolts_ = true, script_smoke_ = true;
	int map_flame_ = -1, map_spark_ = -1, map_heat_ = -1, map_fire_ = -1, map_smoker_ = -1, map_smoker_fire_ = -1, map_white_ = -1, map_black_ = -1, map_bubble_ = -1;
	uint64_t rng_ = 1;
	int64_t n_visuals_ = 0, n_trails_ = 0, n_plasma_ = 0, n_thrusters_ = 0, n_bolts_ = 0, n_dgun_ = 0, n_lightning_ = 0, n_beams_ = 0, n_lights_ = 0, n_replaced_ = 0, n_distortions_ = 0,
	        n_fx_beams_ = 0, n_sfx_ = 0, n_smokers_ = 0, n_trail_particles_ = 0, n_objects_ = 0, n_particles_ = 0, n_flashes_ = 0, n_explosions_ = 0, n_spawned_ = 0, n_requests_ = 0,
	        n_ceg_explosions_ = 0, n_overflow_ = 0, n_spawn_usec_ = 0, n_spawn_calls_ = 0, n_no_slot_ = 0;
	String last_ceg_;
	void explode(int effect, const Vector3& at, const Vector3& dir, double damage, double now, int use, float radius);
	enum Use { BIG_EXPLOSION, EXPLOSION_USE, TRAIL, SFX, PIECE_TRAIL, SMOKER, DISTORTION_USE, USES };
	// 0: not to be made; 1: nobody asked; else what it is under.
	int64_t admit(int use, const Vector3& at, float radius, float weight, double until);
	void drain(double now);
	Ref<EffectBudget> budget_by_;
	int use_class_[USES] = {-1, -1, -1, -1, -1, -1, -1};
	float big_ = 120.0f;
	std::vector<float> effect_weight_;       // particles an effect made last, by its number
};

}  // namespace godot
