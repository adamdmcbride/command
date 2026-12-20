#!/usr/bin/env python3
# Command Engine native simulation tooling (GPL v2 or later).
"""Builds the Recoil feature inventory (docs/SIM_RECOIL_FEATURE_INVENTORY.tsv).

  sim_recoil_inventory.py [--recoil DIR] [--bar DIR] [--out FILE]

Every row is a thing Recoil's source reads or offers, taken from that source:

  unitdef / weapondef / featuredef / movedef / modrules / mapinfo
      tags read with LuaTable::Get*("tag") in UnitDef.cpp, UnitDefHandler.cpp,
      WeaponDef.cpp (WEAPONTAG and Get*), FeatureDefHandler.cpp,
      MoveDefHandler.cpp, ModInfo.cpp, MapInfo.cpp
  weapontype      the classes WeaponLoader.cpp creates
  movetype        the MoveType classes of Sim/MoveTypes
  pathfinder      the directories of Sim/Path
  command         CMD_* in Sim/Units/CommandAI/Command.h
  lua-callout     REGISTER_LUA_CFUNC in LuaSyncedCtrl/Read, LuaUnsyncedCtrl/Read,
                  LuaSyncedMoveCtrl, LuaUnitScript, LuaPathFinder, LuaMetalMap
  lua-callin      SETUP_EVENT in System/Events.def (synced / unsynced sections)
  cob-value       get/set value indices of CobDefines.h
  cob-opcode      opcodes of CobOpCodes.h
  cob-callin      script function names of CobScriptNames.cpp
  ai-callback     function pointers of ExternalAI/Interface/SSkirmishAICallback.h
  ai-event        EVENT_* of ExternalAI/Interface/AISEvents.h

The status columns are found automatically and are a first pass, not a proof:
"implemented" means the name (or the C++ member it is read into) is found in our
sim's sources; "missing" means it is not. A row the MANUAL table below names is
set by hand from reading both sources (how = manual). "bar" is whether the name
appears as a word in BAR's game files (units, weapons, gamedata, Lua, scripts).
"oracle" is "corpus" only where the row is implemented and BAR uses it, i.e. the
190 recordings run through it; no row is proven on its own.
Standard library only.
"""
import argparse
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RECOIL = os.path.join(ROOT, ".codex/recoil-clean/2026.06.08-rehydrated/rts")
BAR = os.path.join(ROOT, "sim/data.nosync/vfs/game")
SIM_DIRS = ["sim/core/src", "sim/core/include", "sim/lua/src", "sim/lua/include",
            "sim/game_ext/src", "sim/game_ext/include", "sim/oracle/barsim_oracle.lua",
            "sim/oracle/run_oracle.py", "sim/oracle/compare/src/weapons.rs", "sim/tools"]
# generated name lists: a name found only there is a stub, not an implementation
STUB_FILES = {"command_engine_api_names.inc", "command_engine_unsynced_names.inc"}

GET_RE = re.compile(r'\b(\w+)\s*\.\s*Get(?:Float|Int|Bool|String|Float3|Float4|Float2|Int2|Unsigned\w*|Number)?\s*\(\s*"([^"]+)"')
ASSIGN_RE = re.compile(r'(\w+(?:\.\w+|\[\w+\])*)\s*=\s*[^;=]*?\bGet\w*\(\s*"([^"]+)"')

