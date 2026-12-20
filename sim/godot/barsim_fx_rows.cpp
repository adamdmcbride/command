// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
#include "barsim_fx_rows.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>

#include "barsim_native.h"
#include "fx_colormap.h"
#include "fx_expression.h"

namespace godot {

namespace {

// the row kinds of the renderer's shader
constexpr float KIND_PARTICLES = 1.0f, KIND_HEAT = 2.0f, KIND_FLAME = 3.0f, KIND_SPIKE = 4.0f, KIND_GROUND_SIMPLE = 10.0f, KIND_GROUND_STANDARD = 11.0f;
constexpr float DEG = 3.14159265358979323846f / 180.0f;
constexpr int VALUES = 56;
constexpr double FADE_FRAMES = 10.0;         // (the renderer's shader has the same number)

using namespace command::ceg;

Text text_view(const String& source) {
	return source.is_empty() ? Text{} : Text(source.ptr(), size_t(source.length()));
}

// Keep Godot conversion for identical rounding, overflow handling and register
// clamping. All token offsets are Unicode code points, including warnings.
PackedFloat32Array scalar_code(const String& source, Text text, Array& warnings) {
	PackedFloat32Array code;
	const char32_t* base = source.ptr();
	compile_scalar(text, [&](Op op, Text token) {
		double value = 0;
		if (!token.empty()) {
			const String literal = source.substr(token.data() - base, token.size());
			value = uses_register(op) ? double(std::clamp<int64_t>(literal.to_int(), 0, 16)) : literal.to_float();
		}
		code.push_back(float(op));
		code.push_back(float(value));
	}, [&](size_t offset) { warnings.push_back(source.substr(text.data() - base + offset, 1)); });
	return code;
}

void read_texture(const Dictionary& entry, float* out, float atlas) {
	if (entry.is_empty()) { out[4] = -1.0f; return; }
	out[0] = float(double(entry["x"])) / atlas;
	out[1] = float(double(entry["y"])) / atlas;
	out[2] = float(double(entry["width"])) / atlas;
	out[3] = float(double(entry["height"])) / atlas;
	out[4] = float(double(entry["layer"]));
}

}  // namespace

PackedFloat32Array BarFxRows::compile_scalar(const String& source, Array warnings) {
	return scalar_code(source, text_view(source), warnings);
}

Dictionary BarFxRows::compile_vector(const String& source, int64_t length, Array warnings) {
	Dictionary result;
	Array codes;
	// Only float3 and float4 reach the native vector compiler.
	if (length < 1 || length > 4) return result;
	codes.resize(length);
	const bool direction = command::ceg::compile_vector(text_view(source), int(length), [&](int i, command::ceg::Text part) {
		codes[i] = scalar_code(source, part, warnings);
	});
	result["dir"] = direction;
	if (!direction) result["code"] = codes;
	return result;
}

PackedFloat32Array BarFxRows::parse_colormap(const String& source) {
	const auto text = text_view(source);
	PackedFloat32Array values;
	size_t p = 0;
	while (p < text.size() && values.size() < 4096) {
		const auto token = command::ceg::number(text, p, false);
		if (token.empty()) break;
		values.push_back(float(source.substr(token.data() - text.data(), token.size()).to_float()));
	}
	return values;
}

bool BarFxRows::write_colormap(const Ref<Image>& image, int64_t row, const PackedFloat32Array& values) const {
	if (image.is_null() || row < 0 || row >= image->get_height() || image->get_format() != Image::FORMAT_RGBA8) return false;
	return barsim_godot::WriteColormap(values.ptr(), values.size(), image->get_width(), [&](int x, const uint8_t* rgba) {
		image->set_pixel(x, int(row), Color(rgba[0] / 255.0f, rgba[1] / 255.0f, rgba[2] / 255.0f, rgba[3] / 255.0f));
	});
}

PackedFloat32Array BarFxRows::spawn_values(PackedFloat32Array values, const Array& steps, const Vector3& direction,
		double damage, int64_t index, const Ref<RandomNumberGenerator>& rng) {
	if (rng.is_null() || values.size() != VALUES) return {};
	float registers[17] = {};
	for (int64_t i = 0; i < steps.size(); ++i) {
		const Array step = steps[i];
		if (step.size() != 3) return {};
		const int64_t offset = step[0];
		if (offset < 0) {
			if (offset < -(VALUES - 2)) return {};
			for (int axis = 0; axis < 3; ++axis) values[-offset - 1 + axis] = direction[axis];
		} else {
			if (offset >= VALUES) return {};
			const PackedFloat32Array code = step[1];
			values[offset] = evaluate(code.ptr(), size_t(code.size()), damage, index, registers,
					bool(step[2]), [&rng] { return rng->randf(); });
		}
	}
	return values;
}

void BarFxRows::_bind_methods() {
	ClassDB::bind_static_method("BarFxRows", D_METHOD("spawn_values", "values", "steps", "direction", "damage", "index", "rng"), &BarFxRows::spawn_values);
	ClassDB::bind_static_method("BarFxRows", D_METHOD("compile_scalar", "source", "warnings"), &BarFxRows::compile_scalar);
	ClassDB::bind_static_method("BarFxRows", D_METHOD("compile_vector", "source", "length", "warnings"), &BarFxRows::compile_vector);
	ClassDB::bind_static_method("BarFxRows", D_METHOD("parse_colormap", "source"), &BarFxRows::parse_colormap);
	ClassDB::bind_method(D_METHOD("write_colormap", "image", "row", "values"), &BarFxRows::write_colormap);
	ClassDB::bind_method(D_METHOD("configure", "slots", "row_floats", "tracked", "particles_per_slot", "atlas_size", "seed"), &BarFxRows::configure);
	ClassDB::bind_method(D_METHOD("reset"), &BarFxRows::reset);
	ClassDB::bind_method(D_METHOD("set_detail", "one", "camera", "pixels"), &BarFxRows::set_detail);
	ClassDB::bind_method(D_METHOD("left_out"), &BarFxRows::left_out);
	ClassDB::bind_method(D_METHOD("set_mark", "mark"), &BarFxRows::set_mark);
	ClassDB::bind_method(D_METHOD("begin_group", "id", "keep"), &BarFxRows::begin_group);
	ClassDB::bind_method(D_METHOD("end_group"), &BarFxRows::end_group);
	ClassDB::bind_method(D_METHOD("fade_groups", "ids", "now"), &BarFxRows::fade_groups);
	ClassDB::bind_method(D_METHOD("allocate", "expiry", "now"), &BarFxRows::allocate);
	ClassDB::bind_method(D_METHOD("put_row", "slot", "row"), &BarFxRows::put_row);
	ClassDB::bind_method(D_METHOD("put_float", "slot", "at", "value"), &BarFxRows::put_float);
	ClassDB::bind_method(D_METHOD("particle_indices", "rows"), &BarFxRows::particle_indices);
	ClassDB::bind_method(D_METHOD("bytes"), &BarFxRows::bytes);
	ClassDB::bind_method(D_METHOD("live_bytes", "now"), &BarFxRows::live_bytes);
	ClassDB::bind_method(D_METHOD("live_rows"), &BarFxRows::live_rows);
	ClassDB::bind_method(D_METHOD("take_dirty"), &BarFxRows::take_dirty);
	ClassDB::bind_method(D_METHOD("high"), &BarFxRows::high);
	ClassDB::bind_method(D_METHOD("last_expiry"), &BarFxRows::last_expiry);
	ClassDB::bind_method(D_METHOD("live", "now"), &BarFxRows::live);
	ClassDB::bind_method(D_METHOD("take_recycled"), &BarFxRows::take_recycled);
	ClassDB::bind_method(D_METHOD("acquire_tracked"), &BarFxRows::acquire_tracked);
	ClassDB::bind_method(D_METHOD("release_tracked", "slot"), &BarFxRows::release_tracked);
	ClassDB::bind_method(D_METHOD("tracked_live"), &BarFxRows::tracked_live);
	ClassDB::bind_method(D_METHOD("tracked_free"), &BarFxRows::tracked_free);
	ClassDB::bind_method(D_METHOD("set_ground", "rows", "sim", "ring", "flash"), &BarFxRows::set_ground);
	ClassDB::bind_method(D_METHOD("set_left", "left"), &BarFxRows::set_left);
	ClassDB::bind_method(D_METHOD("standard_flash", "at", "circle_alpha", "flash_alpha", "flash_size", "circle_growth", "ttl", "color", "now"), &BarFxRows::standard_flash);
	ClassDB::bind_method(D_METHOD("add_effect", "components", "mark", "flash"), &BarFxRows::add_effect);
	ClassDB::bind_method(D_METHOD("explode", "effect", "at", "direction", "damage", "hit_unit", "now"), &BarFxRows::explode);
	ClassDB::bind_method(D_METHOD("write_particles", "pos", "spawn_time", "emit", "count", "mul", "gravity", "numbers", "rot", "directional", "texture", "colormap", "anim", "now"), &BarFxRows::write_particles);
}

void BarFxRows::configure(int64_t slots, int64_t row_floats, int64_t tracked, int64_t particles_per_slot, double atlas_size, int64_t seed) {
	slots_ = std::max<int64_t>(slots, 1);
	row_floats_ = std::max<int64_t>(row_floats, 48);
	tracked_ = std::clamp<int64_t>(tracked, 0, slots_ - 1);
	per_slot_ = std::max<int64_t>(particles_per_slot, 1);
	atlas_ = float(std::max(atlas_size, 1.0));
	rng_ = uint64_t(seed) * 2 + 1;
	effects_.clear();
	group_.clear();
	keep_.clear();
	reset();
}

void BarFxRows::reset() {
	data_.assign(size_t(slots_ * row_floats_), 0.0f);
	expiry_.assign(size_t(slots_), -1.0f);
	tracked_free_.clear();
	for (int64_t slot = tracked_ - 1; slot >= 0; --slot) tracked_free_.push_back(int(slot));
	head_ = tracked_;
	high_ = 0;
	last_expiry_ = -1.0;
	dirty_ = true;
	std::fill(group_.begin(), group_.end(), int64_t(0));
	std::fill(keep_.begin(), keep_.end(), uint8_t(0));
	in_group_ = 0;
	in_keep_ = false;
}

uint32_t BarFxRows::next() {
	// PCG32
	const uint64_t old = rng_;
	rng_ = old * 6364136223846793005ULL + 1442695040888963407ULL;
	const uint32_t shifted = uint32_t(((old >> 18u) ^ old) >> 27u), turn = uint32_t(old >> 59u);
	return (shifted >> turn) | (shifted << ((32u - turn) & 31u));
}

// The renderer's _allocate_particle: a ring; a row still alive is skipped (up to
// 64 tries), and when nothing is alive the ring starts again.
int64_t BarFxRows::allocate(double expiry, double now) {
	if (slots_ == 0) return 0;
	if (last_expiry_ < now && head_ != tracked_) {
		head_ = tracked_;
		high_ = 0;
	}
	int64_t head = head_;
	int tries = 0;
	while (expiry_[size_t(head)] > now && tries < 64) {
		if (++head >= slots_) head = tracked_;
		++tries;
	}
	if (tries >= 64) {
		++recycled_;
		// (one that must be seen is not taken over, as long as there is another)
		for (int64_t n = 0; !keep_.empty() && n < slots_ - tracked_ && keep_[size_t(head)] != 0 && expiry_[size_t(head)] > now; ++n)
			if (++head >= slots_) head = tracked_;
	}
	if (!group_.empty()) {
		group_[size_t(head)] = in_group_;
		keep_[size_t(head)] = in_keep_;
		if (in_group_ != 0) group_end_ = std::max(group_end_, expiry);
	}
	expiry_[size_t(head)] = float(expiry);
	head_ = head + 1 < slots_ ? head + 1 : tracked_;
	high_ = std::max(high_, head + 1);
	last_expiry_ = std::max(last_expiry_, expiry);
	dirty_ = true;
	return head;
}

void BarFxRows::begin_group(int64_t id, bool keep) {
	if (group_.empty()) {
		group_.assign(size_t(slots_), 0);
		keep_.assign(size_t(slots_), 0);
	}
	in_group_ = id;
	in_keep_ = keep;
	group_end_ = -1.0;
	if (ground_rows_ != nullptr) ground_rows_->begin_group(id, keep);
}

double BarFxRows::end_group() {
	in_group_ = 0;
	in_keep_ = false;
	const double ground = ground_rows_ != nullptr ? ground_rows_->end_group() : -1.0;
	return std::max(group_end_, ground);
}

int64_t BarFxRows::fade_groups(const PackedInt64Array& ids, double now) {
	if (ids.is_empty()) return 0;
	int64_t faded = 0;
	if (!group_.empty()) {
		std::vector<int64_t> wanted(ids.ptr(), ids.ptr() + ids.size());
		std::sort(wanted.begin(), wanted.end());
		for (int64_t slot = tracked_; slot < high_; ++slot) {
			const int64_t group = group_[size_t(slot)];
			if (group == 0 || double(expiry_[size_t(slot)]) <= now || !std::binary_search(wanted.begin(), wanted.end(), group)) continue;
			// float 43 holds the mark (0 or 1) and twice the frame it fades from
			float& coded = row(slot)[43];
			coded = std::fmod(coded, 2.0f) + 2.0f * float(std::max(std::floor(now), 1.0));
			expiry_[size_t(slot)] = float(std::min(double(expiry_[size_t(slot)]), now + FADE_FRAMES));
			group_[size_t(slot)] = 0;
			dirty_ = true;
			++faded;
		}
	}
	return faded + (ground_rows_ != nullptr ? ground_rows_->fade_groups(ids, now) : 0);
}

void BarFxRows::put_row(int64_t slot, const PackedFloat32Array& values) {
	if (slot < 0 || slot >= slots_ || values.size() < row_floats_) return;
	std::memcpy(row(slot), values.ptr(), size_t(row_floats_) * sizeof(float));
	dirty_ = true;
}

void BarFxRows::put_float(int64_t slot, int64_t at, double value) {
	if (slot < 0 || slot >= slots_ || at < 0 || at >= row_floats_) return;
	row(slot)[at] = float(value);
	dirty_ = true;
}

// Mirror the lane limits in command_engine_ceg_renderer_v1.gd. The texture
// retains physical slots. Leave lifetime, fades and all temporal tests on GPU.
PackedFloat32Array BarFxRows::particle_indices(int64_t rows) const {
	PackedFloat32Array out;
	ERR_FAIL_COND_V(rows < 0 || rows > slots_ || rows > 8192 || per_slot_ != 16 || row_floats_ != 48, out);
	if (!rows) return out;
	out.resize(rows * 16);
	float *ids = out.ptrw();
	int used = 0;
	for (int slot = 0; slot < rows; ++slot) {
		const float *r = data_.data() + slot * 48;
		const float kind = r[27];
		if (!(kind > 0.5f)) continue;
		int lanes = 1;
		if (kind < 1.5f) {
			lanes = 0;
			while (lanes < 16 && !(float(lanes) + r[11] >= r[7])) ++lanes;
		} else if ((kind >= 2.5f && kind < 3.5f) || (kind >= 4.5f && kind < 5.5f)) {
			lanes = 3;
		} else if (kind >= 5.5f && kind < 6.5f) {
			while (lanes < 16 && !(float(lanes) >= r[21])) ++lanes;
		} else if (kind >= 10.5f) {
			lanes = 2;
		}
		for (int k = 0; k < lanes; ++k) ids[used++] = float(slot * 16 + k);
	}
	out.resize(used);
	return out;
}

PackedByteArray BarFxRows::bytes() const {
	PackedByteArray out;
	out.resize(int64_t(data_.size() * sizeof(float)));
	if (!data_.empty()) std::memcpy(out.ptrw(), data_.data(), data_.size() * sizeof(float));
	return out;
}

PackedByteArray BarFxRows::live_bytes(double now) {
	std::vector<int64_t> shown;
	for (int64_t slot = 0; slot < std::max(high_, tracked_); ++slot)
		if (row(slot)[27] > 0.5f && (slot < tracked_ || double(expiry_[size_t(slot)]) >= now)) shown.push_back(slot);
	live_rows_ = int64_t(shown.size());
	int64_t rows = 64;
	while (rows < live_rows_) rows *= 4;
	rows = std::min(rows, slots_);
	PackedByteArray out;
	out.resize(rows * row_floats_ * int64_t(sizeof(float)));
	out.fill(0);
	uint8_t* to = out.ptrw();
	const size_t length = size_t(row_floats_) * sizeof(float);
	for (const int64_t slot : shown) {
		std::memcpy(to, row(slot), length);
		to += length;
	}
	return out;
}

bool BarFxRows::take_dirty() {
	const bool was = dirty_;
	dirty_ = false;
	return was;
}

int64_t BarFxRows::live(double now) const {
	int64_t count = 0;
	for (int64_t i = tracked_; i < high_; ++i) count += expiry_[size_t(i)] > now;
	return count;
}

int64_t BarFxRows::take_recycled() {
	const int64_t count = recycled_;
	recycled_ = 0;
	return count;
}

int64_t BarFxRows::acquire_tracked() {
	if (tracked_free_.empty()) return -1;
	const int slot = tracked_free_.back();
	tracked_free_.pop_back();
	std::fill(row(slot), row(slot) + row_floats_, 0.0f);
	dirty_ = true;
	return slot;
}

bool BarFxRows::release_tracked(int64_t slot) {
	if (slot < 0 || slot >= tracked_ || std::find(tracked_free_.begin(), tracked_free_.end(), int(slot)) != tracked_free_.end()) return false;
	row(slot)[27] = 0.0f;
	tracked_free_.push_back(int(slot));
	dirty_ = true;
	return true;
}

void BarFxRows::set_ground(BarFxRows* rows, Object* sim, const PackedFloat32Array& ring, const PackedFloat32Array& flash) {
	ground_rows_ = rows;
	ground_sim_ = sim != nullptr ? uint64_t(sim->get_instance_id()) : 0;
	ring_[4] = flash_[4] = -1.0f;
	if (ring.size() >= 5) std::copy(ring.ptr(), ring.ptr() + 5, ring_);
	if (flash.size() >= 5) std::copy(flash.ptr(), flash.ptr() + 5, flash_);
}

double BarFxRows::ground_height(double x, double z) const {
	const BarSimNative* sim = Object::cast_to<BarSimNative>(ObjectDB::get_instance(ground_sim_));
	return sim != nullptr ? sim->ground_height(x, z) : 0.0;
}

// CGroundFlash::CalcNormal
Vector3 BarFxRows::ground_normal(const Vector3& mid, double quad_size) const {
	const float q = float(std::max(quad_size, 1.0));
	Vector3 p[4] = {Vector3(mid.x + q, 0, mid.z), Vector3(mid.x - q, 0, mid.z), Vector3(mid.x, 0, mid.z + q), Vector3(mid.x, 0, mid.z - q)};
	for (Vector3& at : p) at.y = float(ground_height(at.x, at.z));
	const Vector3 n0 = (p[2] - p[0]).cross(p[3] - p[0]).normalized(), n1 = (p[3] - p[1]).cross(p[2] - p[1]).normalized();
	const Vector3 normal = (n0 + n1).normalized();
	if (normal.length_squared() < 0.5f) return Vector3(0, 1, 0);
	return normal.y >= 0.0f ? normal : -normal;
}

int64_t BarFxRows::standard_flash(const Vector3& at, double circle_alpha, double flash_alpha, double flash_size, double circle_growth, double ttl, const Vector3& color, double now) {
	if (ground_rows_ == nullptr || int(ttl) <= 0 || ring_[4] < 0.0f || flash_[4] < 0.0f) return 0;
	const double ground = ground_height(at.x, at.z);
	const Vector3 normal = ground_normal(at, flash_size);
	float* r = ground_rows_->row(ground_rows_->allocate(now + double(int(ttl)), now));
	std::memset(r, 0, size_t(ground_rows_->row_floats_) * sizeof(float));
	const float head[12] = {float(at.x), float(ground + 1.0), float(at.z), float(now), float(normal.x), float(normal.y), float(normal.z), 2.0f, float(color.x), float(color.y), float(color.z), 0.0f};
	std::memcpy(r, head, sizeof head);
	r[16] = float(circle_growth);
	r[17] = float(circle_alpha);
	r[18] = float(flash_alpha);
	r[19] = float(flash_size);
	r[20] = float(int(ttl));
	r[27] = KIND_GROUND_STANDARD;
	std::memcpy(r + 32, ring_, 4 * sizeof(float));
	r[36] = ring_[4];
	r[41] = flash_[4];
	std::memcpy(r + 44, flash_, 4 * sizeof(float));
	return 1;
}

bool BarFxRows::write_ground_simple(const float* v, const float* pos, const float* rot, const Component& c, double now) {
	const int ttl = int(v[36]);
	if (ground_rows_ == nullptr || c.texture[4] < 0.0f || ttl <= 0) return false;
	const double ground = ground_height(pos[0], pos[2]);
	const Vector3 normal = ground_normal(Vector3(pos[0], pos[1], pos[2]), double(v[32]) + double(v[35]) * double(ttl));
	float* r = ground_rows_->row(ground_rows_->allocate(now + double(ttl), now));
	std::memset(r, 0, size_t(ground_rows_->row_floats_) * sizeof(float));
	const float head[8] = {pos[0], float(ground + 1.0), pos[2], float(now), float(normal.x), float(normal.y), float(normal.z), 1.0f};
	std::memcpy(r, head, sizeof head);
	r[20] = float(ttl);
	r[22] = v[32];
	r[24] = v[35];
	r[27] = KIND_GROUND_SIMPLE;
	r[28] = rot[0]; r[29] = rot[1]; r[30] = rot[2];
	std::memcpy(r + 32, c.texture, 5 * sizeof(float));
	r[37] = float(c.colormap);
	r[38] = v[10]; r[39] = v[11]; r[40] = v[12];
	return true;
}

int64_t BarFxRows::add_effect(const Array& components, double mark, const Dictionary& flash) {
	Effect made;
	std::vector<Component>& effect = made.components;
	made.mark = float(mark);
	if (!flash.is_empty() && double(flash["flashsize"]) > 1.0) {
		made.flash = true;
		made.flash_ttl = float(double(flash["ttl"]));
		made.circle_alpha = float(double(flash["circlealpha"]));
		made.flash_size = float(double(flash["flashsize"]));
		made.flash_alpha = float(double(flash["flashalpha"]));
		made.circle_growth = float(double(flash["circlegrowth"]));
		made.flash_color = flash["color"];
	}
	for (int64_t i = 0; i < components.size(); ++i) {
		const Dictionary in = components[i];
		Component c;
		const String kind = in["class"];
		if (kind == "CSimpleParticleSystem") c.kind = 1;
		else if (kind == "CHeatCloudProjectile") c.kind = 2;
		else if (kind == "CBitmapMuzzleFlame") c.kind = 3;
		else if (kind == "CExploSpikeProjectile" && in.has("spike_texture")) c.kind = 4;
		else if (kind == "CSimpleGroundFlash" && ground_rows_ != nullptr) c.kind = 5;
		c.flags = int(int64_t(in["flags"]));
		c.count = int(int64_t(in["count"]));
		const PackedFloat32Array consts = in["consts"];
		c.consts.assign(size_t(VALUES), 0.0f);
		for (int64_t k = 0; k < std::min<int64_t>(consts.size(), VALUES); ++k) c.consts[size_t(k)] = consts[k];
		const Array dynamic = in["dynamic"];
		for (int64_t k = 0; k < dynamic.size(); ++k) {
			const Array entry = dynamic[k];
			Step step;
			step.offset = int(int64_t(entry[0]));
			if (step.offset >= VALUES) continue;
			if (step.offset >= 0) {
				const PackedFloat32Array code = entry[1];
				step.code.assign(code.ptr(), code.ptr() + code.size());
				step.integer = bool(entry[2]);
			}
			c.steps.push_back(std::move(step));
		}
		c.texture[4] = c.front[4] = -1.0f;
		if (c.kind == 3) {
			read_texture(in.get("sidetexture", Dictionary()), c.texture, atlas_);
			read_texture(in.get("fronttexture", Dictionary()), c.front, atlas_);
		} else if (c.kind == 4) {
			read_texture(in["spike_texture"], c.texture, atlas_);
		} else if (c.kind != 0) {
			read_texture(in.get("texture", Dictionary()), c.texture, atlas_);
		}
		c.colormap = int(int64_t(in.get("colormap", 0)));
		effect.push_back(std::move(c));
	}
	effects_.push_back(std::move(made));
	return int64_t(effects_.size()) - 1;
}

void BarFxRows::particles(const float* pos, float spawn_time, const float* emit, int count, const float* mul, const float* gravity, float airdrag, float speed, float speed_spread,
                          float emit_rot, float emit_rot_spread, float life, float life_spread, float size, float size_spread, float size_growth, float size_mod,
                          const float* rot, float directional, const float* texture, int colormap, const float* anim, double now) {
	if (one_ > 0.0f && least_ > 0.0f) {
		const float largest = std::fabs(size) + std::fabs(size_spread) + std::max(size_growth, 0.0f) * (std::max(life, 0.0f) + std::max(life_spread, 0.0f));
		const float away = float(camera_.distance_to(Vector3(pos[0], pos[1], pos[2])));
		// (one that its stretching could make larger, or that would still be there when
		// the camera has come down, is left alone)
		if (size_mod <= 1.0f && life + std::max(life_spread, 0.0f) <= 60.0f && directional == 0.0f && largest * 2.0f * one_ < least_ * away) {
			++left_out_;
			return;
		}
	}
	const double expiry = double(spawn_time) + std::max(life, life + life_spread);
	const float seed = float(next() & 0xFFFFFF);
	const int slots = int((count + per_slot_ - 1) / per_slot_);
	for (int part = 0; part < slots; ++part) {
		float* r = row(allocate(expiry, now));
		const float values[48] = {
			pos[0], pos[1], pos[2], spawn_time, emit[0], emit[1], emit[2], float(count), mul[0], mul[1], mul[2], float(part * per_slot_),
			gravity[0], gravity[1], gravity[2], airdrag, speed, speed_spread, emit_rot, emit_rot_spread, life, life_spread, size, size_spread,
			size_growth, size_mod, seed, KIND_PARTICLES, rot[0], rot[1], rot[2], directional, texture[0], texture[1], texture[2], texture[3],
			texture[4], float(colormap), anim[0], anim[1], anim[2], -1.0f, 0.0f, mark_, r[44], r[45], r[46], r[47],
		};
		std::memcpy(r, values, sizeof values);
	}
}

int64_t BarFxRows::write_particles(const Vector3& pos, double spawn_time, const Vector3& emit, int64_t count, const Vector3& mul, const Vector3& gravity,
                                   const PackedFloat32Array& n, const Vector3& rot, bool directional, const PackedFloat32Array& texture, int64_t colormap, const Vector3& anim, double now) {
	if (slots_ == 0 || count <= 0 || n.size() < 11 || texture.size() < 5) return 0;
	const float p[3] = {float(pos.x), float(pos.y), float(pos.z)}, e[3] = {float(emit.x), float(emit.y), float(emit.z)}, m[3] = {float(mul.x), float(mul.y), float(mul.z)},
	            g[3] = {float(gravity.x), float(gravity.y), float(gravity.z)}, r[3] = {float(rot.x), float(rot.y), float(rot.z)}, a[3] = {float(anim.x), float(anim.y), float(anim.z)};
	particles(p, float(spawn_time), e, int(count), m, g, n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7], n[8], n[9], n[10], r, directional ? 1.0f : 0.0f, texture.ptr(), int(colormap), a, now);
	return 1;
}

