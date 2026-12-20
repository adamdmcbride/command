// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// The particle rows of the client's effect renderer (command_engine_ceg_renderer_v1.gd):
// the same rows, slots and property code, run here because a battle spawns some
// five thousand effects a second. Presentation only; it knows no simulation.
#pragma once

#include <cstdint>
#include <deque>
#include <vector>

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/random_number_generator.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/vector3.hpp>

namespace godot {

class BarSimNative;

class BarFxRows : public RefCounted {
	GDCLASS(BarFxRows, RefCounted)
	friend class BarBattleFx;            // barsim_battle_fx.h: what flies and what went off, drawn with these rows

protected:
	static void _bind_methods();

public:
	static PackedFloat32Array compile_scalar(const String& source, Array warnings);
	static Dictionary compile_vector(const String& source, int64_t length, Array warnings);
	static PackedFloat32Array parse_colormap(const String& source);
	static PackedFloat32Array spawn_values(PackedFloat32Array values, const Array& steps, const Vector3& direction,
			double damage, int64_t index, const Ref<RandomNumberGenerator>& rng);
	bool write_colormap(const Ref<Image>& image, int64_t row, const PackedFloat32Array& values) const;
	// `slots` rows of `row_floats`, the first `tracked` of which are the
	// caller's own (never handed out by allocate).
	void configure(int64_t slots, int64_t row_floats, int64_t tracked, int64_t particles_per_slot, double atlas_size, int64_t seed);
	void reset();
	int64_t allocate(double expiry, double now);
	// Written into float 43 of every row made from now on (run, write_particles).
	void set_mark(double mark) { mark_ = float(mark); }
	// Particles that never grow to `pixels` across on the screen, where one unit at
	// distance one is `one` pixels, and that last two seconds at most, are not made (0:
	// all are). Returned: how many
	// systems were left out so far.
	void set_detail(double one, const Vector3& camera, double pixels) { one_ = float(one); camera_ = camera; least_ = float(pixels); }
	int64_t left_out() const { return left_out_; }
	// Effects under a budget (effect_budget.h): rows made between begin_group and
	// end_group are `id`'s (`keep`: not taken over by another while they last);
	// end_group says when the last of them ends (-1: there are none). fade_groups
	// lets those of `ids` die away in FADE_FRAMES.
	void begin_group(int64_t id, bool keep);
	double end_group();
	int64_t fade_groups(const PackedInt64Array& ids, double now);
	void put_row(int64_t slot, const PackedFloat32Array& row);
	void put_float(int64_t slot, int64_t at, double value);
	// Ordered original quad IDs, with only shader-impossible lanes omitted.
	PackedFloat32Array particle_indices(int64_t rows) const;
	PackedByteArray bytes() const;
	// The rows that still show something at `now`, one after the other in slot order
	// (so drawn in the same order), padded to the least of 64, 256, 1024, ... rows
	// that holds them; their number is live_rows(). An expired row draws nothing.
	PackedByteArray live_bytes(double now);
	int64_t live_rows() const { return live_rows_; }
	bool take_dirty();
	int64_t high() const { return high_; }
	double last_expiry() const { return last_expiry_; }
	int64_t live(double now) const;
	int64_t take_recycled();
	// The rows handed to the caller until it gives them back.
	int64_t acquire_tracked();
	bool release_tracked(int64_t slot);
	int64_t tracked_live() const { return tracked_ - int64_t(tracked_free_.size()); }
	int64_t tracked_free() const { return int64_t(tracked_free_.size()); }
	// The ground flashes' rows, whose ground they lie on (a BarSimNative), and
	// the two pictures of a standard flash (x, y, width, height, layer).
	void set_ground(BarFxRows* rows, Object* sim, const PackedFloat32Array& ring, const PackedFloat32Array& flash);
	// `left(effect, component index, at, direction, damage, spawn index)`: runs a
	// component that is not drawn here; answers the objects it made.
	void set_left(const Callable& left) { left_ = left; }
	int64_t standard_flash(const Vector3& at, double circle_alpha, double flash_alpha, double flash_size, double circle_growth, double ttl, const Vector3& color, double now);
	// A compiled effect: its components as the renderer compiled them. Those it
	// draws itself are run here; the rest are left to the caller. `mark`: what
	// float 43 of its rows holds; `flash`: its ground flash, {} for none.
	int64_t add_effect(const Array& components, double mark, const Dictionary& flash);
	// Recoil's CCustomExplosionGenerator::Explosion of an effect: [objects,
	// particles, ground flashes, objects the caller made, flags].
	PackedInt32Array explode(int64_t effect, const Vector3& at, const Vector3& direction, double damage, bool hit_unit, double now);
	// A particle system by its members (_write_particles' order).
	int64_t write_particles(const Vector3& pos, double spawn_time, const Vector3& emit, int64_t count, const Vector3& mul, const Vector3& gravity,
	                        const PackedFloat32Array& numbers, const Vector3& rot, bool directional, const PackedFloat32Array& texture, int64_t colormap, const Vector3& anim, double now);

private:
	struct Step { int offset = 0; bool integer = false; std::vector<float> code; };
	struct Component {
		int kind = 0;                       // 0: the caller's
		int flags = 0, count = 0;
		std::vector<float> consts;
		std::vector<Step> steps;
		float texture[5] = {}, front[5] = {};  // x, y, width, height (in the atlas), layer; layer -1: none
		int colormap = 0;
	};
	struct Effect {
		std::vector<Component> components;
		float mark = 0.0f;
		bool flash = false;
		float flash_ttl = 0, circle_alpha = 0, flash_size = 0, flash_alpha = 0, circle_growth = 0;
		Vector3 flash_color;
	};
	struct Made { int objects = 0, particles = 0, flashes = 0, left = 0, flags = 0; };
	Made explode_effect(int effect, const Vector3& at, const Vector3& direction, double damage, bool hit_unit, double now);
	void run(int effect, const Effect& e, int flags, const Vector3& at, const Vector3& direction, double damage, double now, Made& made);
	double ground_height(double x, double z) const;
	Vector3 ground_normal(const Vector3& mid, double quad_size) const;
	bool write_ground_simple(const float* v, const float* pos, const float* rot, const Component& c, double now);
	float random() { return float(next() >> 8) * (1.0f / 16777216.0f); }
	uint32_t next();
	float* row(int64_t slot) { return data_.data() + slot * row_floats_; }
	void particles(const float* pos, float spawn_time, const float* emit, int count, const float* mul, const float* gravity, float airdrag, float speed, float speed_spread,
	               float emit_rot, float emit_rot_spread, float life, float life_spread, float size, float size_spread, float size_growth, float size_mod,
	               const float* rot, float directional, const float* texture, int colormap, const float* anim, double now);
	std::vector<float> data_, expiry_;
	std::deque<Effect> effects_;             // (running one may add another)
	std::vector<int> tracked_free_;
	BarFxRows* ground_rows_ = nullptr;       // (the renderer holds both)
	uint64_t ground_sim_ = 0;                // instance id
	float ring_[5] = {}, flash_[5] = {};
	Callable left_;
	int64_t slots_ = 0, row_floats_ = 48, tracked_ = 0, per_slot_ = 16, head_ = 0, high_ = 0, recycled_ = 0;
	double last_expiry_ = -1.0;
	float one_ = 0.0f, least_ = 0.0f;
	Vector3 camera_;
	int64_t left_out_ = 0;
	float atlas_ = 2048.0f, mark_ = 0.0f;
	std::vector<int64_t> group_;             // of each row, 0: none (empty until the first)
	std::vector<uint8_t> keep_;
	int64_t in_group_ = 0;
	bool in_keep_ = false;
	double group_end_ = -1.0;
	bool dirty_ = true;
	int64_t live_rows_ = 0;
	uint64_t rng_ = 1;
};

}  // namespace godot
