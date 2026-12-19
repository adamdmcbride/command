// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
#include "barsim_published.h"

#include <algorithm>
#include <cmath>

#if __has_include("barsim/transport.h")
#define BARSIM_HAS_TRANSPORT 1
#endif

namespace barsim_godot {

namespace {

bool same(const barsim::Vec3& a, const barsim::Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

}  // namespace

void MakeUnits(const barsim::Sim& sim, int ally_team, const std::vector<int32_t>& generations, const UnitsView& before, UnitsView& out) {
	const bool los = sim.LosEnabled() && ally_team >= 0;
	out.frame = sim.Frame();
	out.ally_team = ally_team;
	out.serial = before.serial + 1;
	out.los = los;
	out.Clear();
	out.ghosts = before.ghosts;
	for (auto& ghost : out.ghosts) ghost.second.shown = true;
	const std::vector<int> ids = sim.UnitIds();
	std::fill(out.place.begin(), out.place.end(), -1);
	out.same_members = true;
	out.same_sides = true;
	for (const int id : ids) {
		const barsim::Unit& u = *sim.GetUnit(id);
		barsim::Sim::UnitVisibility vis;
		if (los && !sim.GetUnitVisibility(id, ally_team, vis)) continue;
		const bool in_los = !los || vis.inLos;
		if (!in_los && !vis.inRadar) continue;
#ifdef BARSIM_HAS_TRANSPORT
		const int carried = (u.tr.transporterId >= 0 || !u.tr.transported.empty()) ? 1 + int(u.tr.inVoid) : 0;
#else
		const int carried = 0;
#endif
		UnitView& v = out.units.emplace_back();
		v.id = id;
		v.generation = id >= 0 && size_t(id) < generations.size() ? generations[size_t(id)] : 0;
		v.sight = int8_t(in_los ? 1 : (vis.typed ? 3 : 2));
		v.allied = u.allyTeam == ally_team;
		v.team = u.team;
		v.ally_team = u.allyTeam;
		v.def = in_los || vis.typed ? u.def->id : -1;
		if (u.cs.neutral) v.bits |= UnitView::NEUTRAL;
		if (in_los) {
			v.health = u.health;
			v.max_health = u.maxHealth;
			v.build = u.buildProgress;
			v.paralyze = u.paralyzeDamage;
			v.experience = u.cs.experience;
			v.bits = uint8_t(v.bits | (u.beingBuilt ? UnitView::BEING_BUILT : 0) | (u.isDead ? UnitView::DEAD : 0) | (u.stunned ? UnitView::STUNNED : 0) | (u.crashing ? UnitView::CRASHING : 0)
			                 | (los && vis.cloaked ? UnitView::HIDDEN : 0) | (u.activated ? UnitView::ACTIVATED : 0));
			v.pos = u.pos;
			v.velocity = u.speed;
			v.speed = u.mover.currentSpeed;
			v.heading = u.heading;
			v.queue = int(u.queue.size());
			v.self_d = sim.SelfDCountdown(id);
			if (v.self_d > 0) out.self_d.push_back(id);
			v.fire = u.fireState;
			v.move = u.moveState;
			v.more = uint16_t(int(u.mover.progress == barsim::MoveProgress::Active) | (int(sim.GetUnitRepeat(id)) << 1) | (int(!u.queue.empty() && u.queue.front().id == barsim::CMD_WAIT) << 2) | (carried << 3));
			v.air = u.isAir;
			if (u.isAir) {
				v.front = u.frontdir;
				v.right = u.rightdir;
				v.up = u.updir;
				v.landed = u.air.aircraftState == barsim::AircraftState::Landed;
				v.autoland = u.air.autoLand;
			}
		} else {
			v.pos = vis.pos;
		}
		const size_t at = out.units.size() - 1;
		if (size_t(id) >= out.place.size()) out.place.resize(size_t(id) + 64, -1);
		out.place[size_t(id)] = int32_t(at);
		if (at >= before.units.size() || before.units[at].id != id || before.units[at].generation != v.generation) out.same_members = false;
		const UnitView* w = before.Find(id);
		v.known_before = w != nullptr && w->generation == v.generation;
		// (a contact's place is told, its neutrality is not part of how it looks)
		const uint8_t looks = in_los ? 0xff : 0;
		const bool same_look = v.known_before && w->sight == v.sight && w->team == v.team && w->def == v.def && w->health == v.health && w->max_health == v.max_health && w->build == v.build
		                       && w->paralyze == v.paralyze && (w->bits & looks) == (v.bits & looks);
		if (!same_look) {
			out.changed.push_back(id);
			if (v.known_before && in_los && w->sight == v.sight && w->team == v.team && w->def == v.def && w->max_health == v.max_health && w->build == v.build && w->bits == v.bits && w->paralyze == v.paralyze)
				out.hurt.push_back(id);
		}
		const bool contact = !in_los || (los && v.allied && (v.bits & UnitView::HIDDEN));
		if (contact) out.contacts.push_back(int32_t(at));
		if (!v.known_before || w->team != v.team || (w->sight == 1) != in_los || ((w->bits ^ v.bits) & UnitView::DEAD)) out.same_sides = false;
		// (never a carrier's or a carried unit's: those have more in their rows)
		// (and only for the same eyes: a player who lost his commander goes on with the whole map in view, and
		// which units are enemies and what is told of them change with that)
		v.row_kept = before.los == los && before.ally_team == ally_team && v.known_before && w->sight == v.sight && w->team == v.team && w->def == v.def && carried == 0 && w->more >> 3 == 0;
		// (a contact's row has its place and whose it is)
		if (!in_los) v.row_kept = v.row_kept && w->ally_team == v.ally_team && w->bits == v.bits;
		if (!v.row_kept || !in_los) {
			if (v.row_kept && !same(w->pos, v.pos)) v.fields = UnitView::POSITION;
			if (!v.row_kept || v.fields != 0) out.rows.push_back(int32_t(at));
			if (!v.row_kept && in_los) out.same_sides = false;      // (its row is another one)
			continue;
		}
		v.fields = (same(w->pos, v.pos) ? 0u : UnitView::POSITION) | (same(w->velocity, v.velocity) ? 0u : UnitView::VELOCITY) | (w->heading == v.heading ? 0u : UnitView::HEADING)
		           | (w->health == v.health ? 0u : UnitView::HEALTH) | (w->max_health == v.max_health ? 0u : UnitView::MAX_HEALTH) | (w->build == v.build ? 0u : UnitView::BUILD)
		           | (w->speed == v.speed ? 0u : UnitView::SPEED) | (w->paralyze == v.paralyze ? 0u : UnitView::PARALYZE) | (w->bits == v.bits ? 0u : UnitView::BITS)
		           | (w->queue == v.queue ? 0u : UnitView::QUEUE) | (w->more == v.more ? 0u : UnitView::MORE) | (w->self_d == v.self_d ? 0u : UnitView::SELF_D)
		           | (w->fire == v.fire ? 0u : UnitView::FIRE) | (w->move == v.move ? 0u : UnitView::MOVE) | (w->experience == v.experience ? 0u : UnitView::EXPERIENCE)
		           | (w->ally_team == v.ally_team ? 0u : UnitView::ALLY) | ((w->bits ^ v.bits) & UnitView::HIDDEN ? uint32_t(UnitView::CLOAKED) : 0u);
		if (v.air) {
			v.fields |= same(w->front, v.front) && same(w->right, v.right) && same(w->up, v.up) ? 0u : UnitView::AXES;
			v.fields |= w->landed == v.landed && w->autoland == v.autoland && !((w->bits ^ v.bits) & UnitView::CRASHING) ? 0u : UnitView::AIR;
		}
		if (v.fields != 0) out.rows.push_back(int32_t(at));
	}
	out.same_members = out.same_members && out.units.size() == before.units.size();
	out.same_sides = out.same_sides && out.same_members;
	out.same_contacts = out.same_members && out.contacts == before.contacts;
	for (const int32_t at : out.contacts) out.same_contacts = out.same_contacts && out.units[size_t(at)].row_kept;
	if (los) {
		for (const UnitView& v : out.units) {
			if (v.sight != 1 || v.allied) continue;
			const barsim::Unit& u = *sim.GetUnit(v.id);
			if (!u.los.leavesGhost || u.isDead) continue;
			GhostView& ghost = out.ghosts[{v.id, v.generation}];
			ghost.generation = v.generation;
			ghost.def = v.def;
			ghost.team = v.team;
			ghost.pos = u.pos;
			ghost.heading = u.heading;
			ghost.build = u.buildProgress;
			ghost.shown = false;
		}
	}
	for (const UnitView& w : before.units)
		if (out.Find(w.id) == nullptr) out.removed.push_back(w.id);
	std::sort(out.removed.begin(), out.removed.end());
	// a remembered building whose place is in sight and which is not there any more
	for (auto it = out.ghosts.begin(); it != out.ghosts.end();) {
		const int id = it->first.first;
		const barsim::Unit* u = sim.GetUnit(id);
		const bool stands = u != nullptr && !u->isDead && size_t(id) < generations.size() && generations[size_t(id)] == it->first.second;
		if (!stands && (!los || sim.IsPosInLos(it->second.pos, ally_team))) it = out.ghosts.erase(it);
		else ++it;
	}
	out.same_ghosts = out.ghosts == before.ghosts;
}

void CompareUnits(const UnitsView& told, const UnitsView& anew, size_t most, std::vector<std::string>& out) {
	const auto say = [&](int id, const char* what) {
		if (out.size() < most) out.push_back("unit " + std::to_string(id) + " " + what);
	};
	if (told.units.size() != anew.units.size()) say(-1, "another number of units");
	for (const UnitView& v : anew.units) {
		const UnitView* w = told.Find(v.id);
		if (w == nullptr) { say(v.id, "is not told of"); continue; }
		if (w->sight != v.sight || w->def != v.def || w->team != v.team || w->ally_team != v.ally_team || w->generation != v.generation) say(v.id, "what it is");
		if (!same(w->pos, v.pos) || !same(w->velocity, v.velocity) || w->heading != v.heading || w->speed != v.speed) say(v.id, "where it is");
		if (w->health != v.health || w->max_health != v.max_health || w->build != v.build || w->paralyze != v.paralyze || w->experience != v.experience) say(v.id, "how it is");
		if (w->bits != v.bits || w->more != v.more || w->queue != v.queue || w->self_d != v.self_d || w->fire != v.fire || w->move != v.move) say(v.id, "what it does");
		if (v.air && (!same(w->front, v.front) || !same(w->right, v.right) || !same(w->up, v.up) || w->landed != v.landed || w->autoland != v.autoland)) say(v.id, "how it flies");
	}
	for (const UnitView& w : told.units)
		if (anew.Find(w.id) == nullptr) say(w.id, "is gone");
	if (told.contacts != anew.contacts) say(-1, "contacts");
	if (told.self_d != anew.self_d) say(-1, "self-destruct");
}

void MakeFlight(barsim::Sim& sim, int ally_team, FlightView& out) {
	out.frame = sim.Frame();
	out.ally_team = ally_team;
	out.all.clear();
	const bool hide = ally_team >= 0 && sim.LosEnabled();
	const auto known = [&](int unit) {
		barsim::Sim::UnitVisibility vis;
		return sim.GetUnitVisibility(unit, ally_team, vis) && (vis.inLos || vis.inRadar);
	};
	for (const barsim::Projectile& p : sim.Projectiles()) {
		if (p.deleteMe) continue;
		if (hide && p.allyTeam != ally_team && !sim.IsPosInLos(p.pos, ally_team) && !sim.IsPosInLos(p.pos + p.speed, ally_team)
		    && !(p.type == barsim::ProjectileType::BeamLaser && sim.IsPosInLos(p.targetPos, ally_team))) continue;
		FlyingView& v = out.all.emplace_back();
		v.id = p.id;
		v.def = p.weaponDef;
		v.owner = p.ownerId;
		v.type = p.type;
		const barsim::Unit* owner = sim.GetUnit(p.ownerId);
		v.team = owner != nullptr ? owner->team : -1;
		const bool own = !hide || p.allyTeam == ally_team;
		v.owner_shown = own || known(p.ownerId) ? p.ownerId : -1;
		v.age = p.age;
		v.gravity = p.myGravity;
		v.pos = p.pos;
		v.speed = p.speed;
		v.dir = p.dir;
		const float length2 = v.dir.x * v.dir.x + v.dir.y * v.dir.y + v.dir.z * v.dir.z;
		if (length2 < 0.0001f || length2 > 4.0f) {
			const float s = std::sqrt(p.speed.x * p.speed.x + p.speed.y * p.speed.y + p.speed.z * p.speed.z);
			v.dir = s * s > 0.000001f ? barsim::Vec3(p.speed.x / s, p.speed.y / s, p.speed.z / s) : barsim::Vec3(0.0f, 1.0f, 0.0f);
		}
		v.piece = p.piece;
		v.explode_flags = p.explFlags;
		v.spin_angle = p.spinAngle;
		v.spin = p.spinVec;
		v.weapon_num = p.weaponNum;
		if (p.type == barsim::ProjectileType::Piece) {
			const barsim::CUnitScript* script = sim.UnitScript(p.ownerId);
			v.model_piece = script != nullptr ? script->ScriptToModel(p.piece) : -1;
			continue;
		}
		v.target_shown = own || known(p.targetUnitId) ? p.targetUnitId : -1;
		v.ttl = p.ttl;
		v.start = p.startPos;
		v.target = p.targetPos;
		if (p.type == barsim::ProjectileType::Laser) v.cur_length = p.curLength;
	}
}

void MakeFeatures(const barsim::Sim& sim, bool all, const std::vector<FeatureSeen>& told, FeaturesView& out) {
	out.frame = sim.Frame();
	out.changed.clear();
	out.removed.clear();
	const std::vector<int> ids = sim.FeatureIds();
	out.count = ids.size();
	for (const int id : ids) {
		const barsim::Feature& f = *sim.GetFeature(id);
		const float v[] = {f.pos.x, f.pos.y, f.pos.z, f.cs.frontdir.x, f.cs.frontdir.y, f.cs.frontdir.z, f.cs.rightdir.x, f.cs.rightdir.y, f.cs.rightdir.z,
		                   f.cs.updir.x, f.cs.updir.y, f.cs.updir.z, f.radius, f.height, f.health, f.reclaimLeft, f.resources.metal, f.resources.energy};
		const int i[] = {f.def->id, f.team, f.heading, f.xsize, f.zsize, f.blocking, f.Dying(), f.removeFrame};
		const FeatureSeen* was = size_t(id) < told.size() && told[size_t(id)].told >= 0 ? &told[size_t(id)] : nullptr;
		const bool placed = was == nullptr || !std::equal(std::begin(v), std::begin(v) + 14, was->v) || !std::equal(std::begin(i), std::end(i), was->i);
		if (was != nullptr && !all && !placed) {
			if (std::equal(std::begin(v) + 14, std::end(v), was->v + 14)) continue;
			// its health, what is left of it and what it holds alone are told
			// twice a second: nothing of it is drawn
			if (out.frame - was->told < 15) continue;
		}
		FeatureChange& change = out.changed.emplace_back();
		change.id = id;
		change.placed = placed;
		change.now.told = std::max(out.frame, 0);
		std::copy(std::begin(v), std::end(v), change.now.v);
		std::copy(std::begin(i), std::end(i), change.now.i);
	}
	for (size_t id = 0; id < told.size(); ++id)
		if (told[id].told >= 0 && sim.GetFeature(int(id)) == nullptr) out.removed.push_back(int32_t(id));
}

}  // namespace barsim_godot
