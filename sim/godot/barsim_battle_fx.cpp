// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
#include "barsim_battle_fx.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>

#include "barsim_native.h"

namespace godot {

namespace {

constexpr int STRIDE = 20;
constexpr float TRACKED_TTL = 4.0f;
constexpr float KIND_RIBBON = 5.0f, KIND_STAGES = 6.0f;
constexpr float LIGHT_GAIN = 12.0f, LIVE_LIFE = 0.33f;
const char* const FLAME_COLORMAP = "1 0.95 0.9 0.032   0.55 0.55 0.40 0.028   0.40 0.28 0.19 0.024   0.033 0.018 0.011 0.04   0.0 0.0 0.0 0.01";

std::string text_of(const String& s) {
	const CharString utf8 = s.utf8();
	return std::string(utf8.get_data(), size_t(utf8.length()));
}

Vector3 color_of(const Variant& value, const Vector3& otherwise) {
	if (value.get_type() != Variant::DICTIONARY) return otherwise;
	const Dictionary d = value;
	if (!d.has("r")) return otherwise;
	const double red = d["r"], green = d.get("g", 0.0), blue = d.get("b", 0.0);
	return Vector3(float(red), float(green), float(blue));
}

float number(const Dictionary& d, const char* key, double otherwise) { return float(double(d.get(String(key), otherwise))); }

bool truth(const Dictionary& d, const char* key, bool otherwise = false) {
	const Variant v = d.get(String(key), otherwise);
	return v.booleanize();
}

}  // namespace

void BarBattleFx::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure", "rows", "setup", "effect_of", "colormap_of", "lights_of", "trailed"), &BarBattleFx::configure);
	ClassDB::bind_method(D_METHOD("set_batch", "kind", "multimesh", "node", "capacity"), &BarBattleFx::set_batch);
	ClassDB::bind_method(D_METHOD("set_lights", "nodes"), &BarBattleFx::set_lights);
	ClassDB::bind_method(D_METHOD("set_enabled", "lights", "distortion"), &BarBattleFx::set_enabled);
	ClassDB::bind_method(D_METHOD("set_detail", "one", "camera", "light_px", "distortion_px"), &BarBattleFx::set_detail);
	ClassDB::bind_method(D_METHOD("set_seed", "seed"), &BarBattleFx::set_seed);
	ClassDB::bind_method(D_METHOD("set_budget", "budget", "classes", "big"), &BarBattleFx::set_budget);
	ClassDB::bind_method(D_METHOD("clear"), &BarBattleFx::clear);
	ClassDB::bind_method(D_METHOD("begin_frame"), &BarBattleFx::begin_frame);
	ClassDB::bind_method(D_METHOD("projectiles", "sim", "new_frame", "now"), &BarBattleFx::projectiles);
	ClassDB::bind_method(D_METHOD("end_frame"), &BarBattleFx::end_frame);
	ClassDB::bind_method(D_METHOD("effects", "sim", "rows", "now"), &BarBattleFx::effects);
	ClassDB::bind_method(D_METHOD("add_piece", "id", "radius", "fire", "life", "phase"), &BarBattleFx::add_piece);
	ClassDB::bind_method(D_METHOD("drop_pieces", "ids"), &BarBattleFx::drop_pieces);
	ClassDB::bind_method(D_METHOD("piece_trail", "id", "age", "at", "speed", "now"), &BarBattleFx::piece_trail);
	ClassDB::bind_method(D_METHOD("piece_trails", "sim", "now"), &BarBattleFx::piece_trails);
	ClassDB::bind_method(D_METHOD("process", "now"), &BarBattleFx::process);
	ClassDB::bind_method(D_METHOD("update_smokers", "now"), &BarBattleFx::update_smokers);
	ClassDB::bind_method(D_METHOD("add_plasma", "id", "pos", "velocity", "gravity", "size", "color", "light", "now"), &BarBattleFx::add_plasma);
	ClassDB::bind_method(D_METHOD("add_thruster", "tag", "pos", "velocity", "dir", "now"), &BarBattleFx::add_thruster);
	ClassDB::bind_method(D_METHOD("add_bolt", "pos", "dir", "velocity", "length", "thickness", "core", "color", "color2", "light", "now"), &BarBattleFx::add_bolt);
	ClassDB::bind_method(D_METHOD("add_dgun", "pos", "velocity", "radius", "age", "light", "now"), &BarBattleFx::add_dgun);
	ClassDB::bind_method(D_METHOD("add_lightning", "id", "from", "to", "thickness", "color"), &BarBattleFx::add_lightning);
	ClassDB::bind_method(D_METHOD("add_beam", "owner", "weapon", "from", "to", "color", "visuals", "now"), &BarBattleFx::add_beam);
	ClassDB::bind_method(D_METHOD("add_light", "at", "light", "now"), &BarBattleFx::add_light);
	ClassDB::bind_method(D_METHOD("add_flying_light", "at", "light"), &BarBattleFx::add_flying_light);
	ClassDB::bind_method(D_METHOD("add_distortion", "at", "radius", "life", "strength", "kind", "ramp_up", "decay", "start_radius", "now"), &BarBattleFx::add_distortion);
	ClassDB::bind_method(D_METHOD("add_smoker", "at", "duration", "size", "burning", "now"), &BarBattleFx::add_smoker);
	ClassDB::bind_method(D_METHOD("set_smoker_flames", "on"), &BarBattleFx::set_smoker_flames);
	ClassDB::bind_method(D_METHOD("set_smoke_ribbons", "on"), &BarBattleFx::set_smoke_ribbons);
	ClassDB::bind_method(D_METHOD("set_flame_sprites", "on"), &BarBattleFx::set_flame_sprites);
	ClassDB::bind_method(D_METHOD("set_lightning_bolts", "on"), &BarBattleFx::set_lightning_bolts);
	ClassDB::bind_method(D_METHOD("set_script_smoke", "on"), &BarBattleFx::set_script_smoke);
	ClassDB::bind_method(D_METHOD("counts"), &BarBattleFx::counts);
	ClassDB::bind_method(D_METHOD("drawn"), &BarBattleFx::drawn);
}

void BarBattleFx::configure(const Ref<BarFxRows>& rows, const Dictionary& setup, const Callable& effect_of, const Callable& colormap_of, const Callable& lights_of, const Callable& trailed) {
	rows_ = rows;
	effect_source_ = effect_of;
	colormap_source_ = colormap_of;
	light_source_ = lights_of;
	trail_source_ = trailed;
	spawn_source_ = setup["spawn"];
	resolve_source_ = setup["resolve"];
	const Dictionary textures = setup["textures"];
	const auto picture = [&](const char* name, float* out) {
		const PackedFloat32Array p = textures.get(String(name), PackedFloat32Array());
		std::fill(out, out + 5, -1.0f);
		if (p.size() >= 5) std::copy(p.ptr(), p.ptr() + 5, out);
	};
	picture("plasmaball", tex_.plasma);
	picture("flare", tex_.flare);
	picture("explo", tex_.explo);
	picture("flame", tex_.flame);
	picture("smoketrail", tex_.smoketrail);
	picture("heatcloud", tex_.heatcloud);
	picture("smoke-beh-anim", tex_.smoke);
	picture("barflame02", tex_.fire);
	picture("graysmoke", tex_.graysmoke);
	picture("bubbletexture", tex_.bubble);
	const PackedFloat32Array thrusters = setup["thrusters"];
	thrusters_.assign(thrusters.ptr(), thrusters.ptr() + thrusters.size());
	thruster_names_.clear();
	const Dictionary names = setup["thruster_names"];
	const Array keys = names.keys();
	for (int64_t i = 0; i < keys.size(); ++i) thruster_names_[text_of(keys[i])] = int(int64_t(names[keys[i]]));
	budget_ = int(int64_t(setup["budget"]));
	period_ = std::max(int(int64_t(setup["period"])), 1);
	max_lights_ = int(int64_t(setup["max_lights"]));
	max_flying_ = int(int64_t(setup["max_flying"]));
	max_smokers_ = int(int64_t(setup["max_smokers"]));
	effects_.clear();
	ceg_effects_.clear();
	for (auto& looks : looks_) looks.clear();
	lights_.clear();
	colormaps_full_ = false;
	map_flame_ = map_spark_ = map_heat_ = map_fire_ = map_smoker_ = map_smoker_fire_ = map_white_ = map_black_ = map_bubble_ = -1;
	clear();
}

