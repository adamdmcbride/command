// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.

#include "motion_batch.h"
#include "frame_shift.h"

#include <algorithm>
#include <cmath>

#include <godot_cpp/core/class_db.hpp>

namespace godot {

namespace {

constexpr double PI_ = 3.14159265358979323846;

}  // namespace

// z, the distance from where it would trail g for ever, dies away freely.
void motion_spring_solve(double& x, double& v, double goal, double slope, double w, double d, double t) {
	const double lag = 2.0 * d * slope / w;
	const double z = x - goal + lag, dz = v - slope, decay = std::exp(-d * w * t);
	double z1, dz1;
	if (d >= 0.9999) {
		const double b = dz + w * z;
		z1 = decay * (z + b * t);
		dz1 = decay * (dz - w * b * t);
	} else {
		const double wd = w * std::sqrt(1.0 - d * d), c = std::cos(wd * t), s = std::sin(wd * t);
		z1 = decay * (z * c + (dz + d * w * z) / wd * s);
		dz1 = decay * (dz * c - (d * w * dz + w * w * z) / wd * s);
	}
	x = goal + slope * t - lag + z1;
	v = slope + dz1;
}


void MotionBatch::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure", "count", "omega", "damping"), &MotionBatch::configure, DEFVAL(12.0), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("size"), &MotionBatch::size);
	ClassDB::bind_method(D_METHOD("set_spring", "from", "count", "omega", "damping", "angle"), &MotionBatch::set_spring, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("set_stride_spring", "first", "stride", "omega", "damping", "angle"), &MotionBatch::set_stride_spring, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("set_rest", "distance", "speed"), &MotionBatch::set_rest);
	ClassDB::bind_method(D_METHOD("set_target", "index", "value", "over"), &MotionBatch::set_target, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("set_targets", "values", "from", "over"), &MotionBatch::set_targets, DEFVAL(0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("impulse", "index", "speed"), &MotionBatch::impulse);
	ClassDB::bind_method(D_METHOD("snap", "index", "value"), &MotionBatch::snap);
	ClassDB::bind_method(D_METHOD("step", "seconds"), &MotionBatch::step);
	ClassDB::bind_method(D_METHOD("value", "index"), &MotionBatch::value);
	ClassDB::bind_method(D_METHOD("velocity", "index"), &MotionBatch::velocity);
	ClassDB::bind_method(D_METHOD("target", "index"), &MotionBatch::target);
	ClassDB::bind_method(D_METHOD("values"), &MotionBatch::values);
	ClassDB::bind_method(D_METHOD("velocities"), &MotionBatch::velocities);
	ClassDB::bind_method(D_METHOD("awake"), &MotionBatch::awake);
	ClassDB::bind_method(D_METHOD("add_curve", "times", "values"), &MotionBatch::add_curve);
	ClassDB::bind_method(D_METHOD("sample", "curve", "time"), &MotionBatch::sample);
	ClassDB::bind_method(D_METHOD("sample_all", "curves", "times"), &MotionBatch::sample_all);
	ClassDB::bind_static_method("MotionBatch", D_METHOD("shifted_instances", "base", "stride", "velocities", "back"), &MotionBatch::shifted_instances);
	ClassDB::bind_static_method("MotionBatch", D_METHOD("ease", "kind", "t"), &MotionBatch::ease);
	ClassDB::bind_static_method("MotionBatch", D_METHOD("bezier", "x1", "y1", "x2", "y2", "t"), &MotionBatch::bezier);
	ClassDB::bind_static_method("MotionBatch", D_METHOD("hermite", "p0", "v0", "p1", "v1", "seconds", "at"), &MotionBatch::hermite);
	ClassDB::bind_static_method("MotionBatch", D_METHOD("blend", "a", "b", "at"), &MotionBatch::blend);
}

PackedFloat32Array MotionBatch::shifted_instances(const PackedFloat32Array& base, int64_t stride, const PackedVector3Array& velocities, double back) {
	return command::shifted_instances(base, stride, velocities, back);
}

void MotionBatch::configure(int64_t count, double omega, double damping) {
	const size_t n = size_t(std::max<int64_t>(count, 0));
	x_.resize(int64_t(n));
	v_.resize(int64_t(n));
	x_.fill(0.0f);
	v_.fill(0.0f);
	target_.assign(n, 0.0f);
	slope_.assign(n, 0.0f);
	ramp_.assign(n, 0.0f);
	omega_.assign(n, 1.0f);
	damping_.assign(n, 1.0f);
	angle_.assign(n, 0);
	is_awake_.assign(n, 0);
	awake_.clear();
	set_spring(0, int64_t(n), omega, damping, false);
}

void MotionBatch::set_spring(int64_t from, int64_t count, double omega, double damping, bool angle) {
	const int64_t first = std::clamp<int64_t>(from, 0, size()), end = std::clamp<int64_t>(count, 0, size() - first) + first;
	for (int64_t i = first; i < end; ++i) {
		omega_[size_t(i)] = float(std::max(omega, 0.001));
		damping_[size_t(i)] = float(std::clamp(damping, 0.01, 1.0));
		angle_[size_t(i)] = angle;
	}
}

void MotionBatch::set_stride_spring(int64_t first, int64_t stride, double omega, double damping, bool angle) {
	if (first < 0 || stride < 1) return;
	for (int64_t i = first; i < size(); i += stride) set_spring(i, 1, omega, damping, angle);
}

void MotionBatch::set_rest(double distance, double speed) {
	rest_distance_ = float(std::max(distance, 0.0));
	rest_speed_ = float(std::max(speed, 0.0));
}

void MotionBatch::wake(size_t index) {
	if (is_awake_[index]) return;
	is_awake_[index] = 1;
	awake_.push_back(int32_t(index));
}

void MotionBatch::aim(size_t i, float value, float over) {
	if (!std::isfinite(value)) return;
	if (angle_[i]) {
		// the same direction, the short way round
		const float from = target_[i];
		value = from + float(std::remainder(double(value) - double(from), 2.0 * PI_));
	}
	if (over > 0.0f) {
		if (ramp_[i] <= 0.0f && value == target_[i]) return;
		slope_[i] = (value - target_[i]) / over;
		ramp_[i] = over;
	} else {
		if (ramp_[i] <= 0.0f && value == target_[i]) return;
		target_[i] = value;
		slope_[i] = 0.0f;
		ramp_[i] = 0.0f;
	}
	wake(i);
}

void MotionBatch::set_target(int64_t index, double value, double over) {
	if (inside(index)) aim(size_t(index), float(value), float(over));
}

void MotionBatch::set_targets(const PackedFloat32Array& values, int64_t from, double over) {
	if (from < 0) return;
	const float* p = values.ptr();
	const int64_t end = std::min<int64_t>(values.size(), size() - from);
	for (int64_t i = 0; i < end; ++i) aim(size_t(from + i), p[i], float(over));
}

void MotionBatch::impulse(int64_t index, double speed) {
	if (!inside(index) || !std::isfinite(speed)) return;
	v_.ptrw()[index] += float(speed);
	wake(size_t(index));
}

void MotionBatch::snap(int64_t index, double value) {
	if (!inside(index) || !std::isfinite(value)) return;
	const size_t i = size_t(index);
	x_.ptrw()[i] = target_[i] = float(value);
	v_.ptrw()[i] = slope_[i] = ramp_[i] = 0.0f;
}

int64_t MotionBatch::step(double seconds) {
	if (!std::isfinite(seconds) || seconds <= 0.0 || awake_.empty()) return 0;
	float* xs = x_.ptrw();
	float* vs = v_.ptrw();
	const int64_t moved = int64_t(awake_.size());
	for (size_t n = 0; n < awake_.size();) {
		const size_t i = size_t(awake_[n]);
		double x = xs[i], v = vs[i], left = seconds;
		const double w = omega_[i], d = damping_[i];
		if (ramp_[i] > 0.0f) {
			const double part = std::min(left, double(ramp_[i]));
			motion_spring_solve(x, v, target_[i], slope_[i], w, d, part);
			target_[i] += float(double(slope_[i]) * part);
			ramp_[i] -= float(part);
			left -= part;
			if (ramp_[i] <= 1e-7f) ramp_[i] = slope_[i] = 0.0f;
		}
		if (left > 0.0) motion_spring_solve(x, v, target_[i], 0.0, w, d, left);
		const bool rests = ramp_[i] <= 0.0f && std::fabs(x - double(target_[i])) < double(rest_distance_) && std::fabs(v) < double(rest_speed_);
		if (rests) {
			x = target_[i];
			v = 0.0;
			if (angle_[i]) x = target_[i] = float(std::remainder(x, 2.0 * PI_));
			is_awake_[i] = 0;
			awake_[n] = awake_.back();
			awake_.pop_back();
		} else {
			++n;
		}
		xs[i] = float(x);
		vs[i] = float(v);
	}
	return moved;
}

double MotionBatch::value(int64_t index) const { return inside(index) ? double(x_[index]) : 0.0; }
double MotionBatch::velocity(int64_t index) const { return inside(index) ? double(v_[index]) : 0.0; }
double MotionBatch::target(int64_t index) const { return inside(index) ? double(target_[size_t(index)]) : 0.0; }

// ---------------------------------------------------------------- curves

double MotionBatch::ease(int64_t kind, double t) {
	t = std::clamp(t, 0.0, 1.0);
	const double u = 1.0 - t;
	switch (kind) {
		case SMOOTH: return t * t * (3.0 - 2.0 * t);
		case SMOOTHER: return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
		case IN_QUAD: return t * t;
		case OUT_QUAD: return 1.0 - u * u;
		case IN_OUT_QUAD: return t < 0.5 ? 2.0 * t * t : 1.0 - 2.0 * u * u;
		case IN_CUBIC: return t * t * t;
		case OUT_CUBIC: return 1.0 - u * u * u;
		case IN_OUT_CUBIC: return t < 0.5 ? 4.0 * t * t * t : 1.0 - 4.0 * u * u * u;
		case OUT_EXPO: return t >= 1.0 ? 1.0 : 1.0 - std::exp2(-10.0 * t);
		case OUT_BACK: return 1.0 - u * u * (2.70158 * u - 1.70158);
		default: return t;
	}
}

double MotionBatch::bezier(double x1, double y1, double x2, double y2, double t) {
	if (t <= 0.0) return 0.0;
	if (t >= 1.0) return 1.0;
	x1 = std::clamp(x1, 0.0, 1.0);
	x2 = std::clamp(x2, 0.0, 1.0);
	const auto at = [](double a, double b, double s) { return ((1.0 + 3.0 * a - 3.0 * b) * s + (3.0 * b - 6.0 * a)) * s * s + 3.0 * a * s; };
	double low = 0.0, high = 1.0;          // (x rises: halving always ends there)
	for (int n = 0; n < 40; ++n) {
		const double mid = (low + high) * 0.5;
		(at(x1, x2, mid) < t ? low : high) = mid;
	}
	return at(y1, y2, (low + high) * 0.5);
}

int64_t MotionBatch::add_curve(const PackedFloat32Array& times, const PackedFloat32Array& values) {
	const int64_t n = times.size();
	if (n < 1 || values.size() != n) return -1;
	Curve c;
	c.t.assign(times.ptr(), times.ptr() + n);
	c.y.assign(values.ptr(), values.ptr() + n);
	for (int64_t i = 0; i < n; ++i)
		if (!std::isfinite(c.t[size_t(i)]) || !std::isfinite(c.y[size_t(i)]) || (i > 0 && c.t[size_t(i)] <= c.t[size_t(i - 1)])) return -1;
	// Fritsch and Carlson's slopes: between two keys it stays between their values
	c.m.assign(size_t(n), 0.0f);
	std::vector<double> d(size_t(std::max<int64_t>(n - 1, 0)));
	for (size_t i = 0; i < d.size(); ++i) d[i] = double(c.y[i + 1] - c.y[i]) / double(c.t[i + 1] - c.t[i]);
	for (size_t i = 0; i < size_t(n) && !d.empty(); ++i) {
		if (i == 0) c.m[i] = float(d.front());
		else if (i == d.size()) c.m[i] = float(d.back());
		else c.m[i] = d[i - 1] * d[i] <= 0.0 ? 0.0f : float((d[i - 1] + d[i]) * 0.5);
	}
	for (size_t i = 0; i < d.size(); ++i) {
		if (d[i] == 0.0) {
			c.m[i] = c.m[i + 1] = 0.0f;
			continue;
		}
		const double a = double(c.m[i]) / d[i], b = double(c.m[i + 1]) / d[i], s = a * a + b * b;
		if (s > 9.0) {
			const double k = 3.0 / std::sqrt(s);
			c.m[i] = float(k * a * d[i]);
			c.m[i + 1] = float(k * b * d[i]);
		}
	}
	curves_.push_back(std::move(c));
	return int64_t(curves_.size()) - 1;
}

double MotionBatch::sample(int64_t curve, double time) const {
	if (curve < 0 || curve >= int64_t(curves_.size())) return 0.0;
	const Curve& c = curves_[size_t(curve)];
	if (!(time > double(c.t.front()))) return c.y.front();
	if (time >= double(c.t.back())) return c.y.back();
	const size_t i = size_t(std::upper_bound(c.t.begin(), c.t.end(), float(time)) - c.t.begin());
	const size_t k = std::clamp<size_t>(i, 1, c.t.size() - 1) - 1;
	const double h = double(c.t[k + 1]) - double(c.t[k]), s = std::clamp((time - double(c.t[k])) / h, 0.0, 1.0), r = 1.0 - s;
	return (1.0 + 2.0 * s) * r * r * double(c.y[k]) + s * r * r * h * double(c.m[k]) + s * s * (3.0 - 2.0 * s) * double(c.y[k + 1]) - s * s * r * h * double(c.m[k + 1]);
}

PackedFloat32Array MotionBatch::sample_all(const PackedInt32Array& curves, const PackedFloat32Array& times) const {
	PackedFloat32Array out;
	out.resize(std::min(curves.size(), times.size()));
	float* p = out.ptrw();
	for (int64_t i = 0; i < out.size(); ++i) p[i] = float(sample(curves[i], times[i]));
	return out;
}

PackedFloat32Array MotionBatch::hermite(const PackedFloat32Array& p0, const PackedFloat32Array& v0, const PackedFloat32Array& p1, const PackedFloat32Array& v1, double seconds, double at) {
	PackedFloat32Array out;
	out.resize(std::min(std::min(p0.size(), v0.size()), std::min(p1.size(), v1.size())));
	const double s = std::clamp(at, 0.0, 1.0), r = 1.0 - s;
	const double a = (1.0 + 2.0 * s) * r * r, b = s * r * r * seconds, c = s * s * (3.0 - 2.0 * s), d = -s * s * r * seconds;
	float* p = out.ptrw();
	for (int64_t i = 0; i < out.size(); ++i) p[i] = float(a * double(p0[i]) + b * double(v0[i]) + c * double(p1[i]) + d * double(v1[i]));
	return out;
}

PackedFloat32Array MotionBatch::blend(const PackedFloat32Array& a, const PackedFloat32Array& b, double at) {
	PackedFloat32Array out;
	out.resize(std::min(a.size(), b.size()));
	float* p = out.ptrw();
	for (int64_t i = 0; i < out.size(); ++i) p[i] = float(double(a[i]) + (double(b[i]) - double(a[i])) * at);
	return out;
}

}  // namespace godot
