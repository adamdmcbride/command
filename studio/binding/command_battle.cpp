#include "command_battle.h"

#include "barsim/sim.h"
#include "barsim/view.h"

#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/core/class_db.hpp>

using namespace godot;

struct CommandBattle::Inside {
	barsim::Sim sim;
	int unit(const String &name) const {
		const barsim::UnitDef *def = sim.Defs().FindByName(name.utf8().get_data());
		return def ? def->id : -1;
	}
	const char *name(int def) const {
		const barsim::UnitDef *found = sim.Defs().Find(def);
		return found ? found->name.c_str() : "";
	}
	String weapon(int id) const {
		for (const barsim::WeaponDef &w : sim.Defs().combat.weaponDefs) {
			if (w.id == id) {
				return w.name.c_str();
			}
		}
		return String();
	}
};

namespace {
std::string text(const Variant &v) {
	const CharString s = (v.get_type() == Variant::STRING ? String(v) : JSON::stringify(v, "", false, true)).utf8();
	return std::string(s.get_data(), size_t(s.length()));
}
// What the simulation calls the plain words in `from`, under any of its own that `from` has.
void put(Dictionary &to, const String &name, const Variant &value) {
	if (!to.has(name)) {
		to[name] = value;
	}
}
constexpr double A_SECOND = 30.0;

Dictionary weapon_from(const Dictionary &from, int64_t id, int64_t armours) {
	Dictionary w = from.duplicate();
	const String kind = from.get("kind", "cannon");
	const double speed = double(from.get("speed", 300.0)) / A_SECOND;
	put(w, "id", id);
	put(w, "type", String(kind == "missile" ? "MissileLauncher" : kind == "laser" ? "LaserCannon" : kind == "beam" ? "BeamLaser" : kind == "lightning" ? "LightningCannon" : "Cannon"));
	Array damages; // a number for each kind of armour
	damages.resize(armours);
	damages.fill(from.get("damage", 10.0));
	put(w, "damages", damages);
	put(w, "damageAreaOfEffect", 2.0 * double(from.get("blast", 4.0)));
	put(w, "craterMult", from.get("crater", 0.0));
	put(w, "impulseFactor", from.get("push", 0.1));
	put(w, "projectilespeed", speed);
	put(w, "turret", true);
	if (kind == "missile") {
		put(w, "startvelocity", speed * 0.3);
		put(w, "weaponAcceleration", speed * 0.05);
		put(w, "tracks", true);
		put(w, "turnRate", 6000);
		put(w, "flightTime", 6);
	} else if (kind == "beam") {
		put(w, "beamtime", 0.1);
	} else if (kind == "laser") {
		put(w, "duration", 0.05);
	}
	return w;
}
Dictionary unit_from(const Dictionary &from, int64_t id, Dictionary &moves) {
	Dictionary u = from.duplicate();
	put(u, "id", id);
	const int wide = int(MAX(1.0, Math::round(double(from.get("wide", 32.0)) / 16.0))); // its footprint, in pairs of squares
	put(u, "xsize", wide * 2);
	put(u, "zsize", wide * 2);
	put(u, "radius", wide * 8.0);
	put(u, "mass", 100.0 * wide * wide);
	const double speed = from.get("speed", 0.0);
	if (speed > 0 && !bool(from.get("canFly", false))) {
		put(u, "canMove", true);
		put(u, "maxAcc", speed / A_SECOND / 20.0);
		put(u, "maxDec", speed / A_SECOND / 8.0);
		put(u, "turnRate", double(from.get("turn", 120.0)) * (65536.0 / 360.0) / A_SECOND);
		put(u, "turnInPlaceSpeedLimit", speed / A_SECOND * 0.5);
		put(u, "turnInPlaceAngleLimit", 60.0);
		if (!u.has("moveDef")) {
			const double slope = from.get("slope", 30.0);
			const String name = String("w") + String::num_int64(wide) + "s" + String::num(slope);
			u["moveDef"] = name;
			Dictionary m;
			m["name"] = name;
			m["footprintX"] = wide;
			m["footprintZ"] = wide;
			m["maxSlope"] = slope;
			m["maxWaterDepth"] = from.get("depth", 10.0);
			m["allowRawMovement"] = true;
			moves[name] = m;
		}
	}
	put(u, "metalCost", from.get("metal", 0.0));
	put(u, "energyCost", from.get("energy", 0.0));
	put(u, "losRadius", from.get("sight", 400.0));
	put(u, "sightDistance", from.get("sight", 400.0));
	put(u, "radarRadius", from.get("radar", 0));
	put(u, "modCategories", Array::make("any"));
	put(u, "buildTime", double(from.get("seconds", 10.0)) * 100.0);
	if (from.has("builds")) {
		put(u, "buildOptions", from["builds"]);
		put(u, "isBuilder", true);
		put(u, "buildSpeed", 100.0); // so a thing's `seconds` are one builder's
		if (speed <= 0) {
			put(u, "isFactory", true);
			put(u, "yardmap", String("y").repeat(wide * wide * 4));
		}
	}
	if (speed <= 0) {
		put(u, "isImmobile", true);
		put(u, "isBuilding", true);
	}
	Array mounts;
	const Array mounts_given = from.get("weapons", Array()); // const: a list that may not be changed is only read right so
	for (const Variant &w : mounts_given) {
		if (w.get_type() == Variant::DICTIONARY) {
			mounts.push_back(w);
			continue;
		}
		Dictionary m;
		m["def"] = w;
		mounts.push_back(m);
	}
	u["weapons"] = mounts;
	put(u, "numWeapons", mounts.size());
	return u;
}
Vector3 three(const barsim::Vec3 &v) { return Vector3(v.x, v.y, v.z); }
int16_t heading(double degrees) { return int16_t(int64_t(Math::round(degrees * (65536.0 / 360.0)))); }
} // namespace