void BarBattleFx::set_batch(int64_t kind, const Ref<MultiMesh>& multimesh, Object* node, int64_t capacity) {
	if (kind < 0 || kind >= BATCHES) return;
	Batch& b = batches_[kind];
	b.multimesh = multimesh;
	b.node = node != nullptr ? uint64_t(node->get_instance_id()) : 0;
	b.capacity = int(capacity);
	b.count = 0;
	b.data.assign(size_t(capacity) * STRIDE, 0.0f);
}

void BarBattleFx::set_lights(const Array& nodes) {
	nodes_.clear();
	for (int64_t i = 0; i < nodes.size(); ++i) {
		const Object* node = nodes[i];
		nodes_.push_back(node != nullptr ? uint64_t(node->get_instance_id()) : 0);
	}
	node_shown_.assign(nodes_.size(), false);
}

void BarBattleFx::set_enabled(bool lights, bool distortion) {
	lights_enabled_ = lights;
	distortion_enabled_ = distortion;
}

void BarBattleFx::clear() {
	for (auto& entry : flying_) release(entry.second);
	flying_.clear();
	beams_.clear();
	live_.clear();
	flying_lights_.clear();
	distortions_.clear();
	pieces_.clear();
	smokers_.clear();
	for (int kind = 0; kind < BATCHES; ++kind) {
		batches_[kind].count = 0;
		if (batches_[kind].multimesh.is_valid()) upload(kind);
	}
	for (size_t i = 0; i < nodes_.size(); ++i) {
		OmniLight3D* node = Object::cast_to<OmniLight3D>(ObjectDB::get_instance(nodes_[i]));
		if (node != nullptr) node->set_visible(false);
		node_shown_[i] = false;
	}
}

uint32_t BarBattleFx::next() {
	// PCG32
	const uint64_t old = rng_;
	rng_ = old * 6364136223846793005ULL + 1442695040888963407ULL;
	const uint32_t shifted = uint32_t(((old >> 18u) ^ old) >> 27u), turn = uint32_t(old >> 59u);
	return (shifted >> turn) | (shifted << ((32u - turn) & 31u));
}

Vector3 BarBattleFx::unit_ball() {
	for (int attempt = 0; attempt < 16; ++attempt) {
		const double x = randf() * 2.0 - 1.0, y = randf() * 2.0 - 1.0, z = randf() * 2.0 - 1.0;
		const Vector3 v = Vector3(float(x), float(y), float(z));
		if (v.length_squared() <= 1.0f) return v;
	}
	return Vector3();
}

// ---------------------------------------------------------------- looks

// Whether there is something to draw from; another match's looks are read anew.
bool BarBattleFx::take_looks(const BarSimNative* sim) {
	if (sim == nullptr || sim->fx_ == nullptr || rows_.is_null()) return false;
	if (looks_serial_ != sim->fx_->serial) {
		looks_serial_ = sim->fx_->serial;
		ceg_effects_.clear();
		for (auto& looks : looks_) looks.clear();
		lights_.clear();
	}
	return true;
}

const BarBattleFx::Look& BarBattleFx::look_of(int def, RowKind kind, const Dictionary& row) {
	std::unordered_map<int, Look>& looks = looks_[kind];
	const auto found = looks.find(def);
	if (found != looks.end()) return found->second;
	Look& l = looks[def];
	static const std::pair<const char*, Type> types[] = {
		{"Cannon", CANNON}, {"AircraftBomb", AIRCRAFT_BOMB}, {"EmgCannon", EMG_CANNON}, {"TorpedoLauncher", TORPEDO}, {"DGun", DGUN_BALL}, {"LaserCannon", LASER_CANNON},
		{"BeamLaser", BEAM_LASER}, {"LightningCannon", LIGHTNING_CANNON}, {"MissileLauncher", MISSILE}, {"StarburstLauncher", STARBURST}, {"Flame", FLAME}, {"Shield", SHIELD}, {"Melee", MELEE},
	};
	const std::string type = text_of(row.get("weapon_type", String()));
	for (const auto& known : types)
		if (type == known.first) l.type = known.second;
	Dictionary v;
	const Variant visuals = row.get("visuals", Variant());
	if (visuals.get_type() == Variant::DICTIONARY) v = visuals;
	l.color = color_of(row.get("color", Variant()), Vector3(1.0f, 0.55f, 0.2f));
	l.color2 = color_of(row.get("color2", Variant()), Vector3(1, 1, 1));
	l.beam_color = color_of(row.get("color", Variant()), Vector3(1.0f, 0.7f, 0.3f));
	l.intensity = number(v, "intensity", 0.9);
	l.has_model = String(row.get("model_ref", String())) != String();
	l.hero = l.type == STARBURST;
	l.size = number(row, "size", 4.0);
	l.collision_size = number(row, "collision_size", 1.0);
	l.gl4_size = number(v, "plasma_gl4_size", 0.0);
	l.damage_aoe = number(row, "damage_aoe", 0.0);
	l.damage = number(row, "damage", 0.0);
	l.stages = number(v, "stages", 5.0);
	l.separation = number(v, "separation", 1.0);
	l.size_decay = number(v, "size_decay", 0.0);
	l.alpha_decay = number(v, "alpha_decay", 1.0);
	l.no_gap = truth(v, "no_gap", true);
	l.duration = number(v, "duration", 0.05);
	l.thickness = number(v, "thickness", 2.0);
	l.bolt_thickness = number(v, "thickness", 1.5);
	l.core = number(v, "core_thickness", 0.25);
	l.smoke_trail = truth(row, "smoke_trail");
	l.smoke_period = number(v, "smoke_period", 1.0);
	l.smoke_color = number(v, "smoke_color", 0.65);
	l.smoke_time = std::max(number(v, "smoke_time", 60.0), 1.0f);
	l.smoke_size = number(v, "smoke_size", 7.0);
	l.size_growth = number(v, "size_growth", 0.5);
	l.edge = number(v, "edge_effectiveness", 0.15);
	l.visual_aoe = number(v, "damage_aoe", 0.0);
	l.range = number(v, "range", 300.0);
	l.flare = number(v, "laser_flare_size", 7.0);
	l.paralyzer = truth(v, "paralyzer");
	l.unit_explosion = truth(v, "unit_explosion");
	l.by_velocity = l.type == CANNON || l.type == LASER_CANNON || l.type == TORPEDO || l.type == DGUN_BALL || l.type == FLAME || l.type == AIRCRAFT_BOMB;
	const String trail = row.get("trail_ceg", String());
	const String name = row.get("weapon_name", String());
	if (kind == PROJECTILE) {
		l.trail_name = trail;
		if (trail != String()) l.trail = effect_of(trail);
		const auto config = thruster_names_.find(text_of(trail.to_lower()));
		l.thruster = config != thruster_names_.end() ? config->second : -1;
	}
	// (what the scars' rules leave out whatever the place: _scar)
	l.scars = l.damage_aoe >= 6.0f && !trail.contains("aa") && !name.contains("footstep");
	l.row = row;
	return l;
}

BarBattleFx::Light BarBattleFx::light_of(const Dictionary& d) {
	Light l;
	if (d.is_empty()) return l;
	l.any = true;
	l.radius = float(double(d["radius"]));
	l.color = d["color"];
	l.color2 = d["color2"];
	l.color_time = float(double(d["color_time"]));
	l.a = float(double(d["a"]));
	l.life = float(double(d["life"]));
	l.lift = float(double(d["lift"]));
	return l;
}

const BarBattleFx::Lights& BarBattleFx::lights_of(int def, const Dictionary& row) {
	const auto found = lights_.find(def);
	if (found != lights_.end()) return found->second;
	const Dictionary rules = light_source_.call(row);
	Lights& l = lights_[def];
	l.explosion = light_of(rules["explosion"]);
	l.muzzle = light_of(rules["muzzle"]);
	l.flying = light_of(rules["flying"]);
	return l;
}