# Rows set by hand (category, name) -> (status, sim file, note). Status from reading
# Recoil's source and ours; these are the features our sources say are left out or
# partial, and rows the automatic pass gets wrong.
MANUAL = {
    ("unitdef", "radarEmitHeight"): ("implemented", "sim/core/src/unit_los.cpp", "exported as radarHeight (sim/oracle/export_sensor_defs.py); the radar's emit height (unit_los.cpp:46,469)"),
    ("weapondef", "sweepFire"): ("missing", "sim/core/src/weapon_base.cpp", "sweep fire: read, never used (weapon_base.cpp:303)"),
    ("weapondef", "interceptedByShieldType"): ("partial", "sim/core/src/weapon_shield.cpp", "shields absorb only; repulsion (bounce) not ported"),
    ("weapondef", "repulser"): ("missing", "sim/core/src/weapon_shield.cpp", "shield.repulser: pushing shields not ported"),
    ("weapondef", "shieldRepulser"): ("missing", "sim/core/src/weapon_shield.cpp", "pushing shields not ported"),
    ("weapondef", "flareTime"): ("missing", "sim/core/src/weapon_missile.cpp", "flares not ported (IncomingMissile)"),
    ("weapondef", "flareReloadTime"): ("missing", "", "flares not ported"),
    ("weapondef", "flareEfficiency"): ("missing", "", "flares not ported"),
    ("weapondef", "flareDelay"): ("missing", "", "flares not ported"),
    ("weapondef", "flareDropVector"): ("missing", "", "flares not ported"),
    ("weapondef", "flareSalvoSize"): ("missing", "", "flares not ported"),
    ("weapondef", "flareSalvoDelay"): ("missing", "", "flares not ported"),
    ("weapondef", "flareSpeed"): ("missing", "", "flares not ported"),
    ("unitdef", "canDropFlare"): ("missing", "", "flares not ported"),
    ("unitdef", "flareTime"): ("missing", "", "flares not ported"),
    ("unitdef", "flareReload"): ("missing", "", "flares not ported"),
    ("unitdef", "flareEfficiency"): ("missing", "", "flares not ported"),
    ("unitdef", "flareDelay"): ("missing", "", "flares not ported"),
    ("unitdef", "flareDropVector"): ("missing", "", "flares not ported"),
    ("unitdef", "flareSalvoSize"): ("missing", "", "flares not ported"),
    ("unitdef", "flareSalvoDelay"): ("missing", "", "flares not ported"),
    ("unitdef", "isFirePlatform"): ("missing", "sim/core/src/collision_handler.cpp", "fire platforms (NOFIREBASES) not ported"),
    ("unitdef", "slideTolerance"): ("implemented", "sim/core/src/skid.cpp", "SIM-FULL: OnSlope reads it; ground_move starts the skid"),
    ("unitdef", "transportUnloadMethod"): ("partial", "sim/core/src/transport.cpp", "UNLOAD_LAND only; UNLOAD_DROP and UNLOAD_LANDFLOOD missing"),
    ("unitdef", "fallSpeed"): ("missing", "sim/core/src/transport.cpp", "UNLOAD_DROP only"),
    ("unitdef", "unitFallSpeed"): ("missing", "sim/core/src/transport.cpp", "UNLOAD_DROP only"),
    ("mapinfo", "damage"): ("implemented", "sim/core/src/economy.cpp", "SIM-FULL: CUnit::DoWaterDamage; waterDamageCost in defs.cpp"),
    ("unitdef", "frictionFactor"): ("missing", "", "per-unit friction not ported"),
    ("unitdef", "trajectoryHeight"): ("partial", "sim/core/src/weapon_missile.cpp", "curved line-of-fire test missing"),
    ("weapontype", "EmgCannon"): ("missing", "sim/core/src/weapon_projectile.cpp", "no projectile class (weapon_base.cpp counts unportedSalvos)"),
    ("weapontype", "Melee"): ("missing", "sim/core/src/weapon_projectile.cpp", "no firing (weapon_base.cpp counts unportedSalvos)"),
    ("pathfinder", "HAPFS"): ("missing", "", "only QTPFS is ported (qtpfs_*.cpp)"),
    ("pathfinder", "QTPFS"): ("implemented", "sim/core/src/qtpfs_manager.cpp", "complex submersibles branch missing (qtpfs_nodes.cpp:932)"),
    ("command", "CMD_TIMEWAIT"): ("n/a", "", "client-side: Game/WaitCommandsAI.cpp runs on the issuing client (gu->myTeam, wall-clock) and sends CMD_WAIT orders; the sim only needs CMD_WAIT"),
    ("command", "CMD_DEATHWAIT"): ("n/a", "", "client-side WaitCommandsAI (see CMD_TIMEWAIT)"),
    ("command", "CMD_SQUADWAIT"): ("n/a", "", "client-side WaitCommandsAI (see CMD_TIMEWAIT)"),
    ("command", "CMD_GATHERWAIT"): ("n/a", "", "client-side WaitCommandsAI (see CMD_TIMEWAIT)"),
    ("command", "CMD_GROUPSELECT"): ("n/a", "", "client-side groups"),
    ("command", "CMD_GROUPADD"): ("n/a", "", "client-side groups"),
    ("command", "CMD_GROUPCLEAR"): ("n/a", "", "client-side groups"),
    ("unitdef", "kamikazeDistance"): ("implemented", "sim/core/src/weapon_defs.cpp", "read as kamikazeDist"),
    ("command", "CMD_CAPTURE"): ("implemented", "sim/core/src/builder_resurrect.cpp", "recorded in rez_capture (XP-10: differs from frame 858, SetHeading fix pending)"),
    ("command", "CMD_RESTORE"): ("implemented", "sim/core/src/builder_resurrect.cpp", "StartRestore/ExecuteRestore, Terraform_Restore in terraform.cpp; recorded in rez_capture"),
    ("command", "CMD_SELFD"): ("implemented", "sim/core/src/factory_cai.cpp", "SIM-FULL: factories self-destruct at once, queued it is handed on"),
    ("lua-callin", "IncomingMissile"): ("missing", "", "flares"),
    ("featuredef", "featureDead"): ("implemented", "sim/core/src/feature_damage.cpp", "deathFeature"),
    ("unitdef", "canSelfDestruct"): ("implemented", "sim/core/src/builder_cai.cpp", "SIM-FULL: CombatUnitDef::canSelfD"),
    ("unitdef", "groundFrictionCoefficient"): ("implemented", "sim/core/src/skid.cpp", "SIM-FULL: skids and controlled drops"),
    ("command", "CMD_TRAJECTORY"): ("missing", "sim/core/src/unit_transfer.cpp", "no BAR unit offers it"),
    ("command", "CMD_CLOAK"): ("partial", "sim/core/src/cloak.cpp", "cloak state kept; BAR's gadget decides (AllowUnitCloak)"),
}

# lane M (SIM-MOVE, R-0277): movement, transport and pathfinding rows set after porting
MANUAL.update({
    ("unitdef", "isFirePlatform"): ("implemented", "sim/core/src/collision_handler.cpp", "lane M: NOFIREBASES; ground transports read from defs.json \"transport\""),
    ("unitdef", "transportUnloadMethod"): ("implemented", "sim/core/src/transport_unload.cpp", "lane M: UNLOAD_LAND, UNLOAD_DROP, UNLOAD_LANDFLOOD"),
    ("unitdef", "fallSpeed"): ("implemented", "sim/core/src/transport.cpp", "CUnit::Drop"),
    ("unitdef", "unitFallSpeed"): ("implemented", "sim/core/src/transport.cpp", "lane M: CUnit::Drop"),
    ("unitdef", "kamikazeDistance"): ("implemented", "sim/core/src/kamikaze.cpp", "lane M: CUnit::SlowUpdateKamikaze (read as kamikazeDist)"),
    ("unitdef", "kamikazeUseLOS"): ("implemented", "sim/core/src/kamikaze.cpp", "lane M"),
    ("lua-callin", "AllowUnitKamikaze"): ("implemented", "sim/lua/src/api_los.cpp", "lane M; synced (Recoil's LuaHandleSynced)"),
    ("movedef", "mobileBusyMult"): ("partial", "sim/core/src/defs.cpp", "lane M: read; HAPFS only (not ported)"),
    ("movedef", "mobileIdleMult"): ("partial", "sim/core/src/defs.cpp", "lane M: read; HAPFS only (not ported)"),
    ("movedef", "mobileMoveMult"): ("partial", "sim/core/src/defs.cpp", "lane M: read; HAPFS only (not ported)"),
    ("movedef", "heatMapping"): ("partial", "sim/core/src/defs.cpp", "lane M: read; HAPFS only (not ported)"),
    ("movedef", "flowMapping"): ("partial", "sim/core/src/defs.cpp", "lane M: read; HAPFS only (not ported)"),
    ("movedef", "heatMod"): ("partial", "sim/core/src/defs.cpp", "lane M: read; HAPFS only (not ported)"),
    ("movedef", "flowMod"): ("partial", "sim/core/src/defs.cpp", "lane M: read; HAPFS only (not ported)"),
    ("movedef", "heatProduced"): ("partial", "sim/core/src/defs.cpp", "lane M: read; HAPFS only (not ported)"),
    ("movedef", "allowDirectionalPathing"): ("partial", "sim/core/src/defs.cpp", "lane M: read; off under QTPFS as in Recoil (PostSimInit); HAPFS only"),
    ("movedef", "preferShortestPath"): ("implemented", "sim/core/src/qtpfs_nodes.cpp", "lane M: NodeLayer::useShortestPath"),
    ("pathfinder", "QTPFS"): ("implemented", "sim/core/src/qtpfs_manager.cpp", "lane M: complex submersibles (submersible.cpp) in NodeLayer::Update, DoRawSearch, UpdatePos"),
})