#define READY(...) ERR_FAIL_NULL_V_MSG(in, __VA_ARGS__, "call start first")
#define READY_VOID ERR_FAIL_NULL_MSG(in, "call start first")

CommandBattle::CommandBattle() {}
CommandBattle::~CommandBattle() {}

bool CommandBattle::start(const Dictionary &battle) {
	barsim::DefTable defs;
	std::string why;
	Dictionary units, weapons;
	Dictionary made_moves;
	const Array armours = battle.get("armours", Array::make("default"));
	Array kinds, arms, moves = Array(battle.get("moves", Array())).duplicate();
	const Array units_given = battle.get("units", Array()); // const: a list that may not be changed is only read right so
	for (const Variant &unit : units_given) {
		kinds.push_back(unit_from(unit, kinds.size() + 1, made_moves));
	}
	const Array weapons_given = battle.get("weapons", Array()); // const: a list that may not be changed is only read right so
	for (const Variant &weapon : weapons_given) {
		arms.push_back(weapon_from(weapon, arms.size() + 1, armours.size()));
	}
	moves.append_array(made_moves.values());
	units["schema"] = "barsim.defs.v1";
	units["moveDefs"] = moves;
	units["unitDefs"] = kinds;
	weapons["schema"] = "barsim.combatdefs.v1";
	weapons["armorTypes"] = armours;
	weapons["weaponDefs"] = arms;
	weapons["units"] = kinds;
	const Variant made = battle.get("defs", units), armed = battle.get("combat", weapons);
	ERR_FAIL_COND_V_MSG(!defs.LoadJsonText(text(made), why), false, why.c_str());
	if (battle.has("combat") || battle.has("weapons")) {
		ERR_FAIL_COND_V_MSG(!defs.LoadCombatDefsJsonText(text(armed), why), false, why.c_str());
	}
	const Vector2i size = Vector2(battle.get("size", Vector2(1024, 1024))) / barsim::SQUARE_SIZE;
	ERR_FAIL_COND_V_MSG(size.x < 32 || size.y < 32 || size.x > 2048 || size.y > 2048 || size.x % 32 || size.y % 32, false, "a size is 256 to 16384 each way, in steps of 256");
	const size_t count = size_t(size.x + 1) * size_t(size.y + 1);
	const PackedFloat32Array heights = battle.get("heights", PackedFloat32Array());
	ERR_FAIL_COND_V_MSG(heights.size() != 0 && size_t(heights.size()) != count, false, String("heights are one for each corner, every 8 units: ") + String::num_uint64(count) + " of them");
	std::vector<float> corners(count, float(double(battle.get("height", 64.0)))); // 0 is the sea's level, and guns do not fire under water
	if (heights.size() != 0) {
		corners.assign(heights.ptr(), heights.ptr() + count);
	}
	barsim::Map map;
	ERR_FAIL_COND_V_MSG(!barsim::Map::FromCorners(size.x, size.y, std::move(corners), map, why), false, why.c_str());
	std::unique_ptr<Inside> next = std::make_unique<Inside>();
	next->sim.SetThreads(int(battle.get("threads", 4)));
	ERR_FAIL_COND_V_MSG(!next->sim.Init(std::move(map), std::move(defs), why), false, why.c_str());
	ERR_FAIL_COND_V_MSG(!next->sim.PathLayers().Valid(), false, "no ways can be found on land of this size: try 1024, 1536 or 2048 each way");
	if (battle.has("seed")) {
		next->sim.SetSyncedRandomSeed(uint64_t(int64_t(battle["seed"])));
	}
	if (battle.get("sight", false)) {
		barsim::LosConfig sides;
		sides.numAllyTeams = int(battle.get("sides", 2));
		next->sim.EnableLos(sides);
		ERR_FAIL_COND_V_MSG(!next->sim.LoadSensorDefsJsonText(text(weapons), why), false, why.c_str());
	}
	in = std::move(next);
	return true;
}
bool CommandBattle::add_team(int64_t team, int64_t side, double metal, double energy) {
	READY(false);
	ERR_FAIL_COND_V_MSG(!in->sim.SetAllyTeam(int(team), int(side)) || !in->sim.AddTeam(int(team)), false, "a team is a number from 0, added before its units");
	in->sim.AddTeamResource(int(team), "m", float(metal));
	in->sim.AddTeamResource(int(team), "e", float(energy));
	return true;
}
int64_t CommandBattle::add_unit(const String &name, int64_t team, const Vector2 &at, double degrees) {
	READY(-1);
	const int def = in->unit(name);
	ERR_FAIL_COND_V_MSG(def < 0, -1, "no unit is called " + name);
	std::string why;
	const int id = in->sim.CreateUnit(def, int(team), at.x, at.y, heading(degrees), &why);
	ERR_FAIL_COND_V_MSG(id < 0, -1, why.c_str());
	return id;
}
void CommandBattle::remove_unit(int64_t unit) {
	READY_VOID;
	in->sim.KillUnit(int(unit));
}