int BarBattleFx::effect_of(const String& name) {
	const std::string key = text_of(name);
	const auto found = effects_.find(key);
	if (found != effects_.end()) return found->second;
	const int effect = int(int64_t(effect_source_.call(name)));
	effects_[key] = effect;
	return effect;
}

int BarBattleFx::colormap(int& kept, const char* text) {
	if (kept < 0) kept = std::max(int(int64_t(colormap_source_.call(String(text)))), 0);
	return kept;
}

void BarBattleFx::explode(int effect, const Vector3& at, const Vector3& dir, double damage, double now, int use, float radius) {
	int64_t id = 1;
	if (budget_by_.is_valid()) {
		const float weight = size_t(effect) < effect_weight_.size() ? effect_weight_[size_t(effect)] : 16.0f;
		id = admit(use, at, radius, weight, now + 30.0);
		if (id == 0) return;
	}
	const auto began = std::chrono::steady_clock::now();
	if (id > 1) rows_->begin_group(id, use_class_[use] == EffectBudget::CRITICAL);
	const BarFxRows::Made made = rows_->explode_effect(effect, at, dir, damage, false, now);
	n_objects_ += made.objects;
	n_particles_ += made.particles;
	n_flashes_ += made.flashes;
	++n_explosions_;
	++n_spawn_calls_;
	if (id > 1) {
		if (size_t(effect) >= effect_weight_.size()) effect_weight_.resize(size_t(effect) + 1, 16.0f);
		effect_weight_[size_t(effect)] = float(made.particles + made.flashes);
		budget_by_->extend(id, rows_->end_group(), made.particles + made.flashes);
	}
	const int64_t usec = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - began).count();
	n_spawn_usec_ += usec;
	if (id > 1) budget_by_->note_cost(use_class_[use], usec);
}

void BarBattleFx::set_budget(const Ref<EffectBudget>& budget, const Dictionary& classes, double big) {
	budget_by_ = budget;
	big_ = float(big);
	static const char* const names[USES] = {"big_explosion", "explosion", "trail", "sfx", "piece_trail", "smoker", "distortion"};
	for (int use = 0; use < USES; ++use) use_class_[use] = int(int64_t(classes.get(String(names[use]), -1)));
}

int64_t BarBattleFx::admit(int use, const Vector3& at, float radius, float weight, double until) {
	if (budget_by_.is_null() || !budget_by_->is_enabled() || use_class_[use] < 0) return 1;
	return budget_by_->request(use_class_[use], at, radius, weight, until, true);
}

// What had to give way: rows die away, a smoking wreck and bent air just end.
void BarBattleFx::drain(double now) {
	if (budget_by_.is_null() || !budget_by_->is_enabled()) return;
	const PackedInt64Array gone = budget_by_->take_evicted();
	if (gone.is_empty()) return;
	rows_->fade_groups(gone, now);
	const auto out = [&](int64_t id) { return id > 1 && gone.has(id); };
	const size_t before = distortions_.size();
	distortions_.erase(std::remove_if(distortions_.begin(), distortions_.end(), [&](const Distortion& d) { return out(d.budget); }), distortions_.end());
	if (distortions_.size() != before) {
		distortions_dirty_ = true;
		if (distortions_.empty()) {
			batches_[DISTORTION].count = 0;
			upload(DISTORTION);
		}
	}
	smokers_.erase(std::remove_if(smokers_.begin(), smokers_.end(), [&](const Smoker& s) { return out(s.budget); }), smokers_.end());
}

// ---------------------------------------------------------------- batches

bool BarBattleFx::put(int kind, const Vector3& a, const Vector3& b, const Vector3& c, const Vector3& origin, const Vector3& color, float alpha, const Vector3& custom, float custom_w) {
	Batch& batch = batches_[kind];
	if (batch.count >= batch.capacity) return false;
	const float row[STRIDE] = {float(a.x), float(b.x), float(c.x), float(origin.x), float(a.y), float(b.y), float(c.y), float(origin.y), float(a.z), float(b.z), float(c.z), float(origin.z),
	                           float(color.x), float(color.y), float(color.z), alpha, float(custom.x), float(custom.y), float(custom.z), custom_w};
	std::memcpy(batch.data.data() + size_t(batch.count) * STRIDE, row, sizeof row);
	++batch.count;
	return true;
}

// (what is past the count is whatever it was: not drawn)
void BarBattleFx::upload(int kind) {
	Batch& batch = batches_[kind];
	if (batch.multimesh.is_null()) return;
	if (batch.count > 0) {
		PackedFloat32Array buffer;
		buffer.resize(int64_t(batch.data.size()));
		std::memcpy(buffer.ptrw(), batch.data.data(), batch.data.size() * sizeof(float));
		batch.multimesh->set_buffer(buffer);
	}
	if (batch.multimesh->get_visible_instance_count() == batch.count) return;
	batch.multimesh->set_visible_instance_count(batch.count);
	Node3D* node = Object::cast_to<Node3D>(ObjectDB::get_instance(batch.node));
	if (node != nullptr) node->set_visible(batch.count > 0);
}

void BarBattleFx::begin_frame() {
	for (const int kind : {PLASMA, THRUSTER, BOLT, DGUN, LIGHTNING}) batches_[kind].count = 0;
	flying_lights_.clear();
	trails_left_ = budget_;
}

void BarBattleFx::end_frame() {
	for (const int kind : {PLASMA, THRUSTER, BOLT, DGUN, LIGHTNING}) upload(kind);
}

void BarBattleFx::add_plasma(int64_t id, const Vector3& pos, const Vector3& velocity, double gravity, double size, const Vector3& color, const Dictionary& light, double now) {
	const double seed = std::fmod(double(id) * 0.61803, 1.0);
	put(PLASMA, velocity, Vector3(float(size), float(seed), float(now)), Vector3(float(gravity), 0, 0), pos, color, 1.0f);
	++n_plasma_;
	flying_light(pos, light_of(light));
}

bool BarBattleFx::thruster(int index, const Vector3& pos, const Vector3& velocity, const Vector3& dir, double now) {
	if (index < 0 || size_t(index) * 16 + 16 > thrusters_.size()) return false;
	// length, size, growth, glow size, offset, colour, tip's colour, glow's colour
	const float* c = thrusters_.data() + size_t(index) * 16;
	put(THRUSTER, dir * (velocity.length() + 0.001f), Vector3(c[1], c[0], c[2]), Vector3(c[11], c[12], c[13]), pos - dir * c[4], Vector3(c[5], c[6], c[7]), c[3], Vector3(c[8], c[9], c[10]), float(now));
	++n_thrusters_;
	return true;
}

bool BarBattleFx::add_thruster(const String& tag, const Vector3& pos, const Vector3& velocity, const Vector3& dir, double now) {
	const auto found = thruster_names_.find(text_of(tag.to_lower()));
	return found != thruster_names_.end() && thruster(found->second, pos, velocity, dir, now);
}

void BarBattleFx::add_bolt(const Vector3& pos, const Vector3& dir, const Vector3& velocity, double length, double thickness, double core, const Vector3& color, const Vector3& color2, const Dictionary& light, double now) {
	put(BOLT, dir, Vector3(float(length), float(thickness), float(core)), velocity, pos, color, float(now), color2, 0.0f);
	++n_bolts_;
	flying_light(pos, light_of(light));
}

void BarBattleFx::add_dgun(const Vector3& pos, const Vector3& velocity, double radius, int64_t age, const Dictionary& light, double now) {
	put(DGUN, velocity, Vector3(float(radius * 1.3), float(now), float(std::clamp<int64_t>(age + 1, 1, 10))), Vector3(), pos, Vector3(1, 1, 1), 1.0f);
	++n_dgun_;
	flying_light(pos + Vector3(0, 32, 0), light_of(light));
	if (age % 3 == 0) add_distortion(pos, 60.0, 9.0, 4.0, 1, 1.0, 6.0, 0.35, now);
}

void BarBattleFx::add_lightning(int64_t id, const Vector3& from, const Vector3& to, double thickness, const Vector3& color) {
	if (!lightning_bolts_) return;
	put(LIGHTNING, to - from, Vector3(float(thickness), float(std::fmod(double(id) * 0.734, 7.0) + 1.0), 0), Vector3(), from, color, 1.0f);
	++n_lightning_;
}

