// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.
//
// Springs and curves by the thousand, for what is drawn: a body swaying, a barrel
// kicking back, a turret easing round. Every step is the exact solution of the
// spring's equation, so a frame of 100 ms ends where ten of 10 ms do, and a thing
// not stepped for a while loses nothing. View only: not deterministic between
// machines, and nothing in the simulation may read it. The same formulas for
// shaders: godot/foundation/shaders/motion_v1.gdshaderinc.
#pragma once

#include <cstdint>
#include <vector>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

namespace godot {

// x'' = w^2 (g - x) - 2 d w x', where g moves at `slope`, for `t` seconds: the exact
// solution (MotionBatch steps with it; so do the unit rigs' springs, barsim_native_rigs.cpp).
void motion_spring_solve(double& x, double& v, double goal, double slope, double w, double d, double t);

class MotionBatch : public RefCounted {
	GDCLASS(MotionBatch, RefCounted)

protected:
	static void _bind_methods();

public:
	enum Ease { LINEAR, SMOOTH, SMOOTHER, IN_QUAD, OUT_QUAD, IN_OUT_QUAD, IN_CUBIC, OUT_CUBIC, IN_OUT_CUBIC, OUT_EXPO, OUT_BACK, EASES };

	// `count` springs at rest at 0, all alike: `omega` in radians a second (a step
	// answered in about 5 / omega seconds), `damping` 1 for critical, less rings.
	void configure(int64_t count, double omega, double damping);
	int64_t size() const { return int64_t(x_.size()); }
	void set_spring(int64_t from, int64_t count, double omega, double damping, bool angle);
	void set_stride_spring(int64_t first, int64_t stride, double omega, double damping, bool angle);
	// Below these it is put to rest and no longer stepped (as made 0.0001, 0.001).
	void set_rest(double distance, double speed);
	// Where it is drawn to, reached in a straight line over `over` seconds (a
	// simulation step, say; 0: at once).
	void set_target(int64_t index, double value, double over);
	void set_targets(const PackedFloat32Array& values, int64_t from, double over);
	void impulse(int64_t index, double speed);
	void snap(int64_t index, double value);
	// Springs moved.
	int64_t step(double seconds);
	double value(int64_t index) const;
	double velocity(int64_t index) const;
	double target(int64_t index) const;
	PackedFloat32Array values() const { return x_; }
	PackedFloat32Array velocities() const { return v_; }
	int64_t awake() const { return int64_t(awake_.size()); }

	static PackedFloat32Array shifted_instances(const PackedFloat32Array& base, int64_t stride, const PackedVector3Array& velocities, double back);
	static double ease(int64_t kind, double t);
	// The CSS cubic-bezier through (0, 0), (x1, y1), (x2, y2), (1, 1).
	static double bezier(double x1, double y1, double x2, double y2, double t);
	// A curve through keys (times rising), without overshoot; ends are held.
	int64_t add_curve(const PackedFloat32Array& times, const PackedFloat32Array& values);
	double sample(int64_t curve, double time) const;
	PackedFloat32Array sample_all(const PackedInt32Array& curves, const PackedFloat32Array& times) const;
	// Between two states `seconds` apart, by their places and speeds; `at` 0 to 1.
	static PackedFloat32Array hermite(const PackedFloat32Array& p0, const PackedFloat32Array& v0, const PackedFloat32Array& p1, const PackedFloat32Array& v1, double seconds, double at);
	static PackedFloat32Array blend(const PackedFloat32Array& a, const PackedFloat32Array& b, double at);

private:
	struct Curve { std::vector<float> t, y, m; };
	bool inside(int64_t index) const { return index >= 0 && index < size(); }
	void wake(size_t index);
	void aim(size_t index, float value, float over);

	PackedFloat32Array x_, v_;
	std::vector<float> target_, slope_, ramp_, omega_, damping_;
	std::vector<uint8_t> angle_, is_awake_;
	std::vector<int32_t> awake_;
	std::vector<Curve> curves_;
	float rest_distance_ = 0.0001f, rest_speed_ = 0.001f;
};

}  // namespace godot
