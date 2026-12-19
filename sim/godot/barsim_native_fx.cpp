// BAR native simulation, Godot binding: what flies and what went off, as the
// rows the client draws. Presentation only: it reads the simulation and holds
// no rule of the game. The fixed half of a row (a weapon's look, its sounds and
// effect names) is the client's own data, handed over once
// (set_presentation_looks); a row is a copy of that with what moves filled in.
#include "barsim_native.h"
#include "barsim_row_write.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/core/object.hpp>

namespace godot {

using barsim_godot::write_float, barsim_godot::write_int, barsim_godot::write_vector;

namespace {

// The rows' keys, made once: making a String of a literal for every row and
// field costs more than setting it.
struct Keys {
#define K(name) Variant name = String(#name)
	K(x); K(y); K(z);
	K(projectile_id); K(position); K(velocity); K(direction); K(gravity); K(team_color); K(owner_id); K(team_id); K(piece_index); K(explode_flags); K(age);
	K(model_piece_index); K(spin_angle); K(spin_axis); K(projectile_type); K(ttl); K(weapon_num); K(target_unit_id); K(start_position); K(target_position);
	K(cur_length); K(beam_event); K(weapon_def_id); K(weapon_name); K(at); K(speed); K(dir);
	K(sequence); K(frame); K(damage_aoe); K(source_audio); K(source_ceg); K(sfx_type); K(projectile_id_); K(hit_unit_id); K(beam_length); K(muzzle_flash);
	K(aim_position); K(salvo_start); K(damage); K(size); K(duration); K(weapon_type);
	K(row); K(dry_audio); K(wet_audio); K(audio); K(salvo_gap); K(sound_trigger);
#undef K
};

const Keys& keys() {
	static const Keys* k = new Keys;       // (Variants must not outlive the engine's types: never freed)
	return *k;
}

Dictionary vec(const barsim::Vec3& v) {
	const Keys& k = keys();
	Dictionary d;
	d[k.x] = double(v.x);
	d[k.y] = double(v.y);
	d[k.z] = double(v.z);
	return d;
}

void set_vec(Dictionary& d, const barsim::Vec3& v) {
	const Keys& k = keys();
	write_float(d, k.x, v.x);
	write_float(d, k.y, v.y);
	write_float(d, k.z, v.z);
}

Vector3 vector3(const barsim::Vec3& v) { return Vector3(v.x, v.y, v.z); }

}  // namespace

int BarSimNative::FxLooks::ceg_id(const String& name) {
	if (name == String()) return -1;
	const CharString utf8 = name.utf8();
	const auto made = ceg_ids.try_emplace(std::string(utf8.get_data(), size_t(utf8.length())), int(ceg_names.size()));
	if (made.second) ceg_names.push_back(name);
	return made.first->second;
}

void BarSimNative::set_presentation_looks(const Dictionary& looks) {
	ahead_.Settle();                      // (the step writes what is read here)
	fx_ = std::make_unique<FxLooks>();
	static uint64_t made = 0;
	fx_->serial = ++made;
	const Dictionary projectiles = looks.get("projectiles", Dictionary());
	const Array ids = projectiles.keys();
	for (int64_t i = 0; i < ids.size(); ++i) fx_->projectiles[int(int64_t(ids[i]))] = projectiles[ids[i]];
	fx_->piece = looks.get("piece", Dictionary());
	fx_->unknown = looks.get("unknown", Dictionary());
	const Dictionary explosions = looks.get("explosions", Dictionary());
	const Array explosion_ids = explosions.keys();
	for (int64_t i = 0; i < explosion_ids.size(); ++i) {
		const Dictionary e = explosions[explosion_ids[i]];
		FxLooks::Explosion& out = fx_->explosions[int(int64_t(explosion_ids[i]))];
		out.row = e["row"];
		out.dry = e.get("dry_audio", Variant());
		out.wet = e.get("wet_audio", Variant());
		out.ceg = fx_->ceg_id(Dictionary(out.row["source_ceg"])["name"]);
		out.aoe = float(double(out.row["damage_aoe"]));
		out.damage = float(double(out.row["damage"]));
	}
	fx_->unknown_explosion = looks.get("unknown_explosion", Dictionary());
	fx_->piece_explosion = looks.get("piece_explosion", Dictionary());
	const Dictionary fires = looks.get("fires", Dictionary());
	const Array fire_ids = fires.keys();
	for (int64_t i = 0; i < fire_ids.size(); ++i) {
		const Dictionary f = fires[fire_ids[i]];
		FxLooks::Fire& out = fx_->fires[int(int64_t(fire_ids[i]))];
		out.row = f["row"];
		out.audio = f.get("audio", Variant());
		out.salvo_gap = int(int64_t(f.get("salvo_gap", 1)));
		out.sound_trigger = bool(f.get("sound_trigger", false));
		out.beam = bool(f.get("beam", false));
		out.damage = float(double(out.row["damage"]));
	}
	fx_->unknown_fire = looks.get("unknown_fire", Dictionary());
	fx_->beam_unknown_type = looks.get("beam_unknown_type", String("BeamLaser"));
	fx_->script_sfx = looks.get("script_sfx", Dictionary());
	fx_->shield_hit = looks.get("shield_hit", Dictionary());
	fx_->wreck_smoke = looks.get("wreck_smoke", Dictionary());
	fx_->lua_ceg = looks.get("lua_ceg", Dictionary());
	const Dictionary sfx = looks.get("unit_sfx", Dictionary());
	const Array sfx_ids = sfx.keys();
	for (int64_t i = 0; i < sfx_ids.size(); ++i) {
		const Array generators = sfx[sfx_ids[i]];
		fx_->unit_sfx[int(int64_t(sfx_ids[i]))] = generators;
		std::vector<int>& cegs = fx_->unit_sfx_cegs[int(int64_t(sfx_ids[i]))];
		for (int64_t n = 0; n < generators.size(); ++n) cegs.push_back(fx_->ceg_id(Dictionary(generators[n])["name"]));
	}
	const Dictionary damages = looks.get("damages", Dictionary());
	const Array damage_ids = damages.keys();
	for (int64_t i = 0; i < damage_ids.size(); ++i) fx_->damages[int(int64_t(damage_ids[i]))] = double(damages[damage_ids[i]]);
	fx_->team_colors = looks.get("team_colors", Array());
	fx_rows_.clear();
	fx_made_.clear();
	fx_events_.clear();
	fx_last_shot_.clear();
}

// Rows of everything in flight `ally_team` sees (-1: everything), in the shape
// of the adapter's projectiles_received. A projectile keeps its row: the next
// call writes the new place into it.
Array BarSimNative::projectile_rows(int64_t ally_team) {
	Array rows;
	if (!sim_ || fx_ == nullptr) return rows;
	const Keys& k = keys();
	take_flight(int(ally_team));
	++fx_serial_;
	fx_weapons_ = Array();
	fx_new_pieces_ = Array();
	fx_gone_pieces_ = PackedInt32Array();
	fx_flying_.clear();
	fx_rows_.reserve(flight_.told.all.size() * 2);
	for (const barsim_godot::FlyingView& p : flight_.told.all) {
		const bool piece = p.type == barsim::ProjectileType::Piece;
		FxRow& r = fx_rows_[p.id];
		const bool fresh = r.serial == 0 || r.weapon_def != p.def || r.piece != piece || r.age > p.age || r.owner != p.owner;
		const barsim::Vec3& heading = p.dir;
		if (fresh) {
			if (r.serial != 0 && r.piece) fx_gone_pieces_.push_back(p.id);
			const auto made = fx_made_.find(p.id);
			r = made != fx_made_.end() ? made->second : make_fx_row(p);
		} else if (piece && (r.node != 0 || r.unread)) {
			// its own node is moved by place_pieces: who draws it reads no row
			// (or nobody draws it: leave_piece)
		} else {
			if (!r.slots_looked) find_fx_slots(r);
			if (r.slots[FxRow::PX] != nullptr) {
				using barsim_godot::put_float;
				const barsim::Vec3* values[] = {&p.pos, &p.speed, &heading};
				for (int v = 0; v < 3; ++v) {
					put_float(r.slots[FxRow::PX + 3 * v], values[v]->x);
					put_float(r.slots[FxRow::PY + 3 * v], values[v]->y);
					put_float(r.slots[FxRow::PZ + 3 * v], values[v]->z);
				}
			} else {
				set_vec(r.position, p.pos);
				set_vec(r.velocity, p.speed);
				set_vec(r.direction, heading);
			}
			if (piece) {
				r.row[k.spin_angle] = double(p.spin_angle);
				if (r.model_piece >= 0 && p.model_piece != r.model_piece) {
					r.model_piece = p.model_piece;
					r.row[k.model_piece_index] = p.model_piece;
				}
			} else if (p.type == barsim::ProjectileType::BeamLaser || p.type == barsim::ProjectileType::Lightning) {
				set_vec(r.target, p.target);
				r.row[k.start_position] = vec(p.start);
			} else if (p.type == barsim::ProjectileType::Missile || p.type == barsim::ProjectileType::Starburst) {
				set_vec(r.target, p.target);
				r.row[k.gravity] = double(p.gravity);
			}
		}
		if (!fresh) {
			// (the owner's team, or what it was when the owner was last there)
			const int team = p.team >= 0 ? p.team : r.team;
			if (team != r.team) {
				r.team = team;
				r.row[k.team_id] = team;
				if (fx_->team_colors.size() > 0) r.row[k.team_color] = fx_->team_colors[std::max(team, 0) % fx_->team_colors.size()];
			}
			if (p.owner_shown != r.owner_shown) {
				r.owner_shown = p.owner_shown;
				r.row[k.owner_id] = p.owner_shown;
			}
			if (!piece) {
				if (p.target_shown != r.target_shown) {
					r.target_shown = p.target_shown;
					r.row[k.target_unit_id] = p.target_shown;
				}
				if (p.type == barsim::ProjectileType::Laser) write_float(r.row, k.cur_length, p.cur_length);
				if (r.slots[FxRow::TTL] != nullptr) {
					barsim_godot::put_int(r.slots[FxRow::TTL], p.ttl);
					barsim_godot::put_vector(r.slots[FxRow::AT], vector3(p.pos));
					barsim_godot::put_vector(r.slots[FxRow::SPEED], vector3(p.speed));
					barsim_godot::put_vector(r.slots[FxRow::DIR], vector3(heading).normalized());
				} else {
					write_int(r.row, k.ttl, p.ttl);
					write_vector(r.row, k.at, vector3(p.pos));
					write_vector(r.row, k.speed, vector3(p.speed));
					write_vector(r.row, k.dir, vector3(heading).normalized());
				}
			}
			if (r.node == 0 && !r.unread) {
				if (r.slots[FxRow::AGE] != nullptr) barsim_godot::put_int(r.slots[FxRow::AGE], p.age);
				else write_int(r.row, k.age, p.age);
			}
		}
		r.age = p.age;
		r.serial = fx_serial_;
		if (piece) {
			const float spin = float(double(p.spin_angle) * 3.14159265358979323846 / 180.0);
			r.spin_speed = fresh ? 0.0f : spin - r.spin;
			r.spin = spin;
			r.at = vector3(p.pos);
			r.speed = vector3(p.speed);
			const Vector3 axis = vector3(p.spin);
			if (axis.length_squared() > 0.0001f) r.axis = axis.normalized();
			if (fresh) fx_new_pieces_.push_back(r.row);
		} else {
			fx_weapons_.push_back(r.row);
			fx_flying_.push_back({p.id, p.def, p.ttl, p.gravity, p.cur_length, p.type == barsim::ProjectileType::BeamLaser, vector3(p.pos), vector3(p.speed), vector3(heading).normalized(), vector3(p.target)});
		}
		rows.push_back(r.row);
	}
	for (auto it = fx_rows_.begin(); it != fx_rows_.end();) {
		if (it->second.serial == fx_serial_) ++it;
		else {
			if (it->second.piece) fx_gone_pieces_.push_back(it->first);
			it = fx_rows_.erase(it);
		}
	}
	fx_made_.clear();
	return rows;
}

// Where a kept row's values lie, so that they are written there (as find_slots for the
// rows of units); none where the dictionaries do not keep their values in place.
void BarSimNative::find_fx_slots(FxRow& r) const {
	r.slots_looked = true;
	std::fill(std::begin(r.slots), std::end(r.slots), nullptr);
	if (!steady_slots()) return;
	const Keys& k = keys();
	const Variant* axes[] = {&k.x, &k.y, &k.z};
	for (int i = 0; i < 3; ++i) {
		r.slots[FxRow::PX + i] = &r.position[*axes[i]];
		r.slots[FxRow::VX + i] = &r.velocity[*axes[i]];
		r.slots[FxRow::DX + i] = &r.direction[*axes[i]];
	}
	r.slots[FxRow::AGE] = &r.row[k.age];
	if (!r.piece) {
		r.slots[FxRow::AT] = &r.row[k.at];
		r.slots[FxRow::SPEED] = &r.row[k.speed];
		r.slots[FxRow::DIR] = &r.row[k.dir];
		r.slots[FxRow::TTL] = &r.row[k.ttl];
	}
}

// The row of something that has just come to fly (made on the step's thread where
// there is one: it is nobody else's yet).
BarSimNative::FxRow BarSimNative::make_fx_row(const barsim_godot::FlyingView& p) const {
	const Keys& k = keys();
	static const char* const type_names[] = {"piece", "explosive", "beam_laser", "laser", "missile", "fire_ball", "starburst", "lightning", "flame"};
	static const std::vector<Variant>* const type_variants = [] {
		auto* v = new std::vector<Variant>;
		for (const char* name : type_names) v->push_back(String(name));
		v->push_back(String("unknown"));
		return v;
	}();
	const bool piece = p.type == barsim::ProjectileType::Piece;
	FxRow r;
	r.weapon_def = p.def;
	r.piece = piece;
	r.owner = p.owner;
	r.age = p.age;
	const auto look = fx_->projectiles.find(p.def);
	r.row = (piece ? fx_->piece : (look != fx_->projectiles.end() ? look->second : fx_->unknown)).duplicate();
	r.position = vec(p.pos);
	r.velocity = vec(p.speed);
	r.direction = vec(p.dir);
	r.row[k.projectile_id] = p.id;
	r.row[k.position] = r.position;
	r.row[k.velocity] = r.velocity;
	r.row[k.direction] = r.direction;
	r.row[k.piece_index] = p.piece;
	r.row[k.explode_flags] = p.explode_flags;
	r.spin_axis = vec(p.spin);
	r.row[k.spin_axis] = r.spin_axis;
	r.row[k.spin_angle] = double(p.spin_angle);
	r.row[k.gravity] = double(p.gravity);
	r.model_piece = p.model_piece;
	r.row[k.model_piece_index] = p.model_piece;
	if (!piece) {
		const size_t kind = size_t(p.type) < sizeof type_names / sizeof type_names[0] ? size_t(p.type) : type_variants->size() - 1;
		r.row[k.projectile_type] = (*type_variants)[kind];
		r.row[k.weapon_num] = p.weapon_num;
		r.row[k.start_position] = vec(p.start);
		r.target = vec(p.target);
		r.row[k.target_position] = r.target;
		if (p.type == barsim::ProjectileType::BeamLaser) r.row[k.beam_event] = true;
		r.target_shown = p.target_shown;
		r.row[k.target_unit_id] = p.target_shown;
		r.row[k.ttl] = p.ttl;
		if (p.type == barsim::ProjectileType::Laser) r.row[k.cur_length] = double(p.cur_length);
	}
	r.team = p.team;
	r.row[k.team_id] = p.team;
	if (fx_->team_colors.size() > 0) r.row[k.team_color] = fx_->team_colors[std::max(p.team, 0) % fx_->team_colors.size()];
	r.owner_shown = p.owner_shown;
	r.row[k.owner_id] = p.owner_shown;
	r.row[k.age] = p.age;
	r.row[k.at] = vector3(p.pos);
	r.row[k.speed] = vector3(p.speed);
	r.row[k.dir] = vector3(p.dir).normalized();
	return r;
}

// On the step's thread: the rows of what was not there when the last snapshot was
// made, and of what went off since.
void BarSimNative::prepare_fx() {
	if (fx_ == nullptr) return;
	fx_made_.clear();
	if (flight_.fresh) {
		for (const barsim_godot::FlyingView& p : flight_.next.all)
			if (fx_rows_.find(p.id) == fx_rows_.end()) fx_made_.emplace(p.id, make_fx_row(p));
	}
	if (effects_ally_ >= -1) make_effects(effects_ally_);
}

Dictionary BarSimNative::projectile_frame(int64_t ally_team, int64_t trail_period) {
	Dictionary result;
	result["rows"] = projectile_rows(ally_team);
	result["weapons"] = fx_weapons_;
	result["new_pieces"] = fx_new_pieces_;
	result["gone_pieces"] = fx_gone_pieces_;
	fx_trails_.clear();
	const int period = std::max(int(trail_period), 1);
	for (const auto& entry : fx_rows_)
		if (entry.second.node != 0 && (entry.second.age + entry.first % period) % period == 0)
			fx_trails_.push_back({entry.first, entry.second.age, entry.second.at, entry.second.speed});
	std::sort(fx_trails_.begin(), fx_trails_.end(), [](const TrailColumn& a, const TrailColumn& b) { return a.id < b.id; });
	return result;
}

void BarSimNative::leave_piece(int64_t projectile_id) {
	const auto it = fx_rows_.find(int(projectile_id));
	if (it != fx_rows_.end()) it->second.unread = it->second.piece;
}

bool BarSimNative::bind_piece(int64_t projectile_id, Object* node, const Vector3& scale, const Vector3& center) {
	const auto it = fx_rows_.find(int(projectile_id));
	if (it == fx_rows_.end() || !it->second.piece || Object::cast_to<Node3D>(node) == nullptr) return false;
	it->second.node = node->get_instance_id();
	it->second.scale = scale;
	it->second.center = center;
	if (it->second.axis == Vector3()) it->second.axis = Vector3(0, 1, 0);
	return true;
}

void BarSimNative::place_pieces(double frames_ahead) {
	const float ahead = float(frames_ahead);
	for (auto& entry : fx_rows_) {
		FxRow& r = entry.second;
		if (r.node == 0) continue;
		Node3D* node = Object::cast_to<Node3D>(ObjectDB::get_instance(r.node));
		if (node == nullptr) { r.node = 0; continue; }
		// the mesh spins about its own middle, as a piece thrown from where it sat
		const Basis basis = Basis(r.axis, r.spin + r.spin_speed * ahead).scaled(r.scale);
		node->set_transform(Transform3D(basis, r.at + r.speed * ahead - basis.xform(r.center)));
	}
}

bool BarSimNative::fx_visible(const barsim::Vec3& pos, int ally) const {
	if (ally < 0 || !sim_->LosEnabled()) return true;
	if (sim_->IsPosInLos(pos, ally)) return true;
	return pos.y - sim_->GetMap().HeightReal(pos.x, pos.z) > 20.0f && sim_->IsPosInAirLos(pos, ally);
}

int BarSimNative::fx_known(int unit_id, int ally) const {
	if (ally < 0 || unit_id < 0 || !sim_->LosEnabled()) return unit_id;
	barsim::Sim::UnitVisibility vis;
	return sim_->GetUnit(unit_id) != nullptr && sim_->GetUnitVisibility(unit_id, ally, vis) && vis.inLos ? unit_id : -1;
}

bool BarSimNative::made_effects(const Array& rows) const {
	if (rows.is_empty() || size_t(rows.size()) != fx_effects_.size()) return false;
	const Dictionary first = rows[0];
	return int64_t(first[keys().sequence]) == fx_effects_[0].sequence;
}

// The effect events since the last call that `ally_team` sees (-1: all), in
// order, numbered from `sequence` + 1: {"rows", "sequence", "shields" ({unit id:
// power its shield has left}), counts by kind}.
Dictionary BarSimNative::effect_rows(int64_t ally_team, int64_t sequence) {
	Dictionary result;
	if (!sim_ || fx_ == nullptr) {
		result["rows"] = Array();
		result["shields"] = Dictionary();
		result["sequence"] = sequence;
		return result;
	}
	// (the step's thread has made those of its step, what went off since is added)
	effects_ally_ = int(ally_team);
	collect_combat_events();
	make_effects(effects_ally_);
	const Keys& k = keys();
	Array rows = std::exchange(made_.rows, Array());
	fx_effects_.swap(made_.columns);
	made_.columns.clear();
	for (EffectColumn& column : fx_effects_) {
		column.sequence = ++sequence;
		Dictionary row = rows[column.row];
		write_int(row, k.sequence, sequence);
	}
	result["rows"] = rows;
	result["shields"] = std::exchange(made_.shields, Dictionary());
	result["sequence"] = sequence;
	result["fires"] = std::exchange(made_.fires, 0);
	result["beams"] = std::exchange(made_.beams, 0);
	result["script_sfx"] = std::exchange(made_.sfx, 0);
	result["script_sfx_skipped"] = std::exchange(made_.skipped, 0);
	result["lua"] = std::exchange(made_.lua, 0);
	result["wrecks"] = std::exchange(made_.wrecks, 0);
	return result;
}

void BarSimNative::make_effects(int at) {
	const Keys& k = keys();
	Array& rows = made_.rows;
	Dictionary& shields = made_.shields;
	int64_t &fires = made_.fires, &beams = made_.beams, &sfx = made_.sfx, &skipped = made_.skipped, &lua = made_.lua, &wrecks = made_.wrecks;
	const auto own_or_visible = [&](int owner, const barsim::Vec3& pos) {
		if (at < 0 || !sim_.quiet()->LosEnabled()) return true;
		const barsim::Unit* u = sim_.quiet()->GetUnit(owner);
		return (u != nullptr && u->allyTeam == at) || fx_visible(pos, at);
	};
	const auto add = [&](Dictionary& row, int frame, int kind, const barsim::Vec3& pos) -> EffectColumn& {
		row[k.sequence] = 0;                   // (numbered by effect_rows)
		row[k.frame] = frame;
		EffectColumn& column = made_.columns.emplace_back();
		column.kind = kind;
		column.row = int(rows.size());
		column.at = vector3(pos);
		column.dir = Vector3(0, 1, 0);
		column.fire = true;
		rows.push_back(row);
		return column;
	};
	for (const barsim::CombatEvent& ev : fx_events_) {
		switch (ev.type) {
			case barsim::CombatEvent::ShieldHit: {
				shields[ev.a] = double(ev.f);
				if (!fx_visible(ev.pos, at)) break;
				Dictionary row = fx_->shield_hit.duplicate();
				row[k.position] = vec(ev.pos);
				row[k.owner_id] = ev.a;
				const auto damage = fx_->damages.find(ev.weaponDef);
				row[k.damage] = damage != fx_->damages.end() ? damage->second : 100.0;
				add(row, ev.frame, ev.type, ev.pos);
				break;
			}
			case barsim::CombatEvent::Explosion: {
				if (!fx_visible(ev.pos, at)) break;
				const auto look = fx_->explosions.find(ev.weaponDef);
				Dictionary row = (look != fx_->explosions.end() ? look->second.row : fx_->unknown_explosion).duplicate();
				row[k.position] = vec(ev.pos);
				row[k.owner_id] = fx_known(ev.a, at);
				bool sound = false;
				if (look != fx_->explosions.end()) {
					// CExplosionGeneratorHandler's dry or wet (as the adapter's _explosion_is_wet)
					const float ground = sim_.quiet()->GetMap().HeightReal(ev.pos.x, ev.pos.z);
					bool wet = false;
					if (ev.pos.y - ground >= -20.0f && ev.pos.y < 5.0f) wet = std::fabs(ev.pos.y) < 5.0f ? ground <= -2.0f : true;
					const Variant& audio = wet ? look->second.wet : look->second.dry;
					sound = audio.get_type() == Variant::DICTIONARY;
					if (sound) row[k.source_audio] = audio;
				} else {
					row[k.weapon_def_id] = ev.weaponDef;
					row[k.weapon_name] = String("weapon_") + String::num_int64(ev.weaponDef);
					row[k.damage_aoe] = double(ev.f);
				}
				EffectColumn& column = add(row, ev.frame, ev.type, ev.pos);
				column.fire = false;
				column.def = ev.weaponDef;
				column.sound = sound;
				column.known = look != fx_->explosions.end();
				column.aoe = column.known ? look->second.aoe : ev.f;
				if (column.known) {
					column.ceg = look->second.ceg;
					column.damage = look->second.damage;
				}
				break;
			}
			case barsim::CombatEvent::PieceExploded: {
				if (!own_or_visible(ev.a, ev.pos)) break;
				Dictionary row = fx_->piece_explosion.duplicate();
				row[k.position] = vec(ev.pos);
				row[k.owner_id] = fx_known(ev.a, at);
				row[k.explode_flags] = ev.c;
				add(row, ev.frame, ev.type, ev.pos).sfx = ev.c;
				break;
			}
			case barsim::CombatEvent::ScriptSfx: {
				if (!own_or_visible(ev.a, ev.pos)) break;
				if (ev.c >= 2048) { ++skipped; break; }
				Variant ceg;
				int ceg_number = -1;
				if (ev.c >= 1024) {
					const barsim::Unit* u = sim_.quiet()->GetUnit(ev.a);
					const auto names = u != nullptr ? fx_->unit_sfx.find(u->def->id) : fx_->unit_sfx.end();
					if (names == fx_->unit_sfx.end() || ev.c - 1024 >= names->second.size()) { ++skipped; break; }
					ceg = names->second[ev.c - 1024];
					ceg_number = fx_->unit_sfx_cegs[u->def->id][size_t(ev.c - 1024)];
				} else if (ev.c < 257 || ev.c > 259) {
					++skipped;
					break;
				}
				Dictionary row = fx_->script_sfx.duplicate();
				row[k.position] = vec(ev.pos);
				row[k.direction] = vec(ev.dir);
				row[k.sfx_type] = ev.c;
				row[k.owner_id] = fx_known(ev.a, at);
				row[k.piece_index] = ev.b;
				if (ceg.get_type() == Variant::DICTIONARY) row[k.source_ceg] = ceg;
				EffectColumn& column = add(row, ev.frame, ev.type, ev.pos);
				column.dir = vector3(ev.dir);
				column.sfx = ev.c;
				column.ceg = ceg_number;
				++sfx;
				break;
			}
			case barsim::CombatEvent::WeaponFired: {
				if (!own_or_visible(ev.a, ev.pos)) break;
				const auto look = fx_->fires.find(ev.weaponDef);
				const bool known = look != fx_->fires.end();
				int32_t& last = fx_last_shot_.try_emplace(int64_t(ev.a) << 16 | int64_t(ev.b & 0xffff), -100000).first->second;
				const bool salvo_start = ev.frame - last > (known ? look->second.salvo_gap : 1) + 1;
				last = ev.frame;
				const barsim::Unit* u = sim_.quiet()->GetUnit(ev.a);
				const bool scripted = u != nullptr && fx_->unit_sfx.find(u->def->id) != fx_->unit_sfx.end();
				const bool flash = !(known && look->second.beam) && !scripted;
				const bool sound = known && look->second.audio.get_type() == Variant::DICTIONARY && (salvo_start || !look->second.sound_trigger);
				++fires;
				if (!flash && !sound) break;   // nothing to hear and nothing to draw: a later beam frame of a salvo
				Dictionary row = (known ? look->second.row : fx_->unknown_fire).duplicate();
				row[k.position] = vec(ev.pos);
				row[k.direction] = vec(ev.dir);
				row[k.owner_id] = fx_known(ev.a, at);
				if (sound) row[k.source_audio] = look->second.audio;
				row[k.muzzle_flash] = flash;
				// (where an enemy out of sight aims is not told)
				row[k.aim_position] = vec(own_or_visible(ev.a, ev.target) ? ev.target : ev.pos);
				row[k.weapon_num] = ev.b;
				row[k.target_unit_id] = fx_known(ev.c, at);
				row[k.salvo_start] = salvo_start;
				EffectColumn& column = add(row, ev.frame, ev.type, ev.pos);
				column.dir = vector3(ev.dir);
				column.def = ev.weaponDef;
				column.owner = ev.a;
				column.known = known;
				column.sound = sound;
				column.flash = flash;
				column.damage = known ? look->second.damage : 0.0f;
				break;
			}
			case barsim::CombatEvent::BeamFired: {
				barsim::Vec3 from = ev.pos, to = ev.target;
				const barsim::Unit* u = sim_.quiet()->GetUnit(ev.a);
				if (at >= 0 && sim_.quiet()->LosEnabled() && !(u != nullptr && u->allyTeam == at)) {
					// the part of it that is seen: cut where sight ends
					const bool sees_from = fx_visible(from, at), sees_to = fx_visible(to, at);
					if (!sees_from && !sees_to) break;
					if (sees_from != sees_to) {
						barsim::Vec3 seen = sees_from ? from : to, hidden = sees_from ? to : from;
						for (int i = 0; i < 10; ++i) {
							const barsim::Vec3 middle((seen.x + hidden.x) * 0.5f, (seen.y + hidden.y) * 0.5f, (seen.z + hidden.z) * 0.5f);
							if (fx_visible(middle, at)) seen = middle; else hidden = middle;
						}
						if (sees_from) to = seen; else from = seen;
					}
				}
				const auto look = fx_->fires.find(ev.weaponDef);
				Dictionary row = (look != fx_->fires.end() ? look->second.row : fx_->unknown_fire).duplicate();
				if (look == fx_->fires.end()) row[k.weapon_type] = fx_->beam_unknown_type;
				row[k.position] = vec(from);
				row[k.direction] = vec(ev.dir);
				row[k.owner_id] = fx_known(ev.a, at);
				row[k.target_position] = vec(to);
				row[k.projectile_id] = ev.b;
				row[k.hit_unit_id] = fx_known(ev.c, at);
				row[k.beam_length] = double(ev.f);
				EffectColumn& column = add(row, ev.frame, ev.type, from);
				column.target = vector3(to);
				column.def = ev.weaponDef;
				column.owner = fx_known(ev.a, at);
				column.known = look != fx_->fires.end();
				++beams;
				break;
			}
			case barsim::CombatEvent::FeatureCreated: {
				// a wreck smokes for a while
				if (ev.b < 0 || !fx_visible(ev.pos, at)) break;
				const barsim::Feature* f = sim_.quiet()->GetFeature(ev.a);
				const double radius = f != nullptr ? double(f->radius) : 16.0;
				Dictionary row = fx_->wreck_smoke.duplicate();
				barsim::Vec3 pos = ev.pos;
				pos.y += float((f != nullptr ? double(f->height) : radius) * 0.5);
				row[k.position] = vec(pos);
				row[k.size] = radius * 0.3;
				row[k.owner_id] = fx_known(ev.b, at);
				add(row, ev.frame, ev.type, pos).radius = float(radius);
				++wrecks;
				break;
			}
			default: break;
		}
	}
	fx_events_.clear();
	if (fx_last_shot_.size() > 4096) {
		const int now = sim_.quiet()->Frame();
		for (auto it = fx_last_shot_.begin(); it != fx_last_shot_.end();) {
			if (now - it->second > 900) it = fx_last_shot_.erase(it); else ++it;
		}
	}
	if (lua_host_ != nullptr) {
		for (const barsim::lua::EffectEvent& ev : lua_host_.quiet()->TakeEffectEvents()) {
			if (ev.name.empty() || !fx_visible(ev.pos, at)) continue;
			// (FX-27: BAR's tree feller's flames, for Command's rendered fire on the tree too)
			if (ev.name.rfind("treeburn", 0) == 0 && tree_burns_.size() < 4096) {
				const float size = ev.name.find("large") != std::string::npos ? 6.0f : (ev.name.find("tiny") != std::string::npos ? 2.5f : (ev.name.find("small") != std::string::npos ? 3.5f : 4.5f));
				tree_burns_.push_back(ev.pos.x); tree_burns_.push_back(ev.pos.y); tree_burns_.push_back(ev.pos.z); tree_burns_.push_back(size);
			}
			auto found = fx_cegs_.find(ev.name);
			if (found == fx_cegs_.end()) {
				Dictionary ceg;
				String name = String::utf8(ev.name.c_str()).to_lower();
				if (name.begins_with("custom:")) name = name.substr(7);
				ceg["name"] = name;
				ceg["source"] = String("lua_spawn_ceg");
				ceg["source_metadata"] = true;
				ceg["authoritative_invocation"] = true;
				found = fx_cegs_.emplace(ev.name, ceg).first;
			}
			Dictionary row = fx_->lua_ceg.duplicate();
			row[k.position] = vec(ev.pos);
			row[k.direction] = vec(ev.dir);
			row[k.damage_aoe] = double(std::max(ev.radius, 0.0f));
			row[k.damage] = double(ev.damage);
			row[k.source_ceg] = found->second;
			EffectColumn& column = add(row, ev.frame, EffectColumn::LUA_CEG, ev.pos);
			column.fire = false;
			column.dir = vector3(ev.dir);
			column.damage = ev.damage;
			column.aoe = std::max(ev.radius, 0.0f);
			column.ceg = fx_->ceg_id(found->second["name"]);
			++lua;
		}
	}
}

}  // namespace godot