bool CommandBattle::order(const PackedInt32Array &units, int id, std::initializer_list<float> with, bool queue) {
	READY(false);
	bool all = true;
	for (const int32_t unit : units) {
		barsim::Command c;
		c.id = id;
		c.options = queue ? barsim::OPT_SHIFT : 0;
		for (const float x : with) {
			c.PushParam(x);
		}
		all = in->sim.GiveOrder(unit, c) && all;
	}
	return all;
}
#define AT(v) { v.x, float(get_height(v)), v.y }
// Many units keep their places by each other, closer together if they are far apart.
bool CommandBattle::go(const PackedInt32Array &units, int id, const Vector2 &to, bool queue) {
	READY(false);
	Vector2 middle;
	int64_t here = 0;
	for (const int32_t unit : units) {
		if (const barsim::Unit *u = in->sim.GetUnit(unit)) {
			middle += Vector2(u->pos.x, u->pos.z);
			here++;
		}
	}
	middle /= double(MAX(here, int64_t(1)));
	double far = 0;
	for (const int32_t unit : units) {
		if (const barsim::Unit *u = in->sim.GetUnit(unit)) {
			far = MAX(far, double(middle.distance_to(Vector2(u->pos.x, u->pos.z))));
		}
	}
	const double closer = MIN(1.0, 40.0 * Math::sqrt(double(here)) / MAX(far, 1.0));
	bool all = here > 0;
	for (const int32_t unit : units) {
		const barsim::Unit *u = in->sim.GetUnit(unit);
		if (u == nullptr) {
			continue;
		}
		const Vector2 place = here == 1 ? to : to + (Vector2(u->pos.x, u->pos.z) - middle) * closer;
		const Vector2 at = place.clamp(Vector2(), Vector2(in->sim.GetMap().MaxX(), in->sim.GetMap().MaxZ()));
		PackedInt32Array one;
		one.push_back(unit);
		all = order(one, id, AT(at), queue) && all;
	}
	return all;
}
bool CommandBattle::move(const PackedInt32Array &units, const Vector2 &to, bool queue) { return go(units, barsim::CMD_MOVE, to, queue); }
bool CommandBattle::fight(const PackedInt32Array &units, const Vector2 &to, bool queue) { return go(units, barsim::CMD_FIGHT, to, queue); }
bool CommandBattle::patrol(const PackedInt32Array &units, const Vector2 &to, bool queue) { return go(units, barsim::CMD_PATROL, to, queue); }
bool CommandBattle::attack(const PackedInt32Array &units, int64_t target, bool queue) { return order(units, barsim::CMD_ATTACK, { float(target) }, queue); }
bool CommandBattle::guard(const PackedInt32Array &units, int64_t who, bool queue) { return order(units, barsim::CMD_GUARD, { float(who) }, queue); }
bool CommandBattle::repair(const PackedInt32Array &units, int64_t who, bool queue) { return order(units, barsim::CMD_REPAIR, { float(who) }, queue); }
bool CommandBattle::stop(const PackedInt32Array &units) { return order(units, barsim::CMD_STOP, {}, false); }
bool CommandBattle::build(const PackedInt32Array &units, const String &name, const Vector2 &at, int64_t facing, bool queue) {
	READY(false);
	const int def = in->unit(name);
	ERR_FAIL_COND_V_MSG(def < 0, false, "no unit is called " + name);
	return order(units, -def, { at.x, float(get_height(at)), at.y, float(facing) }, queue);
}
bool CommandBattle::make(int64_t factory, const String &name, int64_t count) {
	READY(false);
	const int def = in->unit(name);
	ERR_FAIL_COND_V_MSG(def < 0, false, "no unit is called " + name);
	for (int64_t i = 0; i < count; i++) {
		if (!in->sim.GiveOrder(int(factory), barsim::Command::Produce(def))) {
			return false;
		}
	}
	return true;
}
bool CommandBattle::give_order(int64_t unit, int64_t id, const PackedFloat32Array &with, int64_t options) {
	READY(false);
	barsim::Command c;
	c.id = int(id);
	c.options = uint8_t(options);
	for (const float x : with) {
		ERR_FAIL_COND_V_MSG(!c.PushParam(x), false, "an order takes at most 12 numbers");
	}
	return in->sim.GiveOrder(int(unit), c);
}

