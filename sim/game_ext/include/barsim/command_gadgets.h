// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Stand-ins for the BAR Lua gadgets that change what the engine does in
// construction and production. They are not part of the simulation: a host
// (the scenario runner, the Godot binding) that wants a BAR match installs
// them on its Sim and hands them the unit events it takes from it. One place
// for both hosts, so a client match and a replayed recording get the same
// rules. See sim/README.md ("BAR gadgets that touch construction").
//
//   unit_reclaim_fix            every reclaim step on a feature worth metal or
//                               energy takes (0.05 * reclaimSpeed / 30 + 4.5) /
//                               reclaimTime more off what is left of it
//   unit_mex_upgrade_reclaimer  a finished metal extractor opens its yard (its
//                               four corner squares become walkable)
//   unit_factory_unblocking     a unit a factory starts is off the blocking map
//                               until it is finished (Sim::SetFactoryUnblocking)
//   unit_prevent_lab_hax2       AllowUnitCreation: a builder or factory that is
//                               dead starts nothing, and the order is dropped
//   unit_refund_on_lab_reclaimed  a factory reclaimed by its own side while it
//                               builds: the metal spent on the unit on its pad
//                               (metal cost times build progress) goes to the team
//   gfx_reclaim_fx              scatters shards where a feature worth something
//                               is destroyed above the ground (reclaimed, or a
//                               tree run over) and where a unit dies without an
//                               attacker: three math.random calls per shard,
//                               at least 15 shards per feature, 1 + cost / 250
//                               per unit. Only the draws are stood in for.
//   pve_supply_drops            ("supply drops", loaded in every match) asks
//                               math.random(0, SpawnChance) once on every frame
//                               divisible by 30 after frame 2, whether or not
//                               loot boxes are switched on: one draw from the
//                               synced stream. Nothing else of it is stood in
//                               for (with loot boxes off it does nothing else).
//
// Combat (InstallCombat, CombatGameFrame; they keep state, so one BarGadgets
// per Sim):
//   unit_collision_damage_behavior  UnitPreDamaged: a weapon whose impulse
//                               factor is under 0.15 (nearly all of BAR's)
//                               pushes nothing; any other is capped at 5.5
//                               times the unit's mass and dropped under 0.01
//                               times it; damage from being thrown into the
//                               ground or a unit is multiplied by 14 * health
//                               / mass when the unit was falling steeply, and
//                               a unit that would die of it is destroyed on
//                               the next frame instead. Not stood in for: its
//                               speed cap on units an explosion launched.
//   unit_death_animations       a unit of the fifteen definitions with a death
//                               animation stops blocking when it dies, is
//                               given STOP and is held still (MoveCtrl) until
//                               it is deleted
//   unit_dynamic_collision_volume  ten "pop-up" definitions (solar collectors,
//                               labs, ...) have one hit volume while open and
//                               another while their script has set ARMORED,
//                               looked at every 15th frame (the table is
//                               game_ext/src/command_collision_volumes.inc). Not stood
//                               in for: per-piece volumes, aircraft, features.
//   gfx_tree_feller             FeaturePreDamaged: no feature takes impulse; a
//                               tree that takes at least its health in damage
//                               falls (Sim::FellTree) instead of being
//                               destroyed, and a falling tree takes no more.
//                               Not stood in for: burning (a tree felled by a
//                               weapon burns, which draws from the synced
//                               stream, sets off small explosions and delays
//                               its removal).
//   map_explosion_deformation_fix  no unit keeps the ground under it from
//                               changing (UnitCreated: SetUnitBlocking with
//                               blockHeightChanges = false), so craters form
//                               under structures as anywhere
//   gfx_reclaim_fx              also FeatureDamaged: shards for a feature that
//                               survives more than 4 damage, at most once in
//                               15 frames (three draws per shard)
//   fx_reclaim_shards           AllowFeatureBuildStep: three draws from the
//                               synced stream for every build step on a
//                               wreck (a shard effect's place and kind)
//   mo_preventcombomb           UnitPreDamaged: one draw for every unit a
//                               commander's blast reaches; a commander in
//                               another's blast loses a third of its health
//                               at most
//   unit_tombstones             UnitDestroyed: a commander leaves a gravestone
//                               feature (armstone / corstone / legstone) 40
//                               elmos north of it; three draws for its tilt
//   unit_prevent_nanoframe_blocking_hax  a unit a builder starts lets
//                               projectiles through and is neutral until it
//                               is 5 % built (no weapon picks it, and BAR
//                               refuses ATTACK orders on it:
//                               NanoframeUntargetable())
#pragma once