# lane M (R-0277): rows checked against a Recoil recording of their own
# (sim/scenarios/sim_move), or "unproven" where none could be made
ORACLE = {
    ("unitdef", "kamikaze"): "lane-M: move_kamikaze equal to Recoil (deaths, random stream, queues, weapons)",
    ("unitdef", "kamikazeDistance"): "lane-M: move_kamikaze equal to Recoil (deaths, random stream, queues, weapons)",
    ("unitdef", "kamikazeUseLOS"): "lane-M: move_kamikaze equal to Recoil (corfav)",
    ("lua-callin", "AllowUnitKamikaze"): "lane-M: move_kamikaze, without the call-in (always true); with it unproven (BAR has none)",
    ("unitdef", "isFirePlatform"): "partial: move_fireplatform equal to Recoil (carried, not stunned); its shots from the platform not exercised (NOFIREBASES unproven)",
    ("unitdef", "transportUnloadMethod"): "lane-M: move_unload equal to Recoil (UNLOAD_DROP and UNLOAD_LANDFLOOD)",
    ("unitdef", "fallSpeed"): "lane-M: move_unload equal to Recoil",
    ("unitdef", "unitFallSpeed"): "lane-M: move_unload equal to Recoil",
    ("pathfinder", "QTPFS"): "corpus; complex submersibles behind Sim::SetComplexSubmersibles (on in the exact profile, off for BAR: on, pve_scavengers keeps other hidden path state, with the same comparison text against Recoil)",
}
for _n in ("mobileBusyMult", "mobileIdleMult", "mobileMoveMult", "heatMapping", "flowMapping", "heatMod", "flowMod",
           "heatProduced", "allowDirectionalPathing", "preferShortestPath"):
    ORACLE[("movedef", _n)] = "unproven: no route (movedefs.lua takes no mod option)"

# Lane L (SIM-LUA): the synced Lua API rows as read by hand, with their proof
# against Recoil (docs/SIM_LUA_API_STATUS.tsv: category, name, scope, status,
# oracle, sim_file, note). "oracle" there is "probe" for a row a probe step
# compared equal with Recoil (sim/lua/oracle/run_lua_api_oracle.py), "probe-differs"
# where it compared unequal, and "unproven" where nothing compared it.
LANE_L_STATUS = os.path.join(ROOT, "docs/SIM_LUA_API_STATUS.tsv")


def lane_l_rows():
    out = {}
    if not os.path.exists(LANE_L_STATUS):
        return out
    for line in open(LANE_L_STATUS, encoding="utf-8"):
        if line.startswith("category\t") or not line.strip() or line.startswith("#"):
            continue
        c = line.rstrip("\n").split("\t")
        out[(c[0], c[1], c[2])] = (c[3], c[4], c[5], c[6] if len(c) > 6 else "")
    return out


# rows proven against a Recoil recording of their own (sim/scenarios/rule_*.json, SIM-FULL)
PROVEN = {
    ("mapinfo", "damage"): "rule_water_damage: health equal",
    ("map-rule", "water damage (lava maps)"): "rule_water_damage: health equal",
    ("unitdef", "groundFrictionCoefficient"): "rule_friction: equal",
    ("unitdef", "canSelfDestruct"): "rule_selfd_off: equal",
    ("command", "CMD_SELFD"): "rule_factory_selfd: equal",
    ("unitdef", "slideTolerance"): "rule_slide: close, not equal",
}

# modrules read under our own names, or fixed to Recoil's default in code
MODRULES = {
    "experienceMult": ("implemented", "sim/core/src/damage.cpp", "combatRules_.expMult"),
    "powerScale": ("implemented", "sim/core/src/damage.cpp", "combatRules_.expPowerScale"),
    "healthScale": ("implemented", "sim/core/src/damage.cpp", "combatRules_.expHealthScale"),
    "reloadScale": ("implemented", "sim/core/src/damage.cpp", "combatRules_.expReloadScale"),
    "unitEnergyCostFactor": ("implemented", "sim/core/src/defs_economy.cpp", "reclaimUnitEnergyCostFactor"),
    "unitEfficiency": ("implemented", "sim/core/src/defs_economy.cpp", "reclaimUnitEfficiency"),
    "featureEnergyCostFactor": ("implemented", "sim/core/src/defs_economy.cpp", "reclaimFeatureEnergyCostFactor"),
    "energyCostFactor": ("implemented", "sim/core/src/defs_economy.cpp", "repairEnergyCostFactor"),
    "defaultMode": ("implemented", "sim/core/src/weapon_defs.cpp", "resolved per unit (flankingBonusMode)"),
    "defaultMax": ("implemented", "sim/core/src/weapon_defs.cpp", "resolved per unit (flankingBonusMax)"),
    "defaultMin": ("implemented", "sim/core/src/weapon_defs.cpp", "resolved per unit (flankingBonusMin)"),
    "guardRecalculateThreshold": ("fixed", "sim/core/src/mobile_guard_cai.cpp", "Recoil's default as a constant; the key is not read"),
    "guardStoppedProximityGoal": ("fixed", "sim/core/src/mobile_guard_cai.cpp", "default as a constant"),
    "guardMovingProximityGoal": ("fixed", "sim/core/src/mobile_guard_cai.cpp", "default as a constant"),
    "guardStoppedExtraDistance": ("fixed", "sim/core/src/mobile_guard_cai.cpp", "default as a constant"),
    "guardMovingIntervalMultiplier": ("fixed", "sim/core/src/mobile_guard_cai.cpp", "default as a constant"),
    "guardInterceptionLimit": ("fixed", "sim/core/src/mobile_guard_cai.cpp", "default as a constant"),
    "allowGroundUnitGravity": ("fixed", "sim/core/src/ground_move.cpp", "BAR's value (off) only"),
    "pathFinderSystem": ("fixed", "sim/core/src/qtpfs_manager.cpp", "QTPFS only; HAPFS missing"),
    "pathFinderRawDistMult": ("missing", "", "HAPFS"),
    "pathFinderUpdateRateScale": ("missing", "", "HAPFS"),
    "experienceGrade": ("n/a", "", "interface only (veteran icons)"),
    "allowEnginePlayerlist": ("n/a", "", "interface only"),
    "useStartPositionSelecter": ("n/a", "", "interface only"),
    "LuaAllocLimit": ("partial", "sim/lua/src/budget.cpp", "our own Lua budget (LIM-1), not this key"),
}