void CommandBattle::step(int64_t frames) {
	READY_VOID;
	for (int64_t i = 0; i < frames; i++) {
		in->sim.Step();
	}
}
PackedInt64Array CommandBattle::step_hashes(int64_t frames) {
	READY(PackedInt64Array());
	PackedInt64Array hashes;
	ERR_FAIL_COND_V_MSG(frames < 0, hashes, "frames must be nonnegative");
	if (frames == 0) {
		return hashes;
	}
	ERR_FAIL_COND_V_MSG(hashes.resize(frames) != OK, hashes, "cannot allocate the frame hashes");
	int64_t *out = hashes.ptrw();
	for (int64_t i = 0; i < frames; ++i) {
		in->sim.Step();
		out[i] = int64_t(in->sim.StateHash());
	}
	return hashes;
}
int64_t CommandBattle::get_frame() const {
	READY(-1);
	return in->sim.Frame();
}
int64_t CommandBattle::get_hash() const {
	READY(0);
	return int64_t(in->sim.StateHash());
}
double CommandBattle::get_height(const Vector2 &at) const {
	READY(0);
	return in->sim.GetMap().HeightReal(at.x, at.y);
}
PackedInt32Array CommandBattle::get_units() const {
	PackedInt32Array out;
	READY(out);
	for (const int id : in->sim.ActiveUnits()) {
		out.push_back(id);
	}
	return out;
}
Dictionary CommandBattle::get_unit(int64_t unit, int64_t side) const {
	Dictionary out;
	READY(out);
	barsim::ViewUnit v;
	if (in->sim.GetUnit(int(unit)) == nullptr || !barsim::ViewOfUnit(in->sim, int(unit), int(side), v)) {
		return out;
	}
	out["name"] = String(in->name(v.def));
	out["team"] = v.team;
	out["at"] = Vector3(v.x, v.y, v.z);
	out["degrees"] = v.heading * (360.0 / 65536.0);
	out["aim"] = v.aim * (360.0 / 65536.0);
	out["health"] = v.health / 65535.0;
	out["built"] = v.build / 65535.0;
	out["moving"] = (v.flags & barsim::VIEW_MOVING) != 0;
	out["firing"] = (v.flags & barsim::VIEW_FIRING) != 0;
	return out;
}
Dictionary CommandBattle::get_team(int64_t team) const {
	Dictionary out;
	READY(out);
	const barsim::Team *t = in->sim.GetTeam(int(team));
	ERR_FAIL_NULL_V_MSG(t, out, "no such team");
	out["metal"] = t->res.metal;
	out["energy"] = t->res.energy;
	out["metal_income"] = t->resPrevIncome.metal;
	out["energy_income"] = t->resPrevIncome.energy;
	out["side"] = in->sim.AllyTeamOf(int(team));
	return out;
}
// All that a side sees, as plain numbers: a row of 12 for a unit, of 11 for a shot.
Dictionary CommandBattle::get_view(int64_t side) const {
	Dictionary out;
	READY(out);
	PackedFloat32Array units, shots;
	for (const int id : in->sim.ActiveUnits()) {
		barsim::ViewUnit v;
		if (!barsim::ViewOfUnit(in->sim, id, int(side), v)) {
			continue;
		}
		const float row[12] = { float(id), float(v.def), float(v.team), v.x, v.y, v.z, float(v.heading * (360.0 / 65536.0)), float(v.aim * (360.0 / 65536.0)), v.health / 65535.0f, v.build / 65535.0f, v.upx, v.upz };
		const int64_t at = units.size();
		units.resize(at + 12);
		std::copy(row, row + 12, units.ptrw() + at);
	}
	std::vector<barsim::ViewProjectile> all;
	barsim::ViewProjectiles(in->sim, int(side), all);
	for (const barsim::ViewProjectile &p : all) {
		const float row[11] = { float(p.id), float(p.weapon), float(p.team), float(p.beam), p.x, p.y, p.z, p.beam ? p.tx : p.vx, p.beam ? p.ty : p.vy, p.beam ? p.tz : p.vz, p.gravity };
		const int64_t at = shots.size();
		shots.resize(at + 11);
		std::copy(row, row + 11, shots.ptrw() + at);
	}
	out["units"] = units;
	out["shots"] = shots;
	return out;
}
Array CommandBattle::take_events() {
	Array out;
	READY(out);
	for (const barsim::Sim::UnitEvent &e : in->sim.TakeUnitEvents()) {
		Dictionary d;
		d["what"] = String(e.type == barsim::Sim::UnitEvent::Created ? "created" : e.type == barsim::Sim::UnitEvent::Finished ? "finished" : "destroyed");
		d["unit"] = e.id;
		d["name"] = String(in->name(e.defId));
		d["team"] = e.team;
		d["at"] = three(e.pos);
		d["by"] = e.type == barsim::Sim::UnitEvent::Destroyed ? e.attacker : e.builder;
		out.push_back(d);
	}
	for (const barsim::CombatEvent &e : in->sim.TakeCombatEvents()) {
		const char *what = nullptr;
		switch (e.type) {
			case barsim::CombatEvent::Explosion: what = "explosion"; break;
			case barsim::CombatEvent::WeaponFired: what = "fired"; break;
			case barsim::CombatEvent::BeamFired: what = "beam"; break;
			case barsim::CombatEvent::UnitDamaged: what = "hurt"; break;
			case barsim::CombatEvent::ShieldHit: what = "shield"; break;
			default: continue;
		}
		Dictionary d;
		d["what"] = String(what);
		d["unit"] = e.a;
		d["weapon"] = in->weapon(e.weaponDef);
		d["amount"] = e.f;
		d["at"] = three(e.pos);
		if (e.type == barsim::CombatEvent::UnitDamaged) {
			d["by"] = e.b;
		} else if (e.type == barsim::CombatEvent::WeaponFired || e.type == barsim::CombatEvent::BeamFired) {
			d["to"] = three(e.target);
		}
		out.push_back(d);
	}
	return out;
}