#include <map>
#include <set>
#include <string_view>
#include <vector>

#include "barsim/sim.h"

namespace barsim {

class BarGadgets {
public:
	// Switches one stand-in on by its gadget's name. False for a name not known.
	bool Enable(std::string_view name);
	// All off, and what was noted about the match forgotten.
	void Clear();
	// Forgets what was noted about the match (for a new Sim); the choice stays.
	void ResetMatch() { createdBuilder_.clear(); }
	bool Enabled(std::string_view name) const;
	// True while the Sim's listener runs BAR's own gadget of that file name
	// (Sim::Listener::RunsGadget): every stand-in asks this each time it would
	// act and does nothing then. One switch per gadget, driven by whether the
	// real gadget is loaded, so a host need not take the names out itself.
	static bool RealGadgetRuns(const Sim& sim, std::string_view name);
	// UPSTREAM-SYNC: the file name BAR gave this gadget later ("" if none):
	// fx_reclaim_shards is gfx_reclaim_shards, mo_preventcombomb is game_preventcombomb
	static std::string_view RenamedTo(std::string_view name);
	// True when Install() would set a callin.
	bool HasCallins() const { return reclaimFix_ || labHax_ || reclaimFx_ || reclaimShards_ || tombstones_ || deathAnimations_; }
	// Sets the sim's factory unblocking and adds the stand-ins' callins to
	// `callins`; the host passes those to Sim::SetConstructionCallins (it may
	// have callins of its own in the same record). `sim` must outlive them.
	void Install(Sim& sim, Sim::ConstructionCallins& callins) const;
	// For every event the host takes from Sim::TakeUnitEvents, in order.
	void OnUnitEvent(Sim& sim, const Sim::UnitEvent& ev);
	// gadget:GameFrame(n), before the sim simulates frame n (Sim::Step or
	// Sim::AdvanceIdleUnitDraws for that frame).
	void GameFrame(Sim& sim, int frame) const;
	// The combat stand-ins' callins (the host passes them to
	// Sim::SetCombatCallins) and their gadget:GameFrame, called where
	// GameFrame is. Both `sim` and this object must outlive the callins.
	void InstallCombat(Sim& sim, Sim::CombatCallins& callins);
	bool HasCombatCallins() const { return collisionDamage_ || treeFeller_ || reclaimFx_ || comBomb_; }
	void CombatGameFrame(Sim& sim, int frame);
	// unit_prevent_nanoframe_blocking_hax, AllowCommand: an ATTACK order on
	// this unit is refused
	bool NanoframeUntargetable(int unitId) const {
		for (const auto& n : newNanoFrames_) if (n.first == unitId) return true;
		return false;
	}

private:
	bool reclaimFix_ = false;
	bool mexYard_ = false;
	bool factoryUnblocking_ = false;
	bool labRefund_ = false;
	bool labHax_ = false;
	bool supplyDrops_ = false;
	bool reclaimFx_ = false;
	std::map<int, int> createdBuilder_;   // unit id -> the unit that started it
	bool collisionDamage_ = false;
	bool deathAnimations_ = false;
	bool dynamicVolumes_ = false;
	bool treeFeller_ = false;
	bool deformationFix_ = false;
	std::vector<int> fallingKillQueue_;         // unit_collision_damage_behavior
	std::set<int> dyingUnits_;                  // unit_death_animations
	std::map<int, int> popupUnits_;             // unit_dynamic_collision_volume: unit id -> state (-1, 0 off, 1 on)
	std::map<int, int> damagedFeatures_;        // gfx_reclaim_fx: feature id -> frame it last got shards
	bool reclaimShards_ = false;                // fx_reclaim_shards
	mutable std::set<int> wreckFeatureDefs_;    //   feature definitions made from units
	bool tombstones_ = false;                   // unit_tombstones
	bool comBomb_ = false;                      // mo_preventcombomb
	bool nanoframeHax_ = false;                 // unit_prevent_nanoframe_blocking_hax
	std::vector<std::pair<int, bool>> newNanoFrames_;   //   unit id, the neutral state to give back
};

}  // namespace barsim