void BarBattleFx::add_beam(int64_t owner, int64_t weapon, const Vector3& from, const Vector3& to, const Vector3& color, const Dictionary& visuals, double now) {
	beam(owner << 32 | (weapon & 0xffffffff), from, to, color, number(visuals, "thickness", 2.0), number(visuals, "laser_flare_size", 7.0), number(visuals, "range", 300.0), truth(visuals, "paralyzer"), now);
}

void BarBattleFx::beam(int64_t key, const Vector3& from, const Vector3& to, const Vector3& color, float thickness, float flare, float range, bool paralyzer, double now) {
	Beam b;
	b.key = key;
	b.from = from;
	b.to = to;
	b.color = color;
	b.width = thickness * 0.3f;
	b.flare = flare * thickness;
	b.range = std::max(range, 1.0f);
	b.para = paralyzer ? 1.0f : 0.0f;
	b.ghost = std::floor(3.0f + std::clamp((thickness - 1.5f) / 3.5f, 0.0f, 1.0f) * 5.0f + 0.5f);
	b.seen = now;
	++n_beams_;
	for (Beam& known : beams_)
		if (known.key == key) { known = b; return; }
	beams_.push_back(b);
}

// ----------------------------------------------------------------- lights

void BarBattleFx::light(const Vector3& at, const Light& l, double now) {
	if (!lights_enabled_ || !l.any || l.life <= 0.0f || too_small(at, l.radius, light_px_)) return;
	const float weight = l.a * l.radius;
	if (int(live_.size()) >= max_lights_) {
		size_t weakest = 0;
		for (size_t i = 0; i < live_.size(); ++i)
			if (live_[i].left < live_[weakest].left) weakest = i;
		if (live_.empty() || live_[weakest].left >= weight) return;
		live_.erase(live_.begin() + int64_t(weakest));
		++n_replaced_;
	}
	live_.push_back({at + Vector3(0, l.lift, 0), l, now, weight, weight});
	++n_lights_;
}

void BarBattleFx::flying_light(const Vector3& at, const Light& l) {
	if (lights_enabled_ && l.any && !too_small(at, l.radius, light_px_) && int(flying_lights_.size()) < max_flying_) flying_lights_.emplace_back(at, l);
}

void BarBattleFx::add_light(const Vector3& at, const Dictionary& l, double now) { light(at, light_of(l), now); }
void BarBattleFx::add_flying_light(const Vector3& at, const Dictionary& l) { flying_light(at, light_of(l)); }

void BarBattleFx::set_light(int index, const Vector3& at, float radius, const Vector3& tint, float a) {
	if (size_t(index) >= nodes_.size()) return;
	OmniLight3D* node = Object::cast_to<OmniLight3D>(ObjectDB::get_instance(nodes_[size_t(index)]));
	if (node == nullptr) return;
	const float top = std::max(std::max(float(tint.x), float(tint.y)), std::max(float(tint.z), 0.001f));
	node->set_position(at);
	node->set_param(Light3D::PARAM_RANGE, radius);
	node->set_color(Color(tint.x / top, tint.y / top, tint.z / top));
	node->set_param(Light3D::PARAM_ENERGY, a * top * LIGHT_GAIN * 0.2f * radius);
	if (!node_shown_[size_t(index)]) {
		node_shown_[size_t(index)] = true;
		node->set_visible(true);
	}
}

// ------------------------------------------------------------- distortion

void BarBattleFx::add_distortion(const Vector3& at, double radius, double life, double strength, int64_t kind, double ramp_up, double decay, double start_radius, double now) {
	if (!distortion_enabled_ || radius < 6.0 || too_small(at, radius, distortion_px_)) return;
	// the refraction redraws what is opaque: over water it would show the bed
	if (rows_->ground_height(at.x, at.z) < 0.0) return;
	const int64_t id = admit(DISTORTION_USE, at, float(radius), 1.0f, now + life);
	if (id == 0) return;
	if (int(distortions_.size()) >= batches_[DISTORTION].capacity && !distortions_.empty()) distortions_.erase(distortions_.begin());
	distortions_.push_back({at, {float(radius), float(now), float(life), float(strength), float(kind), float(randf()), float(ramp_up), float(decay), float(start_radius)}, id});
	distortions_dirty_ = true;
	++n_distortions_;
}

void BarBattleFx::explosion_distortion(const Vector3& at, const Look& look, double now) {
	if (look.type == BEAM_LASER || look.type == LIGHTNING_CANNON || look.type == DGUN_BALL || look.type == LASER_CANNON || look.type == SHIELD || look.type == UNKNOWN) return;
	if (look.type == FLAME) {
		if (randf() < 0.2) add_distortion(at, std::max(look.damage_aoe, 20.0f), 20.0, 2.0, 0, 10.0, 10.0, 0.3, now);
		return;
	}
	double reach = double(look.damage_aoe) * (0.75 + 0.4 * std::sqrt(std::max(double(look.edge), 0.0)));
	if (look.unit_explosion) reach *= 2.1;
	if (reach < 16.0) return;
	add_distortion(at, reach * 1.2, std::clamp(7.0 + reach * 0.06, 8.0, 25.0), std::clamp(reach * 0.10, 2.0, 16.0), 1, 1.0, 6.0, 0.24, now);
	if (reach > 40.0) add_distortion(at + Vector3(0, float(reach * 0.2), 0), reach, std::clamp(30.0 + reach * 0.15, 30.0, 60.0), std::clamp(reach * 0.05, 2.0, 6.0), 0, 10.0, 30.0, 0.3, now);
}

void BarBattleFx::muzzle_distortion(const Vector3& at, float damage, float aoe, double now) {
	if (damage < 100.0f) return;
	const bool large = damage > 500.0f;
	add_distortion(at, std::clamp(20.0 + std::sqrt(double(damage)) * 2.2 + double(aoe) * 0.3, 24.0, 160.0), large ? 9.0 : 6.0, large ? 6.0 : 3.0, 1, 1.0, large ? 6.0 : 3.0, 0.4, now);
}

// -------------------------------------------------------------- particles

void BarBattleFx::puff(const Puff& p, double now) {
	if (p.texture == nullptr || p.texture[4] < 0.0f || p.count <= 0) return;
	float texture[5];
	std::copy(p.texture, p.texture + 5, texture);
	if (p.rows > 0) {
		// one row of a sheet whose rows are variants
		const float height = texture[3] / float(p.rows);
		texture[1] += height * float(std::clamp(p.row, 0, p.rows - 1));
		texture[3] = height;
	}
	const float pos[3] = {float(p.pos.x), float(p.pos.y), float(p.pos.z)}, emit[3] = {float(p.emit.x), float(p.emit.y), float(p.emit.z)}, mul[3] = {1, 1, 1},
	            gravity[3] = {float(p.gravity.x), float(p.gravity.y), float(p.gravity.z)}, rot[3] = {float(p.rot.x), float(p.rot.y), float(p.rot.z)}, anim[3] = {float(p.anim.x), float(p.anim.y), float(p.anim.z)};
	rows_->particles(pos, float(now), emit, p.count, mul, gravity, p.airdrag, p.speed, p.speed_spread, 0.0f, p.rot_spread, p.life, p.life_spread, p.size, p.size_spread, p.growth, 1.0f, rot, 0.0f, texture, p.colormap, anim, now);
	++n_objects_;
	n_particles_ += p.count;
}

int BarBattleFx::slot_of(Flying& f, int which) {
	if (f.slots[which] < 0) {
		f.slots[which] = int(rows_->acquire_tracked());
		if (f.slots[which] < 0) ++n_no_slot_;
	}
	return f.slots[which];
}

void BarBattleFx::release(Flying& f) {
	for (int& slot : f.slots) {
		if (slot >= 0 && rows_.is_valid()) rows_->release_tracked(slot);
		slot = -1;
	}
}