void CommandBattle::_bind_methods() {
	ClassDB::bind_method(D_METHOD("start", "battle"), &CommandBattle::start);
	ClassDB::bind_method(D_METHOD("add_team", "team", "side", "metal", "energy"), &CommandBattle::add_team, DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("add_unit", "name", "team", "at", "degrees"), &CommandBattle::add_unit, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("remove_unit", "unit"), &CommandBattle::remove_unit);
	ClassDB::bind_method(D_METHOD("move", "units", "to", "queue"), &CommandBattle::move, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("fight", "units", "to", "queue"), &CommandBattle::fight, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("patrol", "units", "to", "queue"), &CommandBattle::patrol, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("attack", "units", "target", "queue"), &CommandBattle::attack, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("guard", "units", "who", "queue"), &CommandBattle::guard, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("repair", "units", "who", "queue"), &CommandBattle::repair, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("build", "units", "name", "at", "facing", "queue"), &CommandBattle::build, DEFVAL(0), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("make", "factory", "name", "count"), &CommandBattle::make, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("stop", "units"), &CommandBattle::stop);
	ClassDB::bind_method(D_METHOD("give_order", "unit", "id", "with", "options"), &CommandBattle::give_order, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("step", "frames"), &CommandBattle::step, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("step_hashes", "frames"), &CommandBattle::step_hashes);
	ClassDB::bind_method(D_METHOD("get_frame"), &CommandBattle::get_frame);
	ClassDB::bind_method(D_METHOD("get_hash"), &CommandBattle::get_hash);
	ClassDB::bind_method(D_METHOD("get_height", "at"), &CommandBattle::get_height);
	ClassDB::bind_method(D_METHOD("get_units"), &CommandBattle::get_units);
	ClassDB::bind_method(D_METHOD("get_unit", "unit", "side"), &CommandBattle::get_unit, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("get_team", "team"), &CommandBattle::get_team);
	ClassDB::bind_method(D_METHOD("get_view", "side"), &CommandBattle::get_view, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("take_events"), &CommandBattle::take_events);
}
