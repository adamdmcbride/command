// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// NOT RECOIL: stand-ins for two Command gadgets that set weapon state on every
// unit when it is created (their UnitCreated call-in, through
// Spring.SetUnitWeaponState). Every Command match loads both, and without them no
// weapon aims or picks targets when Command's do:
//
//   unit_preaim          every weapon of a unit that does not fly may pick a
//                        target a little outside its range and start aiming:
//                        autoTargetRangeBoost = max(20, range * 0.10,
//                        customParams.preaim_range - range), unless the
//                        weapon's customParams.exclude_preaim is set
//   unit_continuous_aim  the listed unit definitions call AimWeapon more often
//                        than every 15 frames (reaimTime); for five "spam"
//                        definitions the time grows by one for every 100
//                        built by the team
//
// The Lua host's Spring.SetUnitWeaponState does not reach the weapons yet;
// once it does (Sim::SetUnitWeaponState) the real gadgets set the same values
// and these stand-ins can go. Sim::SetBarWeaponGadgets switches them on.
#include "commandsim/sim.h"

#include <algorithm>
#include <string>

namespace commandsim {

namespace {
#include "command_continuous_aim.inc"
}  // namespace

void Sim::ApplyBarWeaponGadgets(Unit& u) {
	if (barPreaim_ && !u.def->canFly) {
		for (Weapon& w : u.weapons) {
			if (w.def < 0) continue;
			const WeaponDef& weaponDef = defs_.combat.weaponDefs[size_t(w.def)];
			if (weaponDef.excludePreaim) continue;
			const float range = weaponDef.range;
			// math.max(20, range * 0.10, (param or 0) - range), in Lua's floats
			const float boost = std::max(20.0f, std::max(range * 0.10f, weaponDef.preaimRange - range));
			// LuaSyncedCtrl::SetUnitWeaponState "autoTargetRangeBoost"
			w.autoTargetRangeBoost = std::max(0.0f, boost);
		}
	}

	if (barContinuousAim_ && !u.weapons.empty()) {
		std::string name = u.def->name;
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		// a definition named <base>_scav gets its base's entry
		std::string base = name;
		if (base.size() > 5 && base.compare(base.size() - 5, 5, "_scav") == 0) base.resize(base.size() - 5);

		int reaimTime = -1;
		for (const auto& row : kBarContinuousAim) {
			if (name == row.name || base == row.name) { reaimTime = row.reaimTime; break; }
		}
		if (reaimTime < 0) return;

		int currentReaimTime = reaimTime;
		bool spam = false;
		for (const char* spamName : kBarContinuousAimSpam) spam = spam || (name == spamName) || (base == spamName);
		if (spam) {
			const std::pair<int, int> key(u.def->id, u.team);
			const auto it = barSpamCount_.find(key);
			if (it == barSpamCount_.end()) {
				barSpamCount_[key] = std::make_pair(1, reaimTime);
			} else {
				const int spamCount = it->second.first + 1;
				it->second.first = spamCount;
				currentReaimTime = it->second.second;
				if ((spamCount % kBarContinuousAimSpamThreshold) == 0 && currentReaimTime < kBarContinuousAimMaxReaimTime)
					it->second.second = currentReaimTime + 1;
			}
		}
		if (currentReaimTime < 15) {
			// LuaSyncedCtrl::SetUnitWeaponState "reaimTime": std::max(1, value)
			for (Weapon& w : u.weapons) w.reaimTime = std::max(1, currentReaimTime);
		}
	}
}

}  // namespace commandsim