// The renderer's write_ribbon, for a smoke trail.
void BarBattleFx::ribbon(int slot, const Vector3& head, const Vector3& dir, float length, float growth, float shade, float ttl, float fall, double now) {
	if (tex_.smoketrail[4] < 0.0f) return;
	float* r = rows_->row(slot >= 0 ? slot : rows_->allocate(now + double(ttl), now));
	std::memset(r, 0, size_t(rows_->row_floats_) * sizeof(float));
	const float row[24] = {float(head.x), float(head.y), float(head.z), float(now), float(dir.x), float(dir.y), float(dir.z), 0.0f, shade, shade, shade, 0.7f,
	                       0.0f, 0.0f, 0.0f, 0.0f, 1.0f, length, length, 1.0f, ttl, 1.0f, fall, growth};
	std::memcpy(r, row, sizeof row);
	r[27] = KIND_RIBBON;
	std::memcpy(r + 32, tex_.smoketrail, 5 * sizeof(float));
	r[41] = -1.0f;
	rows_->dirty_ = true;
}

// The renderer's write_stages.
void BarBattleFx::stages(int slot, const Vector3& pos, const Vector3& dir, const Vector3& velocity, float radius, const Vector3& color, float alpha, float count, float separation, float size_decay, float alpha_decay, bool no_gap, float gravity, const float* texture, double now) {
	if (texture[4] < 0.0f) return;
	float* r = rows_->row(slot >= 0 ? slot : rows_->allocate(now + TRACKED_TTL, now));
	std::memset(r, 0, size_t(rows_->row_floats_) * sizeof(float));
	const float row[24] = {float(pos.x), float(pos.y), float(pos.z), float(now), float(dir.x), float(dir.y), float(dir.z), 0.0f, float(color.x), float(color.y), float(color.z), alpha,
	                       float(velocity.x), float(velocity.y), float(velocity.z), 0.0f, radius, separation, size_decay, alpha_decay, TRACKED_TTL,
	                       float(std::clamp(int(count), 1, int(rows_->per_slot_))), no_gap ? 1.0f : 0.0f, gravity};
	std::memcpy(r, row, sizeof row);
	r[27] = KIND_STAGES;
	std::memcpy(r + 32, texture, 5 * sizeof(float));
	r[38] = 1.0f;
	r[39] = 1.0f;
	r[40] = 30.0f;
	rows_->dirty_ = true;
}

// ------------------------------------------------------------ projectiles

// command_engine_combat_fx_v1.gd, _apply_weapon, for every weapon projectile of the last
// projectile_frame; and command_native_world_view_v1.gd's sorting of who draws what.
Dictionary BarBattleFx::projectiles(BarSimNative* sim, bool new_frame, double now) {
	Dictionary result;
	Array marked, trailed, hero;
	Dictionary drawn;
	result["marked"] = marked;
	result["trailed"] = trailed;
	result["hero"] = hero;
	result["drawn"] = drawn;
	if (!take_looks(sim)) return result;
	++serial_;
	for (size_t n = 0; n < sim->fx_flying_.size(); ++n) {
		const BarSimNative::FlyingColumn& p = sim->fx_flying_[n];
		const Dictionary row = sim->fx_weapons_[int64_t(n)];
		const Look& look = look_of(p.def, PROJECTILE, row);
		const Vector3 &pos = p.at, &velocity = p.speed, &dir = p.dir;
		const auto made = flying_.try_emplace(p.id);
		Flying& f = made.first->second;
		if (made.second) {
			f.start = f.last_smoke = pos;
			++n_visuals_;
		} else if (new_frame) {
			++f.age;
		}
		f.serial = serial_;
		bool is_drawn = false;
		// the definition's cegTag, every simulation frame; the effect's `damage` is
		// the projectile's ttl, and for a flame how far it is through its life
		// (a flame's trail is BAR's flame look: off with its sprites, set_flame_sprites)
		if (new_frame && look.trail != -1 && (look.type != FLAME || flame_sprites_)) {
			double damage = double(p.ttl);
			if (look.type == FLAME) {
				if (f.life <= 0.0f) f.life = std::max(float(p.ttl), 1.0f);
				damage = std::clamp(double(f.age) / double(f.life), 0.0, 1.0);
			}
			if (look.trail >= 0) explode(look.trail, pos, look.by_velocity ? velocity : dir, damage, now, TRAIL, 8.0f);
			else spawn_source_.call(look.trail_name, pos, look.by_velocity ? velocity : dir, damage, look.damage_aoe);
			++n_trails_;
		}
		switch (look.type) {
			case CANNON: case AIRCRAFT_BOMB: case EMG_CANNON: case TORPEDO:
				if (look.has_model) break;
				is_drawn = true;
				if (look.gl4_size > 0.0f) {
					// BAR hides the engine's shell and draws its own
					const double seed = std::fmod(double(p.id) * 0.61803, 1.0);
					put(PLASMA, velocity, Vector3(look.gl4_size, float(seed), float(now)), Vector3(p.gravity, 0, 0), pos, look.color, 1.0f);
					++n_plasma_;
					flying_light(pos, lights_of(p.def, row).flying);
					break;
				}
				stages(slot_of(f, 0), pos, dir, velocity, std::max(look.size, 0.5f), look.color, look.intensity, look.stages, look.separation, look.size_decay, look.alpha_decay, look.no_gap, p.gravity, tex_.plasma, now);
				break;
			case DGUN_BALL: {
				if (look.has_model) break;
				is_drawn = true;
				// CFireBallProjectile: radius is the collision size, not the size
				put(DGUN, velocity, Vector3(std::max(look.collision_size, 1.0f) * 1.3f, float(now), float(std::clamp(f.age + 1, 1, 10))), Vector3(), pos, Vector3(1, 1, 1), 1.0f);
				++n_dgun_;
				flying_light(pos + Vector3(0, 32, 0), lights_of(p.def, row).flying);
				if (f.age % 3 == 0) add_distortion(pos, 60.0, 9.0, 4.0, 1, 1.0, 6.0, 0.35, now);
				if (!new_frame) break;
				// EmitSpark: one a frame behind the ball, 12 frames, size 5
				Puff spark;
				spark.pos = pos - velocity * float(randf() + 0.15);
				spark.emit = velocity * 0.95f + unit_ball() * 0.5f;
				spark.speed = 1.0f;
				spark.life = 12.0f;
				spark.size = 5.0f;
				spark.texture = tex_.explo;
				spark.colormap = colormap(map_spark_, "0.56 0.28 0.19 0.004  0 0 0 0.004");
				puff(spark, now);
				break;
			}
			case LASER_CANNON: {
				if (look.has_model) break;
				is_drawn = true;
				// CLaserProjectile: the bolt grows by its speed each frame up to
				// maxLength and is clamped at the point it was fired from
				const float speed = velocity.length();
				const float travelled = std::max(float((pos - f.start).dot(dir)), 0.0f);
				float length = std::min(std::min(float(f.age + 1) * speed, look.duration * speed * 30.0f), travelled + speed);
				if (p.cur_length > 0.0f) length = p.cur_length;   // CLaserProjectile::curLength itself
				put(BOLT, dir, Vector3(length, look.thickness, look.core), velocity, pos, look.color * look.intensity, float(now), look.color2 * look.intensity, 0.0f);
				++n_bolts_;
				flying_light(pos, lights_of(p.def, row).flying);
				break;
			}
			case BEAM_LASER:
				is_drawn = true;               // (its event draws it: effects)
				break;
			case LIGHTNING_CANNON:
				is_drawn = true;
				if (p.beam_event) break;
				if (pos.distance_squared_to(p.target) >= 0.01f) {
					add_lightning(p.id, pos, p.target, look.bolt_thickness, look.color);
					++n_fx_beams_;
				}
				if (!f.lit) {
					f.lit = true;
					light((pos + p.target) * 0.5f, lights_of(p.def, row).flying, now);
				}
				break;
			case MISSILE: case STARBURST: {
				// the model is the projectile batch's; the flame is BAR's, the
				// engine's small flare and the smoke are here
				if (p.ttl > 0 && thruster(look.thruster, pos, velocity, dir, now)) flying_light(pos - dir * 8.0f, lights_of(p.def, row).flying);
				stages(slot_of(f, 0), pos, dir, velocity, std::max(look.collision_size, look.size) * 0.4f, Vector3(1.0f, 0.82f, 0.71f), 1.0f / 255.0f, 1.0f, 1.0f, 0.0f, 1.0f, true, 0.0f, tex_.flare, now);
				if (look.smoke_trail && smoke_ribbons_) {
					// CSmokeTrailProjectile: a segment per smokePeriod, half width
					// 1 + smokeSize * age / smokeTime, brightness and alpha
					// (1 - age / smokeTime) * 0.7 (seen from the side); the newest
					// segment is stretched to the missile every frame
					const int tracked = slot_of(f, 1);
					const Vector3 segment = pos - f.last_smoke;
					const float length = segment.length(), shade = look.smoke_color * 0.7f, growth = look.smoke_size / look.smoke_time, fall = 1.0f / look.smoke_time;
					const Vector3 along = length > 0.01f ? segment.normalized() : dir;
					bool left = false;
					if (new_frame && f.age % std::max(int(look.smoke_period), 1) == 0 && length > 0.5f) {
						ribbon(-1, pos, along, length, growth, shade, look.smoke_time, fall, now);
						f.last_smoke = pos;
						left = true;
					}
					ribbon(tracked, pos, along, left ? 0.0f : length, growth, shade, TRACKED_TTL, fall, now);
				}
				is_drawn = look.has_model;
				break;
			}
			case FLAME:
				// CFlameProjectile::Draw; the size from the definition, growing
				is_drawn = true;
				if (f.flame) break;
				f.flame = true;
				if (flame_sprites_) {
					Puff flame;
					flame.pos = pos;
					flame.emit = velocity;
					flame.speed = 1.0f;
					flame.life = std::clamp(float(p.ttl), 8.0f, 90.0f);
					flame.size = std::max(look.collision_size, 0.5f);
					flame.growth = look.size_growth;
					flame.texture = tex_.flame;
					flame.colormap = colormap(map_flame_, FLAME_COLORMAP);
					puff(flame, now);
				}
				if (p.id % 5 == 0) {
					Light l = lights_of(p.def, row).flying;
					l.life = 33.0f;
					light(pos, l, now);
					add_distortion(pos + Vector3(0, 15, 0), 40.0, 29.0, 4.0, 0, 15.0, 10.0, 0.3, now);
				}
				break;
			default: break;
		}
		if (look.hero) hero.push_back(row);
		if (look.has_model || !is_drawn) {
			marked.push_back(row);
			if (is_drawn) drawn[p.id] = true;
		}
		if (look.trail_name != String()) {
			Look& asked = looks_[PROJECTILE][p.def];
			if (!asked.trailed_asked) {
				asked.trailed_asked = true;
				asked.trailed = trail_source_.is_valid() && trail_source_.call(row).booleanize();
			}
			if (asked.trailed) trailed.push_back(row);
		}
	}
	for (auto it = flying_.begin(); it != flying_.end();) {
		if (it->second.serial == serial_) { ++it; continue; }
		release(it->second);
		it = flying_.erase(it);
	}
	return result;
}