# rules that are not a single tag: from reading Recoil's source (how = manual)
RULE_ROWS = [
    ("feature-rule", "wreck on death (corpse, featureDead chain)", "Sim/Units/Unit.cpp KillUnit", "implemented", "yes", "sim/core/src/unit_death.cpp", ""),
    ("feature-rule", "features that move sideways (impulse, velXZ)", "Sim/Features/Feature.cpp", "partial", "yes", "sim/core/src/features.cpp", "features.cpp:24"),
    ("feature-rule", "feature burning (flammable)", "Sim/Features/Feature.cpp StartFire", "implemented", "yes", "sim/core/src/feature_damage.cpp", ""),
    ("feature-rule", "engine trees (DRAWTYPE_TREE)", "Sim/Features/Feature.cpp", "missing", "no", "sim/core/src/feature_damage.cpp", "feature_damage.cpp:91,235"),
    ("feature-rule", "reclaim of features", "Sim/Units/UnitTypes/Builder.cpp", "implemented", "yes", "sim/core/src/builder.cpp", ""),
    ("feature-rule", "resurrect", "Sim/Units/UnitTypes/Builder.cpp UpdateResurrect", "implemented", "yes", "sim/core/src/builder_resurrect.cpp", "XP-10 has an uncommitted SetHeading fix"),
    ("feature-rule", "capture", "Sim/Units/UnitTypes/Builder.cpp", "implemented", "yes", "sim/core/src/builder_resurrect.cpp", "recorded in rez_capture"),
    ("team-rule", "resource income, excess and sharing (share levels)", "Sim/Misc/Team.cpp", "implemented", "yes", "sim/core/src/economy.cpp", ""),
    ("team-rule", "storage", "Sim/Misc/Team.cpp", "implemented", "yes", "sim/core/src/economy.cpp", ""),
    ("team-rule", "construction decay", "Sim/Units/Unit.cpp", "implemented", "yes", "sim/core/src/economy.cpp", ""),
    ("team-rule", "unit limit (maxUnits)", "Sim/Misc/Team.cpp AtUnitLimit", "implemented", "yes", "sim/core/src/factory.cpp", "builders and factories (factory.cpp:715); recorded in unit_limit"),
    ("team-rule", "unit transfer and take", "Sim/Units/Unit.cpp ChangeTeam", "implemented", "yes", "sim/core/src/unit_transfer.cpp", ""),
    ("team-rule", "ally changes during the match (SetAlly)", "Lua/LuaSyncedCtrl.cpp SetAlly", "implemented", "yes", "sim/lua/src/api_game.cpp", "Spring.SetAlly (lane L)"),
    ("team-rule", "team death and KillTeam", "Sim/Misc/TeamHandler.cpp", "implemented", "yes", "sim/core/src/team.cpp", ""),
    ("map-rule", "water: depth limits, floating, submersion", "Sim/MoveTypes", "implemented", "yes", "sim/core/src/ground_move.cpp", ""),
    ("map-rule", "water damage (lava maps)", "Sim/Units/Unit.cpp:1214", "implemented", "no", "sim/core/src/economy.cpp", "SIM-FULL; Angel Crossing's map option waterdamage=1"),
    ("map-rule", "craters and height changes by explosions", "Sim/Misc/MapDamage", "implemented", "yes", "sim/core/src/map_damage.cpp", ""),
    ("map-rule", "height changes from Lua (SetHeightMap family)", "Lua/LuaSyncedCtrl.cpp", "implemented", "yes", "sim/lua/src/api_terrain.cpp", "Level/Adjust/Revert/Add/Set HeightMap(Func), the original height map and the smooth mesh"),
    ("map-rule", "terraform orders (level, restore)", "Sim/Units/UnitTypes/Builder.cpp", "implemented", "yes", "sim/core/src/terraform.cpp", "restore recorded in rez_capture"),
    ("map-rule", "tidal and wind", "Map/MapInfo, Sim/Misc/Wind.cpp", "implemented", "yes", "sim/core/src/economy.cpp", ""),
    ("map-rule", "terrain types (hardness, move speeds)", "Map/MapInfo.cpp ReadTerrainTypes", "implemented", "yes", "sim/core/src/map.cpp", ""),
    ("map-rule", "notDeformable", "Map/MapInfo.cpp ReadGlobal", "missing", "no", "", ""),
    ("game-end-rule", "game over by Lua (Spring.GameOver)", "Lua/LuaSyncedCtrl.cpp GameOver", "implemented", "yes", "sim/lua/src/api_spring.cpp", "Recoil has no engine game-end rule of its own; BAR's game_end gadget decides"),
    ("game-end-rule", "game end on lost connection / all players gone (server)", "Game/Game.cpp GameEnd, Net/GameServer.cpp", "n/a", "yes", "", "network layer, not the sim"),
    ("ai-interface", "Skirmish AI host (C interface, BARb/CircuitAI)", "ExternalAI/", "missing", "yes", "", "no native Skirmish AI interface; Lua AIs (STAI) run"),
]

# tags our definitions read under another (resolved Lua) name
ALIASES = {
    ("weapondef", "collideEnemy"): "noEnemyCollide", ("weapondef", "collideFriendly"): "noFriendlyCollide",
    ("weapondef", "collideFeature"): "noFeatureCollide", ("weapondef", "collideNeutral"): "noNeutralCollide",
    ("weapondef", "collideNonTarget"): "noNonTargetCollide", ("weapondef", "collideGround"): "noGroundCollide",
    ("unitdef", "maxVelocity"): "speed", ("unitdef", "maxReverseVelocity"): "rSpeed",
    ("unitdef", "buildCostMetal"): "metalCost", ("unitdef", "buildCostEnergy"): "energyCost",
}
# rows that change nothing in the simulation (drawing, sound, interface): status n/a
UNSYNCED_TAG = re.compile(r"^(sound\w*|buildPic|iconType|nanoColor|showNano\w*|showPlayerName|cameraShake|scarIndices|"
                          r"flameGfxTime|shield\.(visible\w*|badColor|goodColor|alpha)|cylinderTargetting|isFeature|decoyFor)$")
# MapInfo.cpp readers that only feed drawing and sound
MAPINFO_UNSYNCED = {"ReadGui", "ReadAtmosphere", "ReadSplats", "ReadGrass", "ReadLight", "ReadSound", "ReadSMF"}

