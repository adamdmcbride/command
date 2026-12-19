// Command native simulation core (GPL v2 or later). See view.h.
#include "commandsim/view.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "commandsim/sim.h"

namespace commandsim {

namespace {

uint16_t Fraction(float v, float of) {
	if (!(of > 0.0f)) return 0;
	return uint16_t(Clamp(v / of, 0.0f, 1.0f) * 65535.0f + 0.5f);
}

// Everything but where it is.
bool SameLook(const ViewUnit& a, const ViewUnit& b) {
	constexpr uint16_t noted = uint16_t(~(VIEW_MOVING | VIEW_ON_GROUND));
	return a.def == b.def && a.team == b.team && a.sight == b.sight && (a.flags & noted) == (b.flags & noted) && a.health == b.health && a.build == b.build;
}

bool SamePlace(const ViewUnit& a, const ViewUnit& b) {
	return a.x == b.x && a.y == b.y && a.z == b.z && a.vx == b.vx && a.vy == b.vy && a.vz == b.vz && a.heading == b.heading && a.aim == b.aim && a.upx == b.upx && a.upz == b.upz
	    && a.flags == b.flags;
}

}  // namespace

bool ViewOfUnit(const Sim& sim, int unitId, int allyTeam, ViewUnit& out) {
	const Unit* u = sim.GetUnit(unitId);
	if (u == nullptr) return false;
	out = ViewUnit();
	out.id = unitId;
	const bool fog = allyTeam >= 0 && sim.LosEnabled();
	Sim::UnitVisibility vis;
	if (fog && !sim.GetUnitVisibility(unitId, allyTeam, vis)) return false;
	if (fog && !vis.inLos) {
		// a radar contact: where it is thought to be, and what it is if that is
		// known; nothing of its state
		if (!vis.inRadar) return false;
		out.sight = vis.typed ? VIEW_RADAR_TYPED : VIEW_RADAR;
		out.def = vis.typed ? u->def->id : -1;
		out.team = int16_t(u->team);
		out.x = vis.pos.x; out.y = vis.pos.y; out.z = vis.pos.z;
		return true;
	}
	out.sight = VIEW_LOS;
	out.def = u->def->id;
	out.team = int16_t(u->team);
	out.x = u->pos.x; out.y = u->pos.y; out.z = u->pos.z;
	out.vx = u->speed.x; out.vy = u->speed.y; out.vz = u->speed.z;
	out.heading = u->heading;
	out.upx = u->updir.x; out.upz = u->updir.z;
	out.health = Fraction(u->health, u->maxHealth);
	out.build = u->beingBuilt ? Fraction(u->buildProgress, 1.0f) : uint16_t(0xffff);
	uint16_t flags = 0;
	if (u->beingBuilt) flags |= VIEW_BEING_BUILT;
	if (u->isDead) flags |= VIEW_DEAD;
	if (u->stunned) flags |= VIEW_STUNNED;
	if (u->cs.neutral) flags |= VIEW_NEUTRAL;
	if (fog && vis.cloaked) flags |= VIEW_CLOAKED;
	if (u->activated) flags |= VIEW_ACTIVATED;
	if (u->moving) flags |= VIEW_MOVING;
	if (u->onGround) flags |= VIEW_ON_GROUND;
	if (u->tr.transporterId >= 0) flags |= VIEW_CARRIED;
	if (u->crashing) flags |= VIEW_CRASHING;
	if (allyTeam < 0 || u->allyTeam == allyTeam) flags |= VIEW_OWN;
	if (!u->weapons.empty()) {
		const Weapon& w = u->weapons[0];
		if (w.HaveTarget()) {
			flags |= VIEW_FIRING;
			out.aim = HeadingFromVector(w.wantedDir.x, w.wantedDir.z);
		} else out.aim = u->heading;
	}
	out.flags = flags;
	return true;
}

void ViewProjectiles(const Sim& sim, int allyTeam, std::vector<ViewProjectile>& out) {
	const bool fog = allyTeam >= 0 && sim.LosEnabled();
	for (const Projectile& p : sim.Projectiles()) {
		if (p.deleteMe) continue;
		if (fog && p.allyTeam != allyTeam && !sim.IsPosInLos(p.pos, allyTeam) && !sim.IsPosInAirLos(p.pos, allyTeam)) continue;
		ViewProjectile v;
		v.id = p.id;
		v.weapon = p.weapon ? p.weaponDef : -1;
		v.team = int16_t(p.teamId);
		v.beam = p.hitscan ? 1 : 0;
		v.x = p.pos.x; v.y = p.pos.y; v.z = p.pos.z;
		v.vx = p.speed.x; v.vy = p.speed.y; v.vz = p.speed.z;
		if (p.hitscan) {
			v.x = p.startPos.x; v.y = p.startPos.y; v.z = p.startPos.z;
			v.tx = p.targetPos.x; v.ty = p.targetPos.y; v.tz = p.targetPos.z;
		}
		v.gravity = p.myGravity;
		out.push_back(v);
	}
}

void ViewBuilder::Build(const Sim& sim, ViewFrame& out) {
	out.Clear();
	out.frame = sim.Frame();
	++serial_;
	next_.clear();
	const float near2 = focus_.nearRange * focus_.nearRange, far2 = focus_.farRange * focus_.farRange;
	ViewUnit now;
	for (const int id : sim.ActiveUnits()) {
		if (!ViewOfUnit(sim, id, allyTeam_, now)) continue;
		++out.seen;
		next_.push_back(id);
		if (size_t(id) >= last_.size()) last_.resize(size_t(id) + 1);
		Seen& seen = last_[size_t(id)];
		const float dx = now.x - focus_.x, dz = now.z - focus_.z, d2 = dx * dx + dz * dz;
		now.tier = d2 <= near2 ? 0 : d2 <= far2 ? 1 : 2;
		const bool known = seen.serial == serial_ - 1 && seen.serial != 0;
		const bool look = !known || !SameLook(seen.row, now);
		const bool due = now.tier == 0 || (out.frame + id) % (now.tier == 1 ? focus_.midEvery : focus_.farEvery) == 0;
		seen.serial = serial_;
		if (!look && (!due || SamePlace(seen.row, now))) continue;
		seen.row = now;
		out.units.push_back(now);
		out.look.push_back(look ? 1 : 0);
	}
	for (const int32_t id : shown_) {
		if (last_[size_t(id)].serial != serial_) out.gone.push_back(id);
	}
	shown_.swap(next_);
	ViewProjectiles(sim, allyTeam_, out.projectiles);
}

void ViewPublisher::Publish(const Sim& sim) {
	ViewFrame& back = frames_[back_];
	if (!fresh_.load(std::memory_order_acquire)) {
		builder.Build(sim, back);
	} else {
		// the frame before was never taken: what it said and this one does not
		// say anew goes along
		builder.Build(sim, merged_);
		std::unordered_map<int32_t, size_t> at;
		for (size_t i = 0; i < merged_.units.size(); ++i) at[merged_.units[i].id] = i;
		std::vector<int32_t> gone = merged_.gone;
		std::sort(gone.begin(), gone.end());
		const auto isGone = [&gone](int32_t id) { return std::binary_search(gone.begin(), gone.end(), id); };
		for (size_t i = 0; i < back.units.size(); ++i) {
			const auto it = at.find(back.units[i].id);
			if (it != at.end()) { merged_.look[it->second] |= back.look[i]; continue; }
			if (isGone(back.units[i].id)) continue;
			merged_.units.push_back(back.units[i]);
			merged_.look.push_back(back.look[i]);
		}
		// (a unit that went and came back is new in the later frame)
		for (const int32_t id : back.gone) if (at.find(id) == at.end() && !isGone(id)) merged_.gone.push_back(id);
		std::swap(back, merged_);
	}
	fresh_.store(true, std::memory_order_release);
}

const ViewFrame* ViewPublisher::Take() {
	if (!fresh_.load(std::memory_order_acquire)) return nullptr;
	const ViewFrame* front = &frames_[back_];
	back_ ^= 1;
	fresh_.store(false, std::memory_order_release);
	return front;
}

}  // namespace commandsim