// ----------------------------------------------------------------- pieces

void BarBattleFx::add_piece(int64_t id, double radius, double fire, double life, int64_t phase) { pieces_[int(id)] = {float(radius), float(fire), float(life), int(phase)}; }

void BarBattleFx::drop_pieces(const PackedInt32Array& ids) {
	for (int64_t i = 0; i < ids.size(); ++i) pieces_.erase(ids[i]);
}

void BarBattleFx::piece_trails(BarSimNative* sim, double now) {
	if (sim == nullptr) return;
	for (const BarSimNative::TrailColumn& t : sim->fx_trails_) {
		if (trails_left_ <= 0) break;
		piece_trail(t.id, t.age, t.at, t.speed, now);
	}
}

// command_engine_combat_fx_v1.gd, _piece_trail.
bool BarBattleFx::piece_trail(int64_t id, int64_t age, const Vector3& at, const Vector3& speed, double now) {
	const auto found = pieces_.find(int(id));
	if (found == pieces_.end() || trails_left_ <= 0 || rows_.is_null()) return false;
	const Piece& piece = found->second;
	if ((age + piece.phase) % period_ != 0) return false;
	const double part = std::clamp(double(age) / double(piece.life), 0.0, 1.0);
	if (part >= 1.0 || randf() < part * 0.5) return false;
	if (age > 4 && double(at.y) - rows_->ground_height(at.x, at.z) < 5.0) return false;
	const int64_t under = admit(PIECE_TRAIL, at, piece.radius, 4.0f, now + 60.0);
	if (under == 0) return false;
	if (under > 1) rows_->begin_group(under, false);
	--trails_left_;
	const double scale = std::clamp(double(piece.radius) / 25.0, 0.18, 0.5), fire = piece.fire;
	const double alpha = (1.0 - part * 0.66) * (fire > 0.0 ? 1.0 : 0.6) * (0.25 + randf() * 0.75) * 0.55;
	const Vector3 drift = speed * 0.3f;
	const double size = (1.0 + randf() * 1.5) * scale * 7.0, shade = 0.12 + randf() * 0.08;
	Puff p;
	p.pos = at;
	const double dx = randf() - 0.5, dy = 0.04 + randf() * 0.16, dz = randf() - 0.5;
	p.emit = drift + Vector3(float(dx), float(dy), float(dz)) * 0.2f;
	p.speed = 0.8f;
	p.speed_spread = 0.5f;
	p.rot_spread = 12.0f;
	p.airdrag = 0.85f;
	p.gravity = Vector3(0, 0.042f, 0);
	p.life = 35.0f * 0.6f;
	p.life_spread = (85.0f - 35.0f) * 0.6f;
	p.size = float(size);
	p.size_spread = float(size * 0.8);
	p.growth = float(size * 0.018 + 0.02);
	p.count = 2;
	p.texture = tex_.smoke;
	p.rows = 8;
	p.row = randi_range(0, 7);
	p.anim = Vector3(8, 1, 61.5f);
	// premultiplied: the shade is the smoke's own, times how much it covers
	if (colormaps_full_) {
		++n_overflow_;
	} else {
		char text[256];
		std::snprintf(text, sizeof text, "%f %f %f %f  %f %f %f %f  0 0 0 0", shade * alpha * 1.4, shade * alpha * 1.4, shade * alpha * 1.4, alpha, shade * alpha * 0.7, shade * alpha * 0.7, shade * alpha * 0.7, alpha * 0.6);
		const int row = int(int64_t(colormap_source_.call(String(text))));
		colormaps_full_ = row == -2;           // (the last of them: such a puff takes row 0, as in the renderer)
		n_overflow_ += row == -2;
		p.colormap = std::max(row, 0);
	}
	p.rot = Vector3(float(randf() * 40.0 - 20.0), 0, float(randf() * 360.0));
	puff(p, now);
	n_trail_particles_ += 2;
	if (fire > 0.0 && randf() < fire) {
		const double life = (20.0 + randf() * 100.0) * 0.25;
		Puff f;
		f.pos = at;
		f.emit = drift;
		f.speed = 1.0f;
		f.airdrag = 0.85f;
		f.gravity = Vector3(0, 0.03f, 0);
		f.life = float(life);
		f.size = float(size * 1.1);
		f.texture = tex_.fire;
		f.rows = 6;
		f.row = randi_range(0, 5);
		f.anim = Vector3(16, 1, float(life + 1.0));
		f.colormap = colormap(map_fire_, "1 0.9 0.7 0.55  1 0.75 0.45 0.4  0.5 0.25 0.1 0.1  0 0 0 0");
		f.rot = Vector3(0, 0, float(randf() * 360.0));
		puff(f, now);
		++n_trail_particles_;
	}
	if (under > 1) budget_by_->extend(under, rows_->end_group(), 3.0);
	return true;
}

// ---------------------------------------------------------------- effects