# Lane W (SIM-WEAP, claude/sim-weap): weapon rows set after porting; the note says how each was
# proven against Recoil (sim/scenarios/sim_weap/RESULTS.md) or that it is unproven.
LANE_W = {
    ("weapontype", "EmgCannon"): ("implemented", "sim/core/src/weapon_emg.cpp", "SIM-WEAP; oracle weap_emg: equal (stream, health, 331 projectiles); Cannon in its place differs from frame 643"),
    ("weapontype", "Rifle"): ("implemented", "sim/core/src/weapon_emg.cpp", "SIM-WEAP (was counted as unported); oracle weap_rifle: equal (stream, health); BeamLaser in its place differs from frame 163"),
    ("weapontype", "Melee"): ("implemented", "sim/core/src/weapon_base.cpp", "FireImpl was ported; SIM-WEAP: HaveFreeLineOfFire always true; corpus mines_crawlers unchanged"),
    ("weapondef", "sweepFire"): ("implemented", "sim/core/src/weapon_beam.cpp", "SIM-WEAP: UpdateSweep, SweepFireState; oracle weap_sweep: equal (stream, health, 91 projectiles); sweepFire off differs from frame 251"),
    ("weapondef", "interceptedByShieldType"): ("implemented", "sim/core/src/weapon_shield.cpp", "SIM-WEAP: absorb and repulse; oracle weap_repulse: weap_repulse_spec (spectator): equal on all 1,200 frames, team resources too; shieldRepulser off differs from 218 (the earlier frame-960 difference was the enemy team's unrecorded energy)"),
    ("weapondef", "repulser"): ("implemented", "sim/core/src/weapon_shield.cpp", "SIM-WEAP: ShieldRepulse per projectile class, beam reflection (oracle weap_reflect: equal, 900 frames; shieldRepulser off differs from 14); oracle weap_repulse: weap_repulse_spec (spectator): equal on all 1,200 frames, team resources too; shieldRepulser off differs from 218 (the earlier frame-960 difference was the enemy team's unrecorded energy)"),
    ("weapondef", "shieldRepulser"): ("implemented", "sim/core/src/weapon_shield.cpp", "SIM-WEAP; oracle weap_repulse: weap_repulse_spec (spectator): equal on all 1,200 frames, team resources too; shieldRepulser off differs from 218 (the earlier frame-960 difference was the enemy team's unrecorded energy)"),
    ("weapondef", "shield.repulser"): ("implemented", "sim/core/src/weapon_shield.cpp", "SIM-WEAP; oracle weap_repulse: weap_repulse_spec (spectator): equal on all 1,200 frames, team resources too; shieldRepulser off differs from 218 (the earlier frame-960 difference was the enemy team's unrecorded energy)"),
    ("weapondef", "shield.force"): ("implemented", "sim/core/src/weapon_shield.cpp", "SIM-WEAP: WeaponDef::shieldForce; oracle weap_repulse: weap_repulse_spec (spectator): equal on all 1,200 frames, team resources too; shieldRepulser off differs from 218 (the earlier frame-960 difference was the enemy team's unrecorded energy)"),
    ("weapondef", "shield.maxSpeed"): ("implemented", "sim/core/src/weapon_shield.cpp", "SIM-WEAP: WeaponDef::shieldMaxSpeed; oracle weap_repulse: weap_repulse_spec (spectator): equal on all 1,200 frames, team resources too; shieldRepulser off differs from 218 (the earlier frame-960 difference was the enemy team's unrecorded energy)"),
    ("weapondef", "interceptor"): ("implemented", "sim/core/src/intercept_handler.cpp", "projectile interceptors in the corpus; SIM-WEAP hitscan ones: oracle weap_intercept_beam: equal (stream, health, 58 projectiles, rockets taken in the air); interceptor off differs from frame 291"),
    ("weapondef", "collisionSize"): ("implemented", "sim/core/src/intercept_handler.cpp", "SIM-WEAP: the width of a hitscan interceptor; oracle weap_intercept_beam: equal (stream, health, 58 projectiles, rockets taken in the air); interceptor off differs from frame 291"),
    ("weapondef", "collideCloaked"): ("implemented", "sim/core/src/collision_handler.cpp", "SIM-WEAP: NOCLOAKED from BAR's file tag (raw_collidecloaked); unproven: Lua does not show it, tweakdefs cannot reach the export"),
    ("weapondef", "trajectoryHeight"): ("implemented", "sim/core/src/weapon_missile.cpp", "curved line of fire ported (MissileHaveFreeLineOfFire); corpus wpn_missile_curve"),
    ("unitdef", "trajectoryHeight"): ("implemented", "sim/core/src/weapon_missile.cpp", "see weapondef trajectoryHeight"),
    ("lua-callin", "IncomingMissile"): ("n/a", "sim/core/src/weapon_flare.cpp", "no such call-in: CUnit::IncomingMissile is engine-side (SIM-WEAP, flares)"),
    ("lua-callout", "SetProjectileIgnoreTrackingError"): ("implemented", "sim/lua/src/api_weapon_lane.cpp", "SIM-WEAP; unproven (needs a gadget); unit-tested"),
    ("lua-callout", "SetProjectileIsIntercepted"): ("implemented", "sim/lua/src/api_weapon_lane.cpp", "SIM-WEAP; unproven (needs a gadget); unit-tested"),
    ("lua-callout", "UnitWeaponFire"): ("implemented", "sim/lua/src/api_weapon_lane.cpp", "SIM-WEAP: CWeapon::Fire(false); unproven (needs a gadget); unit-tested"),
    ("lua-callout", "SetProjectileSpinAngle"): ("implemented", "sim/lua/src/api_weapon_lane.cpp", "SIM-WEAP: does nothing, as in Recoil"),
    ("lua-callout", "SetProjectileSpinSpeed"): ("implemented", "sim/lua/src/api_weapon_lane.cpp", "SIM-WEAP: does nothing, as in Recoil"),
    ("lua-callout", "SetProjectileSpinVec"): ("implemented", "sim/lua/src/api_weapon_lane.cpp", "SIM-WEAP: does nothing, as in Recoil"),
    ("lua-callout", "SetProjectileDamages"): ("stub", "sim/lua/src/command_engine_api_names.inc", "lane W left it: needs per-projectile (and per-weapon) damage arrays in the core"),
    ("weapondef", "collideFireBase"): ("partial", "sim/core/src/weapon_defs.cpp", "the tag is read (noFireBaseCollide -> NOFIREBASES); the projectile test against the fire platform is lane M's (claude/sim-move, collision_handler.cpp, move_fireplatform)"),
    ("lua-callout", "GetProjectileDamages"): ("stub", "sim/lua/src/command_engine_api_names.inc", "lane W left it: see SetProjectileDamages"),
}
for _tag in ("canDropFlare", "flareReload", "flareDelay", "flareEfficiency", "flareDropVector", "flareTime", "flareSalvoSize", "flareSalvoDelay"):
    LANE_W[("unitdef", _tag)] = ("implemented", "sim/core/src/weapon_flare.cpp", "SIM-WEAP: CUnit::IncomingMissile, CFlareProjectile; oracle weap_flares: equal (stream, health, 27 projectiles); canDropFlare off differs from frame 208")
