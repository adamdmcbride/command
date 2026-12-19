// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Whom the weapons aim at, by several threads. In every frame a fifteenth of the
// units have their slow update, and what takes the time in it is each weapon's
// search for a target (CWeapon::SlowUpdate from its UpdateWeaponVectors on:
// WeaponSlowUpdateTarget). That half only looks at the world and writes to its own
// unit's weapons, so it may as well wait until the slice is through, as long as
// nothing it looks at has changed by then. What does change in between is rare:
// whatever is about to calls SettleTargeting() first, and those that wait have
// their turn before it does. So everyone sees what Recoil, which goes through the
// units one by one, would have shown them.
//
// A build with BARSIM_CHECK_CACHES does both, each in its place, and stops where
// the two differ.
#include "barsim/sim.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace barsim {

// Has nobody (a host, Lua) a say in what a weapon aims at? That takes one thread.
bool Sim::WeaponsMayBeAsked(int weaponDefId) const {
	if (hostCombatCallins_.allowWeaponTarget || hostCombatCallins_.allowWeaponTargetCheck) return false;
	return listener_ == nullptr || !listener_->WatchesWeaponTargets(weaponDefId);
}

Sim::Wait Sim::WeaponsCanWait(const Unit& u) const {
	bool asked = false;
	for (const Weapon& w : u.weapons) {
		if (w.def < 0) continue;
		if (w.type == WeaponType::Shield) return Wait::No;
		if (!w.DrawsOnSlowUpdate()) continue;
		if (w.hasTargetWeight || defs_.combat.weaponDefs[size_t(w.def)].interceptor) return Wait::No;
		asked = asked || !WeaponsMayBeAsked(EngineWeaponDefId(w.def));
	}
	if (!asked) return Wait::Yes;
	return (hostCombatCallins_.allowWeaponTarget || hostCombatCallins_.allowWeaponTargetCheck) ? Wait::No : Wait::IfNotAsked;
}

void Sim::PrepareTargetingRun() {
	// what several of them may want of one unit and is worked out when first wanted
	workers_.Run(active_.size(), 512, 2048, [this](int, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) {
			const Unit& u = units_[size_t(active_[i])];
			if (u.rayReach < 0.0f) RayMissesUnit(u, Vec3(), Vec3(), 0.0f, 0.0f);
			if (!u.rayTree) continue;
			CUnitScript* script = scripts_.GetScript(u.id);
			if (script == nullptr || script->localModel.pieces.empty()) continue;
			EnsurePieceVolumes(u, script->localModel);
			for (int n = 0; n < int(script->localModel.pieces.size()); ++n) script->localModel.GetModelSpaceMatrix(n);
		}
	});
	ActiveAllyTeams();
	if (rayBlockers_.size() < units_.size()) rayBlockers_.resize(units_.size(), -1);
}

// (all bits: every weapon, also past the 64th)
void Sim::RunWeapons(Unit& u, uint64_t weapons) {
	for (size_t i = 0; i < u.weapons.size(); ++i) {
		Weapon& w = u.weapons[i];
		if ((weapons >> std::min<size_t>(i, 63) & 1) != 0 && w.DrawsOnSlowUpdate() && w.def >= 0) WeaponSlowUpdateTarget(u, w);
	}
}

void Sim::LetWeaponsWait(Unit& u, uint64_t weapons) {
	waitingWeapons_.push_back({u.id, weapons});
#ifdef BARSIM_CHECK_CACHES
	std::vector<Weapon> before = u.weapons;
	RunWeapons(u, weapons);
	waitingTruth_.push_back(u.weapons);
	u.weapons = std::move(before);
#endif
}

void Sim::RunWaitingWeapons() {
	// (nothing below calls SettleTargeting)
	std::vector<WaitingWeapons>& ids = runningWeapons_;
	ids.swap(waitingWeapons_);
	waitingWeapons_.clear();

	const auto run = [&](int, size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) {
			Unit& u = units_[size_t(ids[i].unitId)];
			RunWeapons(u, ids[i].weapons);
		}
	};

	if (ids.size() >= 8 && workers_.Shares()) {
		PrepareTargetingRun();
		weaponsRunning_ = true;
		workers_.Run(ids.size(), 2, 8, run);
		weaponsRunning_ = false;
	} else {
		run(0, 0, ids.size());
	}

#ifdef BARSIM_CHECK_CACHES
	const auto same = [](const Vec3& a, const Vec3& b) { return std::memcmp(&a, &b, sizeof(Vec3)) == 0; };
	for (size_t i = 0; i < ids.size(); ++i) {
		const Unit& u = units_[size_t(ids[i].unitId)];
		for (size_t n = 0; n < u.weapons.size(); ++n) {
			if ((ids[i].weapons >> std::min<size_t>(n, 63) & 1) == 0) continue;
			const Weapon& a = u.weapons[n];
			const Weapon& b = waitingTruth_[i][n];
			if (a.currentTarget == b.currentTarget && same(a.currentTargetPos, b.currentTargetPos) && same(a.wantedDir, b.wantedDir)
			    && same(a.weaponDir, b.weaponDir) && same(a.aimFromPos, b.aimFromPos) && a.lastTargetRetry == b.lastTargetRetry) continue;
			std::fprintf(stderr, "BARSIM_CHECK_CACHES waiting weapon %d of unit %d (%s), frame %d: target %d, should be %d\n", int(n), u.id,
			             u.def->name.c_str(), frame_, a.currentTarget.unitId, b.currentTarget.unitId);
			std::abort();
		}
	}
	waitingTruth_.clear();
#endif
	ids.clear();
}

}  // namespace barsim