// command_engine_effect_batch_v1.gd (spawn_trusted) and command_engine_combat_fx_v1.gd
// (apply_effect) for the rows of the last effect_rows.
Dictionary BarBattleFx::effects(BarSimNative* sim, const Array& rows, double now) {
	Dictionary result;
	Array left, scars, sounds, big;
	int64_t named = 0, resolved = 0, fires = 0;
	if (take_looks(sim)) {
		for (const BarSimNative::EffectColumn& e : sim->fx_effects_) {
			if (e.row >= rows.size()) break;
			const Dictionary row = rows[e.row];
			named += e.ceg >= 0;
			fires += e.fire;
			if (e.sound) sounds.push_back(row);
			if (!e.fire && e.aoe > 120.0f) big.push_back(row);
			int effect = -1;
			if (e.ceg >= 0) {
				auto known = ceg_effects_.find(e.ceg);
				if (known == ceg_effects_.end()) {
					const String& name = sim->fx_->ceg_names[size_t(e.ceg)];
					const bool found = resolve_source_.is_valid() && resolve_source_.call(name).booleanize();
					known = ceg_effects_.emplace(e.ceg, Named{effect_of(name), found}).first;
				}
				effect = known->second.effect;
				resolved += known->second.resolved;
			}
			bool here = true;
			switch (e.kind) {
				case barsim::CombatEvent::Explosion: {
					if (!e.known || effect < 0) { here = false; break; }
					explode(effect, e.at, Vector3(0, 1, 0), e.damage, now, e.aoe >= big_ ? BIG_EXPLOSION : EXPLOSION_USE, std::max(e.aoe, 16.0f));
					++n_ceg_explosions_;
					last_ceg_ = sim->fx_->ceg_names[size_t(e.ceg)];
					const Look& look = look_of(e.def, EXPLOSION, row);
					if (e.def >= 0) {
						light(e.at, lights_of(e.def, row).explosion, now);
						explosion_distortion(e.at, look, now);
					}
					if (look.scars) scars.push_back(row);
					++n_spawned_;
					break;
				}
				case BarSimNative::EffectColumn::LUA_CEG:
					if (effect < 0) { here = false; break; }
					explode(effect, e.at, e.dir, e.damage, now, EXPLOSION_USE, std::max(e.aoe, 16.0f));
					++n_ceg_explosions_;
					last_ceg_ = sim->fx_->ceg_names[size_t(e.ceg)];
					++n_spawned_;
					break;
				case barsim::CombatEvent::PieceExploded: {
					++n_spawned_;
					// CUnitScript::Explode: the heat cloud at a thrown piece unless the script said PF_NoHeatCloud
					if ((e.sfx & 128) != 0) break;
					Puff p;
					p.pos = e.at;
					p.life = 8.0f;
					p.size = 3.0f;
					p.growth = 1.4f;
					p.texture = tex_.heatcloud;
					p.colormap = colormap(map_heat_, "1 1 1 0.01  0.4 0.4 0.4 0.01  0 0 0 0.01");
					puff(p, now);
					break;
				}
				case barsim::CombatEvent::ScriptSfx: {
					if (effect == -2) { here = false; break; }
					++n_sfx_;
					if (effect >= 0) {
						explode(effect, e.at, e.dir, 0.0, now, SFX, 8.0f);
						++n_spawned_;
						break;
					}
					if ((e.sfx == 257 || e.sfx == 258) && !script_smoke_) {
						++n_spawned_;               // (the blast layer's puff, combat_fx.cinematic)
						break;
					}
					Puff p;
					p.pos = e.at;
					if (e.sfx == 257 || e.sfx == 258) {
						// CSmokeProjectile(pos, guRNG vector * 0.5 + up * 1.1, 60, 4, 0.5, 0.5 | 0.6)
						const double x = randf() - 0.5, y = 1.1 + (randf() - 0.5), z = randf() - 0.5;
						p.emit = Vector3(float(x), float(y), float(z)) * 0.5f;
						p.speed = 1.0f;
						p.airdrag = 0.96f;
						p.life = 60.0f;
						p.size = 4.0f;
						p.growth = 0.5f;
						p.texture = tex_.graysmoke;
						p.colormap = e.sfx == 257 ? colormap(map_white_, "0.500000 0.500000 0.500000 0.5  0.350000 0.350000 0.350000 0.3  0 0 0 0")
						                          : colormap(map_black_, "0.120000 0.120000 0.120000 0.5  0.084000 0.084000 0.084000 0.3  0 0 0 0");
					} else if (e.sfx == 259) {
						p.emit = Vector3(0, 0.4f, 0);
						p.speed = 1.0f;
						p.life = 40.0f;
						p.life_spread = 20.0f;
						p.size = 1.0f;
						p.size_spread = 2.0f;
						p.growth = 0.04f;
						p.texture = tex_.bubble;
						p.colormap = colormap(map_bubble_, "0.6 0.6 0.6 0.5  0.4 0.4 0.4 0.3  0 0 0 0");
					} else {
						break;
					}
					{
						const int64_t id = admit(SFX, e.at, 8.0f, 1.0f, now + double(p.life + p.life_spread));
						if (id == 0) break;
						if (id > 1) rows_->begin_group(id, use_class_[SFX] == EffectBudget::CRITICAL);
						puff(p, now);
						if (id > 1) budget_by_->extend(id, rows_->end_group(), 1.0);
					}
					++n_spawned_;
					break;
				}
				case barsim::CombatEvent::WeaponFired: {
					// (a plain flash of its own is the caller's)
					if (e.flash || !e.known) { here = false; break; }
					if (e.def >= 0) {
						const Light& muzzle = lights_of(e.def, row).muzzle;
						if (muzzle.any) {
							const Look& look = look_of(e.def, SHOT, row);
							light(e.at, muzzle, now);
							muzzle_distortion(e.at, e.damage, look.visual_aoe, now);
						}
					}
					++n_spawned_;
					break;
				}
				case barsim::CombatEvent::BeamFired: {
					const Look& look = look_of(e.def, SHOT, row);
					if (e.known && look.type == BEAM_LASER) {
						if (e.at.distance_squared_to(e.target) >= 0.01f) {
							beam(int64_t(e.owner) << 32 | uint32_t(e.def), e.at, e.target, look.beam_color, look.thickness, look.flare, look.range, look.paralyzer, now);
							++n_fx_beams_;
						}
					} else if (e.known && look.type == LIGHTNING_CANNON) {
						if (e.at.distance_squared_to(e.target) >= 0.01f) {
							add_lightning(e.sequence, e.at, e.target, look.bolt_thickness, look.beam_color);
							++n_fx_beams_;
						}
					} else {
						here = false;
						break;
					}
					++n_spawned_;
					break;
				}
				case barsim::CombatEvent::FeatureCreated:
					add_smoker(e.at, 300.0, e.radius * 0.3, smoker_flames_, now);
					++n_spawned_;
					break;
				default: here = false; break;
			}
			if (here) ++n_requests_;
			else left.push_back(row);
		}
	}
	result["left"] = left;
	result["scars"] = scars;
	result["sounds"] = sounds;
	result["big"] = big;
	result["named"] = named;
	result["resolved"] = resolved;
	result["fires"] = fires;
	return result;
}

// ------------------------------------------------------------ every frame