MANUAL.update(LANE_W)


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def tags(recoil, rel, category, extra=()):
    """(name, member, source) for every Get*("tag") in the file."""
    out = []
    path = os.path.join(recoil, rel)
    if not os.path.exists(path):
        return out
    text = read(path)
    for m in GET_RE.finditer(text):
        name = m.group(2)
        member = ""
        # the statement the call is in: from the previous ';' or '{' to the call
        start = max(text.rfind(";", 0, m.start()), text.rfind("{", 0, m.start()), text.rfind("}", 0, m.start())) + 1
        a = re.match(r'\s*(?:const\s+)?(?:[\w:<>]+\s+)?([\w.\[\]>-]+)\s*=(?!=)', text[start:m.start()])
        if a:
            member = re.split(r"[.\[]|->", a.group(1))[-1] if "." in a.group(1) or "->" in a.group(1) else a.group(1)
            member = member.split("[")[0]
        scope = m.group(1)
        if category == "mapinfo":
            fn = [f for f in re.finditer(r"void CMapInfo::(\w+)\(", text) if f.start() < m.start()]
            scope = fn[-1].group(1) if fn else ""
        out.append((category, name, member, f"{rel}:{line_of(text, m.start())}", scope))
    return out


def weapon_tags(recoil):
    rel = "Sim/Weapons/WeaponDef.cpp"
    text = read(os.path.join(recoil, rel))
    out = []
    for m in re.finditer(r'WEAPON(?:DUMMY)?TAG\(\s*([^,]+?)\s*,\s*([\w.]+)\s*\)([^;]*);', text):
        member = m.group(2)
        ext = re.search(r'\.externalName\("([^"]+)"\)', m.group(3))
        name = ext.group(1) if ext else member.split(".")[-1]
        out.append(("weapondef", name, member.replace(".", "_"), f"{rel}:{line_of(text, m.start())}", "WEAPONTAG"))
    out += tags(recoil, rel, "weapondef")
    return out


def simple_list(recoil, rel, category, pattern, group=1):
    path = os.path.join(recoil, rel)
    if not os.path.exists(path):
        return []
    text = read(path)
    return [(category, m.group(group), "", f"{rel}:{line_of(text, m.start())}", "")
            for m in re.finditer(pattern, text)]


def lua_callouts(recoil):
    out = []
    for rel, table in (("Lua/LuaSyncedCtrl.cpp", "synced ctrl"), ("Lua/LuaSyncedRead.cpp", "synced read"),
                       ("Lua/LuaUnsyncedCtrl.cpp", "unsynced ctrl"), ("Lua/LuaUnsyncedRead.cpp", "unsynced read"),
                       ("Lua/LuaSyncedMoveCtrl.cpp", "MoveCtrl"), ("Sim/Units/Scripts/LuaUnitScript.cpp", "UnitScript"),
                       ("Lua/LuaPathFinder.cpp", "pathfinder"), ("Lua/LuaMetalMap.cpp", "metal map"),
                       ("Lua/LuaUICommand.cpp", "UI command")):
        for row in simple_list(recoil, rel, "lua-callout", r'REGISTER_(?:SCOPED_)?LUA_CFUNC\(\s*(\w+)\s*\)'):
            out.append(row[:4] + (table,))
        if rel.endswith("LuaUnitScript.cpp"):
            for row in simple_list(recoil, rel, "lua-callout", r'REGISTER_LUA_CFUNC\(\s*(\w+)\s*\)'):
                pass
    return out


def lua_callins(recoil):
    rel = "System/Events.def"
    text = read(os.path.join(recoil, rel))
    out, section = [], "synced"
    for i, line in enumerate(text.splitlines(), 1):
        s = re.search(r"//\s*(synced|unsynced|unmanaged|LuaUI|LuaIntro|LuaMenu|System)\b", line)
        if s and "SETUP" not in line:
            section = s.group(1)
        m = re.search(r"SETUP_(?:UNMANAGED_)?EVENT\(\s*(\w+)\s*,\s*([^)]*)\)", line)
        if m:
            sec = "unsynced" if "UNSYNCED_BIT" in m.group(2) and section == "synced" else section
            out.append(("lua-callin", m.group(1), "", f"{rel}:{i}", sec))
    return out


def weapon_types(recoil):
    rel = "Sim/Weapons/WeaponLoader.cpp"
    text = read(os.path.join(recoil, rel))
    out = []
    for m in re.finditer(r'alloc<(C\w+)\s*>\([^)]*\)\);[^\n]*?//\s*"(\w+)"', text):
        out.append(("weapontype", m.group(2), m.group(1), f"{rel}:{line_of(text, m.start())}", ""))
    for m in re.finditer(r'//\s*"(\w+)" or "(\w+)"', text):
        for n in (m.group(1), m.group(2)):
            out.append(("weapontype", n, "", f"{rel}:{line_of(text, m.start())}", ""))
    seen, uniq = set(), []
    for r in out:
        if r[1] not in seen:
            seen.add(r[1]); uniq.append(r)
    for n in ("NoWeapon",):
        pass
    return uniq


def move_types(recoil):
    out = []
    d = os.path.join(recoil, "Sim/MoveTypes")
    for f in sorted(os.listdir(d)):
        if f.endswith("MoveType.h") and f not in ("MoveType.h",):
            out.append(("movetype", f[:-2], "", f"Sim/MoveTypes/{f}", ""))
    return out


def pathfinders(recoil):
    d = os.path.join(recoil, "Sim/Path")
    return [("pathfinder", n, "", f"Sim/Path/{n}", "") for n in sorted(os.listdir(d))
            if os.path.isdir(os.path.join(d, n))]


def lua_names(recoil):
    """member -> Lua property names, from LuaUnitDefs/LuaWeaponDefs/LuaFeatureDefs."""
    out = {}
    for rel in ("Lua/LuaUnitDefs.cpp", "Lua/LuaWeaponDefs.cpp", "Lua/LuaFeatureDefs.cpp"):
        path = os.path.join(recoil, rel)
        if not os.path.exists(path):
            continue
        for m in re.finditer(r'ADD_\w+\(\s*"(\w+)"\s*,\s*(?:\w+\.)?([\w.\[\]]+)', read(path)):
            member = re.split(r"[.\[]", m.group(2))[0]
            out.setdefault(member.lower(), set()).add(m.group(1))
    path = os.path.join(recoil, "Lua/LuaConstGame.cpp")
    if os.path.exists(path):
        for m in re.finditer(r'"(\w+)"\s*,\s*modInfo\.(\w+)', read(path)):
            out.setdefault(m.group(2).lower(), set()).add(m.group(1))
    return out