PackedInt32Array BarFxRows::explode(int64_t effect, const Vector3& at, const Vector3& direction, double damage, bool hit_unit, double now) {
	PackedInt32Array out;
	const Made made = effect >= 0 && size_t(effect) < effects_.size() ? explode_effect(int(effect), at, direction, damage, hit_unit, now) : Made();
	out.push_back(made.objects);
	out.push_back(made.particles);
	out.push_back(made.flashes);
	out.push_back(made.left);
	out.push_back(made.flags);
	return out;
}

// The renderer's _explode.
BarFxRows::Made BarFxRows::explode_effect(int effect, const Vector3& at, const Vector3& direction, double damage, bool hit_unit, double now) {
	Made made;
	const Effect& e = effects_[size_t(effect)];
	// CCustomExplosionGenerator::GetFlagsFromHeight (flags_from_height)
	const double height = at.y, ground = ground_height(at.x, at.z), altitude = height - ground;
	constexpr int GROUND = 1, WATER = 2, AIR = 16, UNDERWATER = 32, UNIT = 64, NO_UNIT = 128;
	if (altitude < -20.0) made.flags = 0;
	else if (height >= 5.0) made.flags = altitude >= 20.0 ? AIR : GROUND;
	else if (std::fabs(height) < 5.0) made.flags = ground > -2.0 ? GROUND : WATER;
	else made.flags = UNDERWATER;
	made.flags |= hit_unit ? UNIT : NO_UNIT;
	mark_ = e.mark;
	if (slots_ > 0) run(effect, e, made.flags, at, direction, damage, now, made);
	mark_ = 0.0f;
	if (e.flash && (made.flags & GROUND) != 0) {
		const int64_t flashed = standard_flash(at, e.circle_alpha, e.flash_alpha, e.flash_size, e.circle_growth, e.flash_ttl, e.flash_color, now);
		made.objects += int(flashed);
	}
	return made;
}

