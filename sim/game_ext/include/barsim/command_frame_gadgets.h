// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Stand-ins for BAR's Lua gadgets that act inside a simulated frame, at the
// moment Recoil calls them (Sim::GameHooks). A host that wants a BAR match
// without those gadgets in Lua enables them by the gadget's file name and
// installs the object with Sim::SetGameHooks. One object per Sim: it keeps
// the gadgets' state, which is part of the state hash.
//
//   map_geofix            (layer -1) in the first frame's GameFrame every
//                         geothermal feature is put on the ground with
//                         Spring.SetFeaturePosition, then the gadget removes
//                         itself. Only needed where the vents were made 5
//                         elmos up as Recoil makes them (the runner's exact
//                         profile with a replayed match start)
//   unit_preaim           UnitCreated: every weapon of a unit that does not
//                         fly may pick a target a little outside its range:
//                         autoTargetRangeBoost = max(20, range * 0.10,
//                         customParams.preaim_range - range), unless the
//                         weapon's customParams.exclude_preaim is set
//   unit_continuous_aim   UnitCreated: the listed definitions call AimWeapon
//                         more often than every 15 frames (reaimTime); for
//                         five "spam" definitions the time grows by one for
//                         every 100 built by the team
//   unit_dgun_behaviour   makes the engine's fireball the D-gun (below)
//   unit_stockpile_limit  a stockpiler queues up to its limit by itself and
//                         tops the queue up after each missile; a player's
//                         STOCKPILE order moves the wanted number. With it,
//                         unit_stockpile_script: COB SetStockpile(count) on
//                         every change
//
// The weapon gadgets and the geo fix are switched on by the host only when
// Lua does not run them; the D-gun and stockpile stand-ins ask the listener
// each time (Sim::Listener::RunsGadget) and step aside while it runs them.
#pragma once

#include <map>
#include <string_view>
#include <utility>

#include "barsim/sim.h"

namespace barsim {

class BarFrameGadgets final : public Sim::GameHooks {
public:
	// Switches one stand-in on by its gadget's name. False for a name not known.
	bool Enable(std::string_view name);
	bool Enabled(std::string_view name) const;
	// All off; what was noted about the match stays.
	void Clear() { geoFix_ = preaim_ = continuousAim_ = dgun_ = stockpile_ = false; }
	// Forgets what was noted about the match (for a new Sim); the choice stays.
	void ResetMatch() { spamCount_.clear(); dgunRows_.clear(); stockpileTarget_.clear(); }
	// Whether any stand-in is on (a host installs the object only then).
	bool Any() const { return geoFix_ || preaim_ || continuousAim_ || dgun_ || stockpile_; }

	void GameFrameFirst(Sim& sim) override;
	void GameFrame(Sim& sim) override;
	void GameFramePost(Sim& sim) override;
	void UnitWeaponsLoaded(Sim& sim, Unit& u) override;
	void UnitCreated(Sim& sim, Unit& u) override;
	void UnitDeleted(Sim& sim, int unitId) override;
	bool AllowCommand(Sim& sim, Unit& u, const Command& cmd) override;
	void StockpileChanged(Sim& sim, Unit& u, int newCount) override;
	void ProjectileCreated(Sim& sim, const Projectile& p) override;
	void ProjectileDestroyed(Sim& sim, int projectileId) override;
	void UnitPreDamaged(Sim& sim, const Unit& u, const Unit* attacker, int weaponDefId, int projectileId, float* damage) override;
	void HashProjectileState(StateSink& sink) const override;
	void HashInterceptState(StateSink& sink) const override;

private:
	bool DgunActive(const Sim& sim) const;
	bool StockpileActive(const Sim& sim) const;
	void StockpileUpdate(Sim& sim, Unit& u);

	bool geoFix_ = false;           // until the first GameFrame
	bool preaim_ = false;
	bool continuousAim_ = false;
	bool dgun_ = false;
	bool stockpile_ = false;
	// unit_continuous_aim: (unit definition, team) -> (count, reaim time)
	std::map<std::pair<int, int>, std::pair<int, int>> spamCount_;
	// unit_dgun_behaviour: by projectile id
	struct DgunRow { int ownerId = -1; int weaponDefIndex = -1; float timeout = 0.0f; bool flying = true; };
	std::map<int, DgunRow> dgunRows_;
	// unit_stockpile_limit: unit id -> the number it wants
	std::map<int, int> stockpileTarget_;
};

}  // namespace barsim