def word_index(base):
    words = set()
    if not os.path.isdir(base):
        return None
    for dirpath, _, files in os.walk(base):
        for f in files:
            if f.endswith((".lua", ".bos", ".h", ".txt", ".fbi", ".tdf")):
                try:
                    words.update(w.lower() for w in re.findall(r"[A-Za-z_]\w+", read(os.path.join(dirpath, f))))
                except OSError:
                    pass
    return words


def strip_comments(text, path):
    """code only: a name in a comment ("not ported") is not an implementation."""
    if path.endswith(".lua"):
        text = re.sub(r"--\[\[.*?\]\]", " ", text, flags=re.S)
        return re.sub(r"--[^\n]*", " ", text)
    if path.endswith(".py"):
        return re.sub(r"(?m)#[^\n]*", " ", text)
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def sim_index(root):
    """word -> files, and a lowercase variant, over the sim's sources."""
    exact, lower = {}, {}
    for d in SIM_DIRS:
        p = os.path.join(root, d)
        paths = []
        if os.path.isfile(p):
            paths = [p]
        elif os.path.isdir(p):
            for dirpath, _, files in os.walk(p):
                paths += [os.path.join(dirpath, f) for f in files
                          if f.endswith((".cpp", ".h", ".inc", ".lua", ".py")) and "sim_recoil_inventory" not in f]
        for path in paths:
            rel = os.path.relpath(path, root)
            text = strip_comments(read(path), path)
            for w in set(re.findall(r"[A-Za-z_]\w+", text)):
                exact.setdefault(w, set()).add(rel)
                lower.setdefault(w.lower(), set()).add(rel)
    return exact, lower


# a loop that registers names to StubNothing ("known, answered with nothing and counted")
STUB_LOOP = re.compile(r'for \(const char\* name : \{([^}]*)\}\)\s*\{[^}]*?StubNothing[^}]*\}', re.S)


def lua_string_index(root):
    """string literals in our Lua host's sources (registered names, call-in names), and
    the names only registered to the counting stub StubNothing."""
    out, stubbed = set(), set()
    for d in ("sim/lua/src", "sim/game_ext/src"):
        for dirpath, _, files in os.walk(os.path.join(root, d)):
            for f in files:
                if f.endswith((".cpp", ".h")) and f not in STUB_FILES:
                    text = read(os.path.join(dirpath, f))
                    for block in STUB_LOOP.finditer(text):
                        stubbed.update(re.findall(r'"([A-Za-z_]\w*)"', block.group(1)))
                    out.update(re.findall(r'"([A-Za-z_]\w*)"', STUB_LOOP.sub("", text)))
    return out, stubbed - out