void BarFxRows::run(int effect, const Effect& e, int flags, const Vector3& at, const Vector3& direction, double damage, double now, Made& made) {
	int objects = 0, drawn = 0;
	float v[VALUES], registers[17];
	for (size_t n = 0; n < e.components.size(); ++n) {
		const Component& c = e.components[n];
		if ((c.flags & flags) == 0) continue;
		for (int index = 0; index < c.count; ++index) {
			if (c.kind == 0) {
				if (left_.is_valid()) made.left += int(int64_t(left_.call(effect, int64_t(n), at, direction, damage, index)));
				continue;
			}
			std::memcpy(v, c.consts.data(), sizeof v);
			std::memset(registers, 0, sizeof registers);
			for (const Step& step : c.steps) {
				if (step.offset < 0) {
					// the "dir" keyword: the explosion's direction
					const int offset = -step.offset - 1;
					if (offset + 2 < VALUES) { v[offset] = float(direction.x); v[offset + 1] = float(direction.y); v[offset + 2] = float(direction.z); }
					continue;
				}
				v[step.offset] = evaluate(step.code.data(), step.code.size(), damage, index, registers,
						step.integer, [this] { return random(); });
			}
			const float pos[3] = {float(at.x) + v[0], float(at.y) + v[1], float(at.z) + v[2]};
			const float rot[3] = {v[7] * DEG / 30.0f, v[8] * DEG / 900.0f, v[9] * DEG};
			if (c.kind == 1) {
				const int count = int(v[52]);
				if (count <= 0) continue;
				const float origin[3] = {float(at.x), float(at.y), float(at.z)};
				particles(origin, float(now), v + 32, count, v + 35, v + 38, v[49], v[41], v[42], v[43], v[44], v[45], v[46], v[47], v[48], v[50], v[51], rot, v[53] != 0.0f ? 1.0f : 0.0f, c.texture, c.colormap, v + 10, now);
				++objects;
				drawn += count;
			} else if (c.kind == 2) {
				const float heat = v[32], maxheat = v[33], falloff = v[34];
				if (falloff <= 0.0f || heat <= 0.0f) continue;
				float* r = row(allocate(now + heat / falloff, now));
				std::memset(r, 0, size_t(row_floats_) * sizeof(float));
				r[0] = pos[0]; r[1] = pos[1]; r[2] = pos[2]; r[3] = float(now);
				r[4] = v[3]; r[5] = v[4]; r[6] = v[5]; r[7] = 1.0f;
				r[16] = v[37]; r[17] = v[38]; r[18] = falloff;
				r[20] = heat; r[21] = maxheat; r[22] = v[35]; r[24] = v[36];
				r[27] = KIND_HEAT;
				r[43] = mark_;
				r[28] = rot[0]; r[29] = rot[1]; r[30] = rot[2];
				std::memcpy(r + 32, c.texture, 5 * sizeof(float));
				++objects;
				++drawn;
			} else if (c.kind == 5) {
				if (!write_ground_simple(v, pos, rot, c, now)) continue;
				++objects;
				++made.flashes;
			} else if (c.kind == 3) {
				const int ttl = int(v[42]);
				if ((c.texture[4] < 0.0f && c.front[4] < 0.0f) || ttl <= 0) continue;
				// CBitmapMuzzleFlame::Init: length takes dir's length, then dir is normalized
				float dir[3] = {v[25], v[26], v[27]};
				const float length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
				float speed = v[36] + random() * v[37];
				if (length > 0.000001f) {
					for (float& x : dir) x /= length;
					speed *= length;
				} else {
					dir[0] = 0.0f; dir[1] = 1.0f; dir[2] = 0.0f;
					speed = 0.0f;
				}
				float* r = row(allocate(now + double(ttl), now));
				std::memset(r, 0, size_t(row_floats_) * sizeof(float));
				r[0] = pos[0]; r[1] = pos[1]; r[2] = pos[2]; r[3] = float(now);
				r[4] = dir[0]; r[5] = dir[1]; r[6] = dir[2]; r[7] = 3.0f;
				r[8] = v[13]; r[9] = v[14]; r[10] = v[15];
				r[12] = v[39]; r[13] = v[40]; r[14] = v[41]; r[15] = v[38];
				r[16] = speed; r[17] = v[35];
				r[20] = v[33] * length; r[21] = float(ttl); r[22] = v[32]; r[24] = v[34];
				r[27] = KIND_FLAME;
				r[43] = mark_;
				r[28] = rot[0]; r[29] = rot[1]; r[30] = rot[2];
				r[36] = -1.0f; r[41] = -1.0f;
				if (c.texture[4] >= 0.0f) std::memcpy(r + 32, c.texture, 5 * sizeof(float));
				r[37] = float(c.colormap);
				r[38] = v[10]; r[39] = v[11]; r[40] = v[12];
				if (c.front[4] >= 0.0f) {
					r[41] = c.front[4];
					std::memcpy(r + 44, c.front, 4 * sizeof(float));
				}
				++objects;
				drawn += (c.texture[4] >= 0.0f ? 2 : 0) + (c.front[4] >= 0.0f ? 1 : 0);
			} else {
				if (v[35] <= 0.0f || c.texture[4] < 0.0f) continue;
				// CExploSpikeProjectile::Init: lengthGrowth from dir's length, then dir
				// is divided by lengthGrowth (not by its length), as in the engine
				float dir[3] = {v[25], v[26], v[27]};
				const float growth = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]) * (0.5f + random() * 0.4f);
				if (growth > 0.000001f) for (float& x : dir) x /= growth;
				float* r = row(allocate(now + v[34] / v[35], now));
				std::memset(r, 0, size_t(row_floats_) * sizeof(float));
				r[0] = pos[0]; r[1] = pos[1]; r[2] = pos[2]; r[3] = float(now);
				r[4] = dir[0]; r[5] = dir[1]; r[6] = dir[2]; r[7] = 1.0f;
				r[8] = v[37]; r[9] = v[38]; r[10] = v[39];
				r[12] = v[3]; r[13] = v[4]; r[14] = v[5];
				r[16] = v[32]; r[17] = growth; r[18] = v[33];
				r[20] = v[34]; r[21] = v[35];
				r[27] = KIND_SPIKE;
				r[43] = mark_;
				std::memcpy(r + 32, c.texture, 5 * sizeof(float));
				++objects;
				++drawn;
			}
		}
	}
	made.objects += objects;
	made.particles += drawn;
}

}  // namespace godot