int64_t BarBattleFx::process(double now) {
	drain(now);
	// beams: live for the frame they were reported in, then the ghost frames
	if (!beams_.empty() || batches_[BEAM].count > 0) {
		batches_[BEAM].count = 0;
		size_t kept = 0;
		for (size_t i = 0; i < beams_.size(); ++i) {
			const Beam& b = beams_[i];
			const float ghost = float(std::floor(now - b.seen));
			if (ghost > b.ghost || ghost < 0.0f) continue;
			const float life = ghost < 1.0f ? LIVE_LIFE : 0.85f + ghost / b.ghost * 0.15f;
			const bool flare = ghost < 1.0f || ghost <= std::max(1.0f, std::floor(b.ghost * 0.4f + 0.5f));
			const float pulse = flare ? 1.0f - life * 0.7f : 0.0f;
			const Vector3 span = b.to - b.from;
			const float part = std::min(float(span.length_squared()) / (b.range * b.range), 1.0f);
			put(BEAM, span, Vector3(b.width, life, 0.1f + 0.5f * part), Vector3(b.flare * pulse * 0.7f, b.para, 0), b.from, b.color, 1.0f);
			if (kept != i) beams_[kept] = b;
			++kept;
		}
		beams_.resize(kept);
		upload(BEAM);
	}
	// distortion
	if (!distortions_.empty()) {
		const size_t before = distortions_.size();
		distortions_.erase(std::remove_if(distortions_.begin(), distortions_.end(), [&](const Distortion& d) { return !(now - double(d.v[1]) < double(d.v[2])); }), distortions_.end());
		if (before != distortions_.size() || distortions_dirty_) {
			distortions_dirty_ = false;
			batches_[DISTORTION].count = 0;
			for (const Distortion& d : distortions_) put(DISTORTION, Vector3(d.v[0], d.v[1], d.v[2]), Vector3(d.v[3], d.v[4], d.v[5]), Vector3(d.v[6], d.v[7], d.v[8]), d.at, Vector3(1, 1, 1), 1.0f);
			upload(DISTORTION);
		}
	}
	// lights
	size_t index = 0;
	while (index < live_.size()) {
		LiveLight& entry = live_[index];
		const double age = now - entry.born;
		const float part = float(age / double(entry.light.life));
		if (part >= 1.0f || part < 0.0f) {
			live_.erase(live_.begin() + int64_t(index));
			continue;
		}
		entry.left = entry.weight * (1.0f - part);
		// the light rises at once and fades over its life after a quarter of it
		const float fade = 1.0f - std::clamp((part - 0.25f) / 0.75f, 0.0f, 1.0f);
		const Vector3 tint = entry.light.color.lerp(entry.light.color2, std::clamp(float(age) / entry.light.color_time, 0.0f, 1.0f));
		set_light(int(index), entry.at, entry.light.radius, tint, entry.light.a * fade);
		++index;
	}
	const auto hide = [&](size_t at) {
		if (at >= nodes_.size() || !node_shown_[at]) return;
		node_shown_[at] = false;
		OmniLight3D* node = Object::cast_to<OmniLight3D>(ObjectDB::get_instance(nodes_[at]));
		if (node != nullptr) node->set_visible(false);
	};
	for (size_t rest = index; rest < size_t(max_lights_); ++rest) hide(rest);
	for (int flying = 0; flying < max_flying_; ++flying) {
		if (size_t(flying) < flying_lights_.size()) {
			const Light& l = flying_lights_[size_t(flying)].second;
			set_light(max_lights_ + flying, flying_lights_[size_t(flying)].first, l.radius, l.color, l.a);
		} else {
			hide(size_t(max_lights_ + flying));
		}
	}
	int64_t busy = 0;
	for (int kind = 0; kind < BATCHES; ++kind) busy |= int64_t(batches_[kind].count > 0) << kind;
	return busy;
}

void BarBattleFx::add_smoker(const Vector3& at, double duration, double size, bool burning, double now) {
	const int64_t id = admit(SMOKER, at, float(size), 8.0f, now + duration);
	if (id == 0) return;
	if (int(smokers_.size()) >= max_smokers_ && !smokers_.empty()) smokers_.erase(smokers_.begin());
	smokers_.push_back({at, now + duration, now, float(size), float(duration), burning, id});
	++n_smokers_;
}

// command_engine_combat_fx_v1.gd, _update_smokers.
void BarBattleFx::update_smokers(double now) {
	size_t index = 0;
	while (index < smokers_.size()) {
		Smoker& s = smokers_[index];
		const double left = s.until - now;
		if (left <= 0.0) {
			smokers_.erase(smokers_.begin() + int64_t(index));
			continue;
		}
		++index;
		if (now < s.next) continue;
		s.next = now + 4.0;
		Puff p;
		p.pos = s.at + unit_ball() * s.size;
		p.emit = unit_ball() * 0.3f + Vector3(0, 1, 0);
		p.speed = 1.0f;
		p.airdrag = 0.97f;
		p.life = float(left / 6.0 + 20.0);
		p.size = 6.0f;
		p.growth = 0.4f;
		p.texture = tex_.smoke;
		p.rows = 8;
		p.row = randi_range(0, 7);
		p.anim = Vector3(8, 1, 61.5f);
		p.colormap = colormap(map_smoker_, "0.25 0.25 0.25 0.5  0.2 0.2 0.2 0.4  0.1 0.1 0.1 0.2  0 0 0 0");
		p.rot = Vector3(float(randf() * 20.0 - 10.0), 0, float(randf() * 360.0));
		puff(p, now);
		if (s.burning && left / std::max(double(s.duration), 1.0) > 0.5 && randf() < 0.6) {
			const double life = 12.0 + randf() * 14.0;
			Puff f;
			f.pos = s.at + unit_ball() * s.size * 0.7f;
			f.emit = Vector3(0, 0.25f, 0);
			f.speed = 1.0f;
			f.life = float(life);
			f.size = std::max(s.size * 0.8f, 5.0f);
			f.texture = tex_.fire;
			f.rows = 6;
			f.row = randi_range(0, 5);
			f.anim = Vector3(16, 1, float(life + 1.0));
			f.colormap = colormap(map_smoker_fire_, "1 0.9 0.7 0.5  1 0.7 0.4 0.35  0.4 0.2 0.1 0.1  0 0 0 0");
			puff(f, now);
		}
	}
}

// ------------------------------------------------------------------ counts

Dictionary BarBattleFx::counts() const {
	Dictionary fx, weapon, ceg, batch, result;
	fx["weapon_visuals"] = n_visuals_;
	fx["trail_cegs"] = n_trails_;
	fx["debris_trail_particles"] = n_trail_particles_;
	fx["beams"] = n_fx_beams_;
	fx["script_sfx"] = n_sfx_;
	fx["smokers"] = n_smokers_;
	weapon["plasma"] = n_plasma_;
	weapon["beams"] = n_beams_;
	weapon["thrusters"] = n_thrusters_;
	weapon["bolts"] = n_bolts_;
	weapon["dgun"] = n_dgun_;
	weapon["lightning"] = n_lightning_;
	weapon["lights"] = n_lights_;
	weapon["lights_replaced"] = n_replaced_;
	weapon["distortions"] = n_distortions_;
	ceg["objects_spawned"] = n_objects_;
	ceg["particles_spawned"] = n_particles_;
	ceg["ground_flashes_spawned"] = n_flashes_;
	ceg["explosions"] = n_explosions_;
	ceg["spawn_calls"] = n_spawn_calls_;
	ceg["spawn_usec"] = n_spawn_usec_;
	ceg["colormap_overflow"] = n_overflow_;
	ceg["tracked_exhausted"] = n_no_slot_;
	batch["spawned"] = n_spawned_;
	batch["spawn_requests"] = n_requests_;
	batch["ceg_explosions"] = n_ceg_explosions_;
	result["fx"] = fx;
	result["weapon"] = weapon;
	result["ceg"] = ceg;
	result["batch"] = batch;
	result["last_ceg"] = last_ceg_;
	result["live_projectiles"] = int64_t(flying_.size());
	result["live_smokers"] = int64_t(smokers_.size());
	result["live_lights"] = int64_t(live_.size());
	result["live_flying_lights"] = int64_t(flying_lights_.size());
	result["live_distortions"] = int64_t(distortions_.size());
	PackedInt32Array drawn;
	for (const Batch& b : batches_) drawn.push_back(b.count);
	result["drawn"] = drawn;
	return result;
}

Dictionary BarBattleFx::drawn() const {
	Dictionary result;
	Array batches, lights, flying;
	for (const Batch& b : batches_) {
		PackedFloat32Array data;
		data.resize(int64_t(b.count) * STRIDE);
		if (b.count > 0) std::memcpy(data.ptrw(), b.data.data(), size_t(data.size()) * sizeof(float));
		batches.push_back(data);
	}
	for (const LiveLight& l : live_) {
		Array row;
		row.push_back(l.at);
		row.push_back(l.born);
		row.push_back(l.weight);
		lights.push_back(row);
	}
	for (const auto& l : flying_lights_) {
		Array row;
		row.push_back(l.first);
		row.push_back(l.second.radius);
		flying.push_back(row);
	}
	result["batches"] = batches;
	result["lights"] = lights;
	result["flying"] = flying;
	result["smokers"] = int64_t(smokers_.size());
	return result;
}

}  // namespace godot