def pick(files):
    real = sorted(f for f in files if os.path.basename(f) not in STUB_FILES)
    return real, sorted(f for f in files if os.path.basename(f) in STUB_FILES)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--recoil", default=RECOIL)
    ap.add_argument("--bar", default=BAR)
    ap.add_argument("--out", default=os.path.join(ROOT, "docs/SIM_RECOIL_FEATURE_INVENTORY.tsv"))
    args = ap.parse_args()
    r = args.recoil

    rows = []
    rows += tags(r, "Sim/Units/UnitDef.cpp", "unitdef") + tags(r, "Sim/Units/UnitDefHandler.cpp", "unitdef")
    rows += weapon_tags(r)
    rows += tags(r, "Sim/Features/FeatureDefHandler.cpp", "featuredef")
    rows += tags(r, "Sim/MoveTypes/MoveDefHandler.cpp", "movedef")
    rows += tags(r, "Sim/Misc/ModInfo.cpp", "modrules")
    rows += tags(r, "Map/MapInfo.cpp", "mapinfo")
    rows += tags(r, "Sim/Misc/SideParser.cpp", "modrules")
    rows += weapon_types(r) + move_types(r) + pathfinders(r)
    rows += simple_list(r, "Sim/Units/CommandAI/Command.h", "command", r"constexpr int (CMD_\w+)\s*=")
    rows += lua_callouts(r) + lua_callins(r)
    rows += simple_list(r, "Sim/Units/Scripts/CobDefines.h", "cob-value", r"^static constexpr int (\w+)\s*=", 1)
    rows += simple_list(r, "Sim/Units/Scripts/CobOpCodes.h", "cob-opcode", r"constexpr int (\w+)\s*=")
    rows += simple_list(r, "Sim/Units/Scripts/CobScriptNames.cpp", "cob-callin", r'scriptNames\[\w+\]\s*=\s*"(\w+)"')
    rows += simple_list(r, "ExternalAI/Interface/SSkirmishAICallback.h", "ai-callback", r"CALLING_CONV\s*\*\s*(\w+)\)")
    rows += simple_list(r, "ExternalAI/Interface/AISEvents.h", "ai-event", r"\b(EVENT_\w+)\s*=")
    # CobDefines uses one line per value; MULTILINE for the ^ anchor
    if not any(x[0] == "cob-value" for x in rows):
        text = read(os.path.join(r, "Sim/Units/Scripts/CobDefines.h"))
        rows += [("cob-value", m.group(1), "", f"Sim/Units/Scripts/CobDefines.h:{line_of(text, m.start())}", "")
                 for m in re.finditer(r"(?m)^static constexpr int (\w+)\s*=", text)]

    # one row per (category, name); keep the first source
    seen, uniq = set(), []
    for row in rows:
        key = (row[0], row[1].lower())
        if key not in seen:
            seen.add(key); uniq.append(row)

    exact, lower = sim_index(ROOT)
    luanames = lua_names(r)
    luastrings, luastubbed = lua_string_index(ROOT)
    # tags read into the same member: legacy aliases of one another
    by_member = {}
    for row in uniq:
        if row[2] and row[0] in ("unitdef", "weapondef", "featuredef", "movedef"):
            by_member.setdefault((row[0], row[2].lower()), []).append(row[1])
    bar = word_index(args.bar)
    lane_l = lane_l_rows()
    out = ["category\tname\tscope\trecoil_source\tstatus\tbar_uses\toracle\tsim_file\thow\tnote"]
    counts = {}
    for cat, name, member, src, scope in uniq:
        manual = MANUAL.get((cat, name)) or (MODRULES.get(name) if cat == "modrules" else None)
        note = ""
        if manual:
            status, simfile, note = manual
            how = "manual"
        else:
            how = "auto"
            if cat in ("lua-callout", "lua-callin", "cob-callin", "command", "ai-callback", "ai-event", "weapontype"):
                files = exact.get(name, set())
            else:
                files = set(lower.get(name.lower(), set()))
                for ln in luanames.get(member.lower(), ()) if member else ():
                    files |= exact.get(ln, set())
            alias = ALIASES.get((cat, name))
            if alias:
                files |= exact.get(alias, set())
            if "." in name:
                parts = name.split(".")
                for cand in (parts[-1], "".join(parts), parts[0] + parts[-1][:1].upper() + parts[-1][1:]):
                    files |= lower.get(cand.lower(), set())
            real, stubs = pick(files)
            if cat == "cob-opcode":
                real = [f for f in real if f.endswith("cob.cpp") or "cob" in f] or real
            if cat == "modrules" and member:
                for ln in luanames.get(member.lower(), ()):
                    real += sorted(exact.get(ln, set()) - set(real))
            if cat in ("lua-callout", "lua-callin"):
                # a name is implemented when our Lua host names it as a string (reg("X", f),
                # PushCallin("X")); found only in the generated list it is a counting stub
                status = "implemented" if name in luastrings else ("stub" if stubs or name in luastubbed else "missing")
                if name in luastubbed and name not in luastrings:
                    stubs = stubs or ["sim/lua/src/api_spring.cpp"]
                    note = "counted stub (StubNothing): answered with nothing"
                real = [f for f in real if f.startswith(("sim/lua", "sim/game_ext"))] if status == "implemented" else []
            elif cat == "ai-callback" or cat == "ai-event":
                status = "implemented" if real else "missing"
            else:
                status = "implemented" if real else ("stub" if stubs else "missing")
            if cat == "movetype" and name in ("GroundMoveType", "HoverAirMoveType", "StrafeAirMoveType", "ScriptMoveType", "StaticMoveType", "AAirMoveType"):
                real = real or ["sim/core/src/" + {"GroundMoveType": "ground_move.cpp", "HoverAirMoveType": "hover_air_move.cpp",
                                                   "StrafeAirMoveType": "strafe_air_move.cpp", "ScriptMoveType": "script_move.cpp",
                                                   "StaticMoveType": "unit_admin.cpp", "AAirMoveType": "air_move.cpp"}[name]]
                status = "implemented"
            simfile = real[0] if real else (stubs[0] if stubs else "")
            if alias and real:
                note = f"read as {alias}"
            if cat == "cob-opcode" and re.fullmatch(r"LUA\d", name):
                status, simfile, how, note = "implemented", "sim/core/src/cob.cpp", "manual", "LUA0..LUA9 value range (cob.cpp)"
            if cat == "cob-value" and name in ("WEAPON_AIM_ABORTED", "WEAPON_READY", "WEAPON_LAUNCH_NOW", "FINISHED_DYING", "ORIENTATION", "MAGIC_DEATH"):
                status, how, note = "n/a", "rule", "commented out in Recoil's CobDefines.h"
            if (cat in ("unitdef", "weapondef") and UNSYNCED_TAG.match(name)) or (cat == "mapinfo" and (scope in MAPINFO_UNSYNCED or (scope == "ReadWater" and name != "damage"))):
                status, how = "n/a", "rule"
                note = (note + "; " if note else "") + "drawing/sound/interface only"
            if not real and member:
                lns = sorted(luanames.get(member.lower(), ()))
                if lns:
                    note = "Lua name " + "/".join(lns)
                others = [n for n in by_member.get((cat, member.lower()), []) if n != name]
                if others:
                    note = (note + "; " if note else "") + "same member as " + "/".join(others)
            if len(real) > 1:
                simfile += f" (+{len(real) - 1})"
        if bar is None:
            bar_uses = "?"
        elif cat in ("pathfinder", "movetype"):
            bar_uses = "yes" if name in ("QTPFS", "GroundMoveType", "HoverAirMoveType", "StrafeAirMoveType", "ScriptMoveType", "StaticMoveType", "AAirMoveType") else "no"
        elif cat in ("ai-callback", "ai-event"):
            bar_uses = "yes"   # BAR ships BARb (CircuitAI), a C++ Skirmish AI on this interface
        else:
            probe = name.lower()
            if cat == "command":
                probe = name[4:].lower()
            bar_uses = "yes" if probe in bar or (member and member.lower() in bar and cat != "command") else "no"
        oracle = "corpus" if status == "implemented" and bar_uses == "yes" else "no"
        oracle = PROVEN.get((cat, name), oracle)
        oracle = ORACLE.get((cat, name), oracle)
        hand = lane_l.get((cat, name, scope))
        if hand and hand[0] != "lane W":   # (lane L handed these to lane W: its MANUAL row stands)
            status, oracle, simfile, note = hand
            how = "lane-L"
        out.append("\t".join([cat, name, scope, src, status, bar_uses, oracle, simfile, how, note]))
        counts.setdefault(cat, {}).setdefault(status, 0)
        counts[cat][status] += 1

    # a legacy tag read into the same member as an implemented one is implemented with it
    status_of = {}
    for line in out[1:]:
        c = line.split("\t")
        status_of[(c[0], c[1])] = c[4]
    for i, line in enumerate(out[1:], 1):
        c = line.split("\t")
        m = re.search(r"same member as ([\w/.]+)", c[9])
        if c[4] == "missing" and c[8] == "auto" and m:
            if any(status_of.get((c[0], o)) == "implemented" for o in m.group(1).split("/")):
                counts[c[0]][c[4]] -= 1
                c[4] = "implemented"
                c[6] = "corpus" if c[5] == "yes" else "no"
                c[9] = "legacy alias, " + c[9]
                counts[c[0]].setdefault("implemented", 0)
                counts[c[0]]["implemented"] += 1
                out[i] = "\t".join(c)
    for cat, name, src, status, bar_uses, simfile, note in RULE_ROWS:
        oracle = PROVEN.get((cat, name), "corpus" if status == "implemented" and bar_uses == "yes" else "no")
        out.append("\t".join([cat, name, "", src, status, bar_uses, oracle, simfile, "manual", note]))
        counts.setdefault(cat, {}).setdefault(status, 0)
        counts[cat][status] += 1
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    for cat in sorted(counts):
        print(cat, " ".join(f"{k}={v}" for k, v in sorted(counts[cat].items())), "total=" + str(sum(counts[cat].values())))
    print("rows", len(out) - 1, "->", os.path.relpath(args.out, ROOT))


if __name__ == "__main__":
    sys.exit(main())
