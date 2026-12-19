// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
#include "barsim/command_gadgets.h"

#include <algorithm>
#include <cmath>

namespace barsim {

// UPSTREAM-SYNC: gadget files BAR renamed after test-30013 (2026-08: fx_ to
// gfx_, mo_ to game_). A stand-in answers to both names, and steps aside when
// BAR's gadget runs under either (RealGadgetRuns), so that it never acts
// beside the real one.
std::string_view BarGadgets::RenamedTo(std::string_view name) {
	if (name == "fx_reclaim_shards") return "gfx_reclaim_shards";
	if (name == "mo_preventcombomb") return "game_preventcombomb";
	return {};
}

// the name a stand-in is known by here (the test-30013 file name)
static std::string_view StandInName(std::string_view name) {
	if (name == "gfx_reclaim_shards") return "fx_reclaim_shards";
	if (name == "game_preventcombomb") return "mo_preventcombomb";
	return name;
}

bool BarGadgets::Enable(std::string_view name) {
	name = StandInName(name);
	if (name == "unit_reclaim_fix") reclaimFix_ = true;
	else if (name == "unit_mex_upgrade_reclaimer") mexYard_ = true;
	else if (name == "unit_factory_unblocking") factoryUnblocking_ = true;
	else if (name == "unit_refund_on_lab_reclaimed") labRefund_ = true;
	else if (name == "unit_prevent_lab_hax2") labHax_ = true;
	else if (name == "pve_supply_drops") supplyDrops_ = true;
	else if (name == "gfx_reclaim_fx") reclaimFx_ = true;
	else if (name == "unit_collision_damage_behavior") collisionDamage_ = true;
	else if (name == "unit_death_animations") deathAnimations_ = true;
	else if (name == "unit_dynamic_collision_volume") dynamicVolumes_ = true;
	else if (name == "gfx_tree_feller") treeFeller_ = true;
	else if (name == "map_explosion_deformation_fix") deformationFix_ = true;
	else if (name == "fx_reclaim_shards") reclaimShards_ = true;
	else if (name == "unit_tombstones") tombstones_ = true;
	else if (name == "mo_preventcombomb") comBomb_ = true;
	else if (name == "unit_prevent_nanoframe_blocking_hax") nanoframeHax_ = true;
	else return false;
	return true;
}

bool BarGadgets::Enabled(std::string_view name) const {
	name = StandInName(name);
	if (name == "unit_reclaim_fix") return reclaimFix_;
	if (name == "unit_mex_upgrade_reclaimer") return mexYard_;
	if (name == "unit_factory_unblocking") return factoryUnblocking_;
	if (name == "unit_refund_on_lab_reclaimed") return labRefund_;
	if (name == "unit_prevent_lab_hax2") return labHax_;
	if (name == "pve_supply_drops") return supplyDrops_;
	if (name == "gfx_reclaim_fx") return reclaimFx_;
	if (name == "unit_collision_damage_behavior") return collisionDamage_;
	if (name == "unit_death_animations") return deathAnimations_;
	if (name == "unit_dynamic_collision_volume") return dynamicVolumes_;
	if (name == "gfx_tree_feller") return treeFeller_;
	if (name == "map_explosion_deformation_fix") return deformationFix_;
	if (name == "fx_reclaim_shards") return reclaimShards_;
	if (name == "unit_tombstones") return tombstones_;
	if (name == "mo_preventcombomb") return comBomb_;
	if (name == "unit_prevent_nanoframe_blocking_hax") return nanoframeHax_;
	return false;
}

void BarGadgets::Clear() {
	reclaimFix_ = mexYard_ = factoryUnblocking_ = labRefund_ = labHax_ = supplyDrops_ = reclaimFx_ = false;
	collisionDamage_ = deathAnimations_ = dynamicVolumes_ = treeFeller_ = deformationFix_ = false;
	reclaimShards_ = nanoframeHax_ = tombstones_ = comBomb_ = false;
	newNanoFrames_.clear();
	wreckFeatureDefs_.clear();
	createdBuilder_.clear();
	fallingKillQueue_.clear();
	dyingUnits_.clear();
	popupUnits_.clear();
	damagedFeatures_.clear();
}

// One switch per stand-in: it does nothing while the Sim's listener runs the
// gadget itself (Sim::Listener::Runs: the Lua host of sim/lua answers
// for every gadget file BAR's handler has loaded). A host may therefore leave
// the stand-ins it chose enabled when it turns Lua on; no rule acts twice.
bool BarGadgets::RealGadgetRuns(const Sim& sim, std::string_view name) {
	const Sim::Listener* listener = sim.GetListener();
	if (listener == nullptr) return false;
	if (listener->Runs(name)) return true;
	const std::string_view renamed = RenamedTo(name);
	return !renamed.empty() && listener->Runs(renamed);
}

// (defined below, with the list)
static bool HasDeathAnimationName(const std::string& name);

void BarGadgets::Install(Sim& sim, Sim::ConstructionCallins& callins) const {
	sim.SetFactoryUnblocking(factoryUnblocking_);
	Sim* const s = &sim;
	if (reclaimFix_) {
		// unit_reclaim_fix.lua, AllowFeatureBuildStep (Lua numbers are floats in Recoil)
		callins.allowFeatureBuildStep = [s](int builderId, int featureId, float step) {
			if (RealGadgetRuns(*s, "unit_reclaim_fix")) return true;
			const Unit* builder = s->GetUnit(builderId);
			const Feature* feature = s->GetFeature(featureId);
			if (step > 0.0f || builder == nullptr || feature == nullptr) return true;
			if (!(std::max(feature->def->metal, feature->def->energy) > 0.0f)) return true;
			if (!(builder->def->reclaimSpeed > 0.0f)) return true;
			const float reclaimSpeed = builder->def->reclaimSpeed / 30.0f;
			const float newstep = ((0.05f * reclaimSpeed + 4.5f) / feature->def->reclaimTime);
			s->SetFeatureReclaim(featureId, feature->reclaimLeft - newstep);
			return true;
		};
	}
	if (reclaimShards_) {
		// fx_reclaim_shards.lua, AllowFeatureBuildStep: a shard effect for
		// every build step on a feature made from a unit (customParams.fromunit),
		// placed with two math.random() and picked with math.random(1, 3).
		// Which definitions those are is not in the sim's data: the stand-in
		// takes every unit definition's corpse and what follows it down the
		// wreck chain (735 of BAR's 748; the decoy commanders' wrecks and
		// "heap" differ).
		if (wreckFeatureDefs_.empty()) {
			const DefTable& defs = s->Defs();
			for (const UnitDef& ud : defs.unitDefs) {
				const CombatUnitDef* cu = defs.CombatOf(ud);
				if (cu == nullptr || cu->corpse.empty()) continue;
				for (int fd = defs.FindFeatureDef(cu->corpse); fd >= 0 && wreckFeatureDefs_.insert(fd).second;) {
					fd = defs.featureDefs[size_t(fd)].deathFeature;
				}
			}
		}
		const auto previous = callins.allowFeatureBuildStep;
		callins.allowFeatureBuildStep = [this, s, previous](int builderId, int featureId, float step) {
			const Feature* feature = s->GetFeature(featureId);
			if (feature != nullptr && wreckFeatureDefs_.count(feature->defIndex) != 0 && !RealGadgetRuns(*s, "fx_reclaim_shards")) {
				(void)s->SyncedRandom().LuaRandom();
				(void)s->SyncedRandom().LuaRandom();
				(void)s->SyncedRandom().LuaRandom(1, 3);
			}
			return previous ? previous(builderId, featureId, step) : true;
		};
	}
	if (labHax_) {
		// unit_prevent_lab_hax2.lua, AllowUnitCreation
		callins.allowUnitCreation = [s](int, int builderId, bool&) {
			if (RealGadgetRuns(*s, "unit_prevent_lab_hax2")) return true;
			const Unit* builder = s->GetUnit(builderId);
			return builder != nullptr && !builder->isDead;
		};
	}
	if (reclaimFx_) {
		// gfx_reclaim_fx.lua, gadget:FeatureDestroyed: a feature that is not
		// more than 15 elmos under the ground and has a model gets shards for
		// its energy and for its metal (what its definition is worth, not
		// what is left): three math.random(a, b) per shard, one draw each
		callins.featureDestroyed = [s](int featureId) {
			if (RealGadgetRuns(*s, "gfx_reclaim_fx")) return;
			const Feature* f = s->GetFeature(featureId);
			if (f == nullptr || f->def == nullptr) return;
			if (!(f->pos.y + 15.0f > s->GetMap().HeightReal(f->pos.x, f->pos.z))) return;
			// (features without a model: BAR's geothermal vents, worth nothing anyway)
			int draws = 0;
			if (f->def->energy > 0.0f) draws += 3 * std::max(int(std::floor(f->def->energy / 250.0f)), 15);
			if (f->def->metal > 0.0f) draws += 3 * std::max(int(std::floor(f->def->metal / 90.0f)), 15);
			for (int i = 0; i < draws; ++i) (void)s->SyncedRandom().LuaRandom(0, 1);
		};
		// gadget:UnitDestroyed: "if attackerID == nil" (reclaimed, removed,
		// decayed, cancelled) and the unit is not scenery: 1 + ceil(cost / 250)
		// shards, 30 at most, three draws each
		callins.unitDestroyed = [s](int unitId, int attackerId) {
			if (RealGadgetRuns(*s, "gfx_reclaim_fx")) return;
			const Unit* u = s->GetUnit(unitId);
			if (u == nullptr || attackerId >= 0) return;
			if (const CombatUnitDef* cu = s->Defs().CombatOf(*u->def)) {
				if (cu->objectify || cu->HasCategory("object")) return;
			}
			const int numFx = std::min(1 + int(std::ceil(u->def->metalCost / 250.0f)), 30);
			for (int i = 0; i < 3 * numFx; ++i) (void)s->SyncedRandom().LuaRandom(0, 1);
		};
	}
	if (tombstones_) {
		// unit_tombstones.lua, UnitDestroyed: a commander (armcom*, corcom*,
		// legcom* that is not a scavenger) leaves a gravestone 40 elmos north
		// of where it died, turned by three draws. After gfx_reclaim_fx in
		// BAR's gadget order, hence chained behind it. The rotation itself is
		// not applied (a feature here has a heading only).
		const auto previous = callins.unitDestroyed;
		callins.unitDestroyed = [s, previous](int unitId, int attackerId) {
			if (previous) previous(unitId, attackerId);
			if (RealGadgetRuns(*s, "unit_tombstones")) return;
			const Unit* u = s->GetUnit(unitId);
			if (u == nullptr) return;
			const std::string& name = u->def->name;
			const std::string head = name.substr(0, 6);
			if ((head != "armcom" && head != "corcom" && head != "legcom") || name.find("scav") != std::string::npos) return;
			const int stone = s->Defs().FindFeatureDef(head.substr(0, 3) + "stone");
			if (stone < 0) return;
			const float px = u->pos.x, pz = u->pos.z - 40.0f;
			const int id = s->CreateFeatureAt(stone, Vec3(px, s->GetMap().HeightReal(px, pz), pz), 0, nullptr, -1, u->team);
			if (id < 0) return;
			(void)s->SyncedRandom().LuaRandom(0, 6);
			(void)s->SyncedRandom().LuaRandom(0, 12);
			(void)s->SyncedRandom().LuaRandom(0, 12);
		};
	}
	if (deathAnimations_) {
		// unit_death_animations.lua, UnitDestroyed: at the moment the unit
		// dies, before its script's Killed throws its pieces (a piece takes
		// the unit's speed with it, and MoveCtrl has just zeroed that)
		const auto previous = callins.unitDestroyed;
		callins.unitDestroyed = [s, previous](int unitId, int attackerId) {
			if (previous) previous(unitId, attackerId);
			if (RealGadgetRuns(*s, "unit_death_animations")) return;
			const Unit* dying = s->GetUnit(unitId);
			if (dying == nullptr || !HasDeathAnimationName(dying->def->name)) return;
			s->SetUnitBlocking(unitId, false);     // non blocking while dying
			s->GiveOrder(unitId, Command::Stop());
			s->SetUnitMoveCtrl(unitId, true);
			s->SetUnitMoveCtrlVelocity(unitId, Vec3());
		};
	}
}

namespace {

// unit_dynamic_collision_volume: LuaRules/Configs/CollisionVolumes.lua, unitCollisionVolume
struct PopupVolume { const char* name; float on[12]; float off[12]; };
const PopupVolume kPopupVolumes[] = {
#include "command_collision_volumes.inc"
};

const PopupVolume* FindPopupVolume(const std::string& name) {
	for (const PopupVolume& v : kPopupVolumes) if (name == v.name) return &v;
	return nullptr;
}

// the same file's pieceCollisionVolume (state 0) and
// dynamicPieceCollisionVolume (1 = on, 2 = off): volumes per model piece
struct PieceVolumeRow { const char* name; int state; int piece; float v[8]; };
const PieceVolumeRow kPieceVolumes[] = {
#include "command_piece_collision_volumes.inc"
};

// The table entry a unit definition uses: its own name, else an entry whose
// name its name contains (the config copies every entry to each definition
// with "string.find(ud.name, name)").
const char* PieceVolumeName(const std::string& name, bool dynamic) {
	const char* found = nullptr;
	for (const PieceVolumeRow& r : kPieceVolumes) {
		if ((r.state != 0) != dynamic) continue;
		if (name == r.name) return r.name;
		if (found == nullptr && name.find(r.name) != std::string::npos) found = r.name;
	}
	return found;
}

// "for pieceIndex = 0, #spGetPieceList(unitID) - 1 do": the listed pieces get
// their volume, every other piece is switched off. Returns the state's
// 'offsets' row (the aim point), if it has one.
const PieceVolumeRow* ApplyPieceVolumes(Sim& sim, int unitId, const char* table, int state) {
	const std::string_view name(table);
	const PieceVolumeRow* offsets = nullptr;
	const int numPieces = sim.UnitModelPieceCount(unitId);
	for (int piece = 0; piece < numPieces; ++piece) {
		const PieceVolumeRow* row = nullptr;
		for (const PieceVolumeRow& r : kPieceVolumes) {
			if (r.state == state && r.piece == piece && name == r.name) { row = &r; break; }
		}
		if (row != nullptr) {
			const float* p = row->v;
			sim.SetUnitPieceCollisionVolumeData(unitId, piece, true, Vec3(p[0], p[1], p[2]), Vec3(p[3], p[4], p[5]), int(p[6]), int(p[7]));
		} else {
			sim.SetUnitPieceCollisionVolumeData(unitId, piece, false, Vec3(1.0f, 1.0f, 1.0f), Vec3(), 1, 1);
		}
	}
	for (const PieceVolumeRow& r : kPieceVolumes) {
		if (r.state == state && r.piece == -1 && name == r.name) offsets = &r;
	}
	return offsets;
}

// unit_death_animations.lua: `units` (and their _scav twins)
bool HasDeathAnimation(const std::string& name) {
	static const char* const kUnits[] = {"corkarg", "corthud", "corstorm", "corsumo", "armraz", "armpw", "armck", "armrectr",
		"armrock", "armfast", "armzeus", "armfido", "armham", "corak", "corck"};
	std::string base = name;
	if (base.size() > 5 && base.compare(base.size() - 5, 5, "_scav") == 0) base.resize(base.size() - 5);
	for (const char* u : kUnits) if (base == u) return true;
	return false;
}

}  // namespace

static bool HasDeathAnimationName(const std::string& name) { return HasDeathAnimation(name); }

void BarGadgets::InstallCombat(Sim& sim, Sim::CombatCallins& callins) {
	Sim* const s = &sim;
	if (collisionDamage_) {
		// unit_collision_damage_behavior.lua, UnitPreDamaged (Lua numbers are floats)
		callins.unitPreDamaged = [this, s](int unitId, int, float damage, int weaponDefId, int, bool, float* newDamage, float* impulseMult) {
			if (RealGadgetRuns(*s, "unit_collision_damage_behavior")) return false;
			const Unit* u = s->GetUnit(unitId);
			if (u == nullptr) return false;
			const float mass = u->def->mass;
			const WeaponDef* wd = (weaponDefId >= 0) ? s->Defs().combat.WeaponDefById(weaponDefId) : nullptr;
			bool ignored = (wd == nullptr);
			if (wd != nullptr) {
				float maxDamage = wd->damages.empty() ? 0.0f : wd->damages[0];
				for (const float d : wd->damages) maxDamage = std::max(d, maxDamage);
				ignored = (wd->impulseFactor == 0.0f) || (wd->impulseFactor < 0.15f && wd->impulseBoost < maxDamage * 0.2f);
			}
			if (!ignored) {
				// this section handles limiting maximum impulse
				float impulseBoost = wd->impulseBoost;
				// (every weapon definition has a beam time: the boost is split
				// across the frames a beam deals its damage in)
				impulseBoost = impulseBoost * 1.0f / std::floor(wd->beamTime * float(GAME_SPEED));
				const float impulse = (damage + impulseBoost) * wd->impulseFactor;
				*impulseMult = (impulse < mass * 0.01f) ? 0.0f : std::min((mass * 5.5f) / impulse, 1.0f);
				*newDamage = damage;
				return false;
			}
			if (weaponDefId == -DAMAGE_COLLISION_GROUND || weaponDefId == -DAMAGE_COLLISION_OBJECT) {
				// isValidCollisionDirection: faster than 108 elmos a second and
				// within 20 degrees of straight down
				const float velLength = u->speedLen;
				if (velLength > 108.0f / float(GAME_SPEED) && -u->speed.y > (velLength * 0.9396926f)) {
					// massToHealthRatioMultiplier, preventOverkillDamage
					const float fallDamageMultiplier = 1.0f * 14.0f;
					const float healthRatioMultiplier = (u->maxHealth / mass) * fallDamageMultiplier;
					float scaled = damage * healthRatioMultiplier;
					if (scaled >= u->health) {
						fallingKillQueue_.push_back(unitId);   // done in GameFrame to take it out of UnitPreDamaged
						scaled = 0.0f;
					}
					*newDamage = scaled;
					*impulseMult = 0.0f;
					return false;
				}
			}
			*newDamage = damage;
			*impulseMult = 0.0f;
			return false;
		};
	}
	if (comBomb_) {
		// mo_preventcombomb.lua, UnitPreDamaged: every unit a commander's
		// blast ("commanderexplosion") reaches costs one math.random(1, 10);
		// a commander caught in another's blast takes at most a third of its
		// health and no impulse. (Not stood in for: the 30 frames it is held
		// in place and the check that each side has one commander left.)
		int blast = -1;
		for (const WeaponDef& wd : s->Defs().combat.weaponDefs) if (wd.name == "commanderexplosion") blast = wd.id;
		const auto previous = callins.unitPreDamaged;
		callins.unitPreDamaged = [s, previous, blast](int unitId, int attackerId, float damage, int weaponDefId, int projectileId,
		                                              bool paralyzer, float* newDamage, float* impulseMult) {
			*newDamage = damage;
			const bool drop = previous ? previous(unitId, attackerId, damage, weaponDefId, projectileId, paralyzer, newDamage, impulseMult) : false;
			if (RealGadgetRuns(*s, "mo_preventcombomb")) return drop;
			const Unit* u = s->GetUnit(unitId);
			if (weaponDefId != blast || blast < 0 || u == nullptr) return drop;
			const float hp = u->health;
			float combombDamage = hp - 200.0f - float(s->SyncedRandom().LuaRandom(1, 10));
			if (combombDamage < 0.0f) {
				combombDamage = 0.0f;
			} else if (combombDamage > hp * 0.33f) {
				combombDamage = hp * 0.33f;
			}
			if (combombDamage > *newDamage) combombDamage = *newDamage;
			const std::string head = u->def->name.substr(0, 6);
			const bool isCommander = (head == "armcom" || head == "corcom" || head == "legcom");
			if (isCommander && attackerId >= 0 && unitId != attackerId) {
				*newDamage = combombDamage;
				*impulseMult = 0.0f;
			}
			return drop;
		};
	}
	if (treeFeller_) {
		// gfx_tree_feller.lua, FeaturePreDamaged
		callins.featurePreDamaged = [s](int featureId, int, float damage, int, int, float* newDamage, float* impulseMult) {
			if (RealGadgetRuns(*s, "gfx_tree_feller")) return false;
			*newDamage = damage;
			*impulseMult = 0.0f;
			const Feature* f = s->GetFeature(featureId);
			if (f == nullptr) return false;
			// (every feature definition is in the gadget's tables: one that
			// takes its health in damage costs the draw for a tree's sinking
			// speed before the gadget asks whether it is a tree at all)
			if (!f->def->IsTree()) {
				if (damage >= f->health) (void)s->SyncedRandom().LuaRandom(3700, 4700);
				return false;
			}
			// "if treesdying[featureID] then return 0, 0"
			if (f->Dying()) { *newDamage = 0.0f; return false; }
			if (damage >= f->health) {
				// "dmg = math_min(treeMass * 2, dmg)", then the tree falls;
				// "Damage = 0 -- so it doesnt take multiple frames for tree to get killed"
				s->FellTree(featureId, damage);
				*newDamage = 0.0f;
			}
			return false;
		};
	}
	if (reclaimFx_) {
		// gfx_reclaim_fx.lua, FeatureDamaged
		callins.featureDamaged = [this, s](int featureId, int, float damage, int, int) {
			if (RealGadgetRuns(*s, "gfx_reclaim_fx")) return;
			const Feature* f = s->GetFeature(featureId);
			if (f == nullptr) return;
			const auto last = damagedFeatures_.find(featureId);
			if (!(damage > 4.0f && (last == damagedFeatures_.end() || s->Frame() - last->second > 15) && f->health > 0.0f)) return;
			// (features without a model have no bounds: BAR's geothermal vents)
			if (!f->def->model.empty()) {
				int draws = 0;
				if (f->def->energy > 0.0f) draws += 3 * std::min(25, int(std::floor(f->def->energy / 250.0f)));
				if (f->def->metal > 0.0f) draws += 3 * std::min(25, int(std::floor(f->def->metal / 90.0f)));
				for (int i = 0; i < draws; ++i) (void)s->SyncedRandom().LuaRandom(0, 1);
			}
			damagedFeatures_[featureId] = s->Frame();
		};
	}
}

void BarGadgets::CombatGameFrame(Sim& sim, int frame) {
	// unit_collision_damage_behavior.lua, GameFrame: "spDestroyUnit(unitID)
	// -- this ensures a wreck is left behind"
	if (!fallingKillQueue_.empty() && RealGadgetRuns(sim, "unit_collision_damage_behavior")) fallingKillQueue_.clear();
	if (!fallingKillQueue_.empty()) {
		const std::vector<int> queue = std::move(fallingKillQueue_);
		fallingKillQueue_.clear();
		for (const int unitId : queue) sim.KillUnitBy(unitId, -1, false, false, 0, true);   // (spDestroyUnit: ForcedKillUnit)
	}
	// unit_dynamic_collision_volume.lua, GameFrame
	if (nanoframeHax_ && !RealGadgetRuns(sim, "unit_prevent_nanoframe_blocking_hax")) {
		// unit_prevent_nanoframe_blocking_hax.lua, GameFrame
		for (size_t i = 0; i < newNanoFrames_.size();) {
			const Unit* u = sim.GetUnit(newNanoFrames_[i].first);
			if (u != nullptr && !u->isDead && !(u->buildProgress >= 0.05f)) { ++i; continue; }
			if (u != nullptr) {
				sim.SetUnitCollidable(u->id, true, u->cs.rayCollidable);
				sim.SetUnitNeutral(u->id, newNanoFrames_[i].second);
			}
			newNanoFrames_.erase(newNanoFrames_.begin() + long(i));
		}
	}
	if (dynamicVolumes_ && (frame % 15) == 0 && !RealGadgetRuns(sim, "unit_dynamic_collision_volume")) {
		for (auto& [unitId, state] : popupUnits_) {
			const Unit* u = sim.GetUnit(unitId);
			if (u == nullptr) continue;
			const int stateInt = sim.GetUnitArmored(unitId) ? 0 : 1;
			if (state == stateInt) continue;
			const PopupVolume* v = FindPopupVolume(u->def->name);
			if (v == nullptr) {
				// perPiece: dynamicPieceCollisionVolume[name][stateString]
				const char* table = PieceVolumeName(u->def->name, true);
				if (table == nullptr) continue;
				const PieceVolumeRow* offsets = ApplyPieceVolumes(sim, unitId, table, (stateInt == 1) ? 1 : 2);
				// "spSetUnitMidAndAimPos(unitID, 0, unitHeight/2, 0, p[1], p[2], p[3], true)"
				if (offsets != nullptr) {
					sim.SetUnitMidAndAimPos(unitId, Vec3(0.0f, u->cs.height / 2.0f, 0.0f), Vec3(offsets->v[0], offsets->v[1], offsets->v[2]));
				}
				state = stateInt;
				continue;
			}
			const float* p = (stateInt == 1) ? v->on : v->off;
			sim.SetUnitCollisionVolumeData(unitId, Vec3(p[0], p[1], p[2]), Vec3(p[3], p[4], p[5]), int(p[6]), int(p[7]), int(p[8]));
			// "if p[10] then spSetUnitMidAndAimPos(unitID, 0, unitHeight/2, 0, ...)"
			if (p[9] > -1e8f) sim.SetUnitMidPos(unitId, Vec3(0.0f, u->cs.height / 2.0f, 0.0f));
			state = stateInt;
		}
	}
}

void BarGadgets::OnUnitEvent(Sim& sim, const Sim::UnitEvent& ev) {
	switch (ev.type) {
		case Sim::UnitEvent::Finished: {
			// unit_mex_upgrade_reclaimer.lua, UnitFinished: SetUnitCOBValue(COB.YARD_OPEN, 1)
			if (!mexYard_ || RealGadgetRuns(sim, "unit_mex_upgrade_reclaimer")) break;
			const Unit* u = sim.GetUnit(ev.id);
			if (u != nullptr && u->def->extractsMetal > 0.0f && !u->yardOpen) sim.OpenBlockingYard(ev.id);
		} break;
		case Sim::UnitEvent::Created: {
			createdBuilder_[ev.id] = ev.builder;
			// unit_dynamic_collision_volume.lua, UnitCreated: popupUnits[unitID]
			if (dynamicVolumes_ && !RealGadgetRuns(sim, "unit_dynamic_collision_volume")) {
				const Unit* u = sim.GetUnit(ev.id);
				if (u != nullptr) {
					// per piece volumes: pieceCollisionVolume, else the "on"
					// state of dynamicPieceCollisionVolume
					const char* fixed = PieceVolumeName(u->def->name, false);
					const char* dynamic = PieceVolumeName(u->def->name, true);
					if (fixed != nullptr) {
						ApplyPieceVolumes(sim, ev.id, fixed, 0);
					} else if (dynamic != nullptr) {
						ApplyPieceVolumes(sim, ev.id, dynamic, 1);
					}
					if (FindPopupVolume(u->def->name) != nullptr || dynamic != nullptr) popupUnits_[ev.id] = -1;
				}
			}
			dyingUnits_.erase(ev.id);
			// unit_prevent_nanoframe_blocking_hax.lua, UnitCreated: a unit a
			// builder starts lets projectiles through and is neutral until
			// it is a twentieth built
			if (nanoframeHax_ && ev.builder >= 0 && !RealGadgetRuns(sim, "unit_prevent_nanoframe_blocking_hax")) {
				const Unit* u = sim.GetUnit(ev.id);
				if (u != nullptr && u->cs.projCollidable) {
					newNanoFrames_.push_back({ev.id, u->cs.neutral});
					sim.SetUnitCollidable(ev.id, false, u->cs.rayCollidable);
					sim.SetUnitNeutral(ev.id, true);
				}
			}
			// map_explosion_deformation_fix.lua, UnitCreated
			if (deformationFix_ && !RealGadgetRuns(sim, "map_explosion_deformation_fix")) sim.SetUnitBlockHeightChanges(ev.id, false);
		} break;
		case Sim::UnitEvent::Destroyed: {
			// unit_refund_on_lab_reclaimed.lua, UnitDestroyed: a factory
			// reclaimed by an allied team; the unit it was building (noted at
			// UnitCreated, forgotten at UnitFromFactory) has died with it
			popupUnits_.erase(ev.id);
			// unit_death_animations.lua, UnitDestroyed
			if (deathAnimations_ && !RealGadgetRuns(sim, "unit_death_animations")) {
				const Unit* dying = sim.GetUnit(ev.id);
				// (what the gadget does to the unit is done in Install()'s
				// unitDestroyed, at the moment it dies)
				if (dying != nullptr && HasDeathAnimation(dying->def->name)) dyingUnits_.insert(ev.id);
			}
			const Unit* dead = sim.GetUnit(ev.id);
			const Unit* attacker = sim.GetUnit(ev.attacker);
			if (!labRefund_ || RealGadgetRuns(sim, "unit_refund_on_lab_reclaimed") || !ev.reclaimed || dead == nullptr || !dead->def->isFactory || attacker == nullptr || attacker->allyTeam != dead->allyTeam) break;
			for (const auto& [unitId, builderId] : createdBuilder_) {
				const Unit* buildee = sim.GetUnit(unitId);
				if (builderId != ev.id || buildee == nullptr || !buildee->beingBuilt || !(buildee->buildProgress > 0.0f)) continue;
				const float refund = buildee->def->metalCost * buildee->buildProgress;
				if (!(refund > 0.0f)) continue;
				if (!buildee->isDead) sim.AddUnitResource(unitId, "m", refund); else sim.AddTeamResource(ev.team, "m", refund);
			}
		} break;
	}
}

// pve_supply_drops.lua, gadget:GameFrame: "if n%30 == 0 and n > 2 then if
// SpawnChance < 1 or math.random(0, SpawnChance) == 0 then ...". SpawnChance
// is ceil(150 / density / teams), at least 1 in any match; what the draw
// decides only matters with loot boxes on, which the stand-in does not do.
void BarGadgets::GameFrame(Sim& sim, int frame) const {
	if (supplyDrops_ && (frame % 30) == 0 && frame > 2 && !RealGadgetRuns(sim, "pve_supply_drops")) (void)sim.SyncedRandom().LuaRandom(0, 150);
}

}  // namespace barsim
