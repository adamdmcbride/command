#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""Lane L (SIM-LUA): writes docs/SIM_LUA_API_STATUS.tsv, the hand-read status of
the synced Lua API rows of docs/SIM_RECOIL_FEATURE_INVENTORY.tsv (lane L's: the
synced callouts that were stubs, MoveCtrl, the pathfinder reads, the missing
synced call-ins) with their proof against Recoil.

  lane_l_status.py [--compare tmp/sim-oracle/luaprobe/lua_api_probe/compare.txt]

The proof is read from the probe comparison: a row is "probe" when at least one
probe step calls it and every step that calls it compared equal with Recoil,
"probe-differs" when one of them differed, "unproven" when no step calls it.
A call-in row is proven by the call-in lines of the comparison. A step calls a
function when its text names it (Spring.X, MC.X, Script.X); that is coarse: a
step that differs makes every row it names "probe-differs", see compare.txt.
sim_recoil_inventory.py then takes these rows as they are.
"""
import argparse
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
INVENTORY = os.path.join(ROOT, "docs/SIM_RECOIL_FEATURE_INVENTORY.tsv")
OUT = os.path.join(ROOT, "docs/SIM_LUA_API_STATUS.tsv")
PROBES = os.path.join(HERE, "probes")

# name -> (status, note); status of everything else in the lane: implemented
NOTES = {
    "AssignPlayerToTeam": ("partial", "a dead team is not brought back (CTeam::AddPlayer clears isDead, restores the unit limit)"),
    "GetAllyTeamInfo": ("partial", "the start script's [allyteamN] custom keys are not given to the host: an empty table"),
    "SetProjectileCEG": ("partial", "explosion generators are the client's; ids are the host's own numbering (GetCEGID), not Recoil's"),
    "GetCEGID": ("partial", "the host's own numbering of generator names, not Recoil's ids"),
    "GetUnitPhysicalState": ("partial", "FALLING and INVOID never set (no falling bit, no void ground)"),
    "SetUnitPhysicalStateBit": ("partial", "the position bits are recomputed on the next update; BLOCKING, FALLING, UNDERGROUND, INVOID are not kept"),
    "SetUnitMoveGoal": ("partial", "raw moves (7th argument) test the goal square with the blocking map, not CMoveMath::TestMoveSquare"),
    "GetUnitCurrentBuildPower": ("partial", "read from a call-in after the builder's own update it is one frame's shift short"),
    "GetUnitPiecePoseState": ("partial", "the entity generation is always 0"),
    "SpawnSFX": ("partial", "the effect is the client's: counted, answered true for a unit with a script"),
    "SetFeaturePieceCollisionVolumeData": ("stub", "the Sim has no per-piece hit volumes for features"),
    "SetFeaturePieceMatrix": ("stub", "feature pieces are not posed in the Sim"),
    "GetFeaturePieceCollisionVolumeData": ("stub", "the Sim has no per-piece hit volumes for features"),
    "GetFeatureLastAttackedPiece": ("partial", "features are hit whole, never per piece: answers nothing, as Recoil does then"),
    "GetFeaturePiecePosDir": ("partial", "the feature's frame from its heading only (a tilted feature's up vector is not used)"),
    "SetUnitPieceParent": ("missing", "not ported: re-parenting a LocalModel piece"),
    "SetUnitPieceMatrix": ("missing", "not ported: a Lua-set piece matrix"),
    "SetProjectileDamages": ("missing", "lane W: needs per-projectile damage arrays in the core (to agree with lane W first)"),
    "SetProjectileIgnoreTrackingError": ("lane W", "claude/sim-weap: api_weapon_lane.cpp"),
    "SetProjectileIsIntercepted": ("lane W", "claude/sim-weap: api_weapon_lane.cpp"),
    "UnitWeaponFire": ("lane W", "claude/sim-weap: api_weapon_lane.cpp"),
    "SetProjectileSpinAngle": ("lane W", "claude/sim-weap: no-op as in Recoil"),
    "SetProjectileSpinSpeed": ("lane W", "claude/sim-weap: no-op as in Recoil"),
    "SetProjectileSpinVec": ("lane W", "claude/sim-weap: no-op as in Recoil"),
    "GetProjectileDamages": ("missing", "lane W: with SetProjectileDamages"),
    "GetPathNodeCost": ("implemented", "QTPFS takes no extra node costs: 0, as Recoil's QTPFS answers"),
    "GetPathNodeCosts": ("implemented", "synced overlays (Init/Free/Set/GetPathNodeCosts) in api_game.cpp"),
    "GetTerrainTypeData": ("partial", "terrain type names and receiveTracks are not exported: \"\" and true unless Lua set them"),
    "GetGrass": ("partial", "the map's grass layer is not exported: 255 everywhere (Recoil: 249 on the probe's square)"),
    "AddGrass": ("partial", "no grass layer: no effect (Recoil keeps grass as state GetGrass reads)"),
    "RemoveGrass": ("partial", "no grass layer: no effect (Recoil keeps grass as state GetGrass reads)"),
    "GetUnitDirection": ("implemented", ""),
    "AddObjectDecal": ("implemented", "drawing only: no effect"),
    "RemoveObjectDecal": ("implemented", "drawing only: no effect"),
    "SetProgressState": ("partial", "kept; the Sim's command AI skips units under MoveCtrl anyway"),
    "SetGroundMoveTypeData": ("partial", "ten keys act; useWantedSpeed, maneuverLeash, waterline, minScriptChangeHeading, myGravity, maxReverseDist, minReverseAngle, sqSkidSpeedMult are counted, not modelled"),
    "SetMoveDef": ("partial", "pathfinding keeps the definition's move class"),
    "SetRotationOffset": ("implemented", "deprecated no-op in Recoil"),
    "SetShotStop": ("implemented", "no-op in Recoil"),
    "SetSlopeStop": ("implemented", "no-op in Recoil"),
    "UnitMoved": ("n/a", "Recoil delivers it to Skirmish AIs only (CLuaHandle has no UnitMoved): lane A"),
    "FeatureMoved": ("n/a", "Recoil delivers it to Skirmish AIs only (CLuaHandle has no FeatureMoved): lane A"),
    "Load": ("partial", "LuaHost::Load(files): no saved games; a table with open(name) stands in for the ZipFileReader"),
    "GamePaused": ("partial", "LuaHost::GamePaused entry point; nothing in the runner or net layer calls it yet"),
    "TeamChanged": ("partial", "LuaHost::TeamChanged entry point; nothing in the runner or net layer calls it yet"),
}

FILES = {
    "MoveCtrl": "sim/lua/src/api_movectrl.cpp", "terrain": "sim/lua/src/api_terrain.cpp",
}
TERRAIN = {"LevelHeightMap", "AdjustHeightMap", "RevertHeightMap", "AddHeightMap", "SetHeightMap", "SetHeightMapFunc",
           "LevelOriginalHeightMap", "AdjustOriginalHeightMap", "RevertOriginalHeightMap", "AddOriginalHeightMap",
           "SetOriginalHeightMap", "SetOriginalHeightMapFunc", "RebuildSmoothMesh", "LevelSmoothMesh", "AdjustSmoothMesh",
           "RevertSmoothMesh", "AddSmoothMesh", "SetSmoothMesh", "SetSmoothMeshFunc", "SetMapSquareTerrainType",
           "SetTerrainTypeData", "GetTerrainTypeData", "GetGroundOrigHeight", "SetSquareBuildingMask", "SetTidal", "SetWind",
           "TraceRayGroundInDirection", "TraceRayGroundBetweenPositions", "GetGrass", "AddGrass", "RemoveGrass",
           "AddObjectDecal", "RemoveObjectDecal"}
GAME = {"SetAlly", "AssignPlayerToTeam", "SetCheatingEnabled", "SetGodMode", "SetPlayerReadyState", "SetTeamStartPosition",
        "SetPlayerRulesParam", "SetNoPause", "SetUnitTooltip", "SetFeatureUseAirLos", "SetProjectileUseAirLos",
        "SetProjectileAlwaysVisible", "SetProjectileSpinAngle", "SetProjectileSpinSpeed", "SetProjectileSpinVec",
        "SetUnitTravel", "SetUnitFuel", "SetProjectileCEG", "GetGlobalLos", "AreHelperAIsEnabled", "FixedAllies",
        "GetPlayerRulesParam", "GetPlayerRulesParams", "GetMapStartPositions", "GetPlayerControlledUnit", "GetAllyTeamInfo",
        "GetCEGID", "GetUnitTooltip", "GetUnitTravel", "GetUnitFuel", "GetPathNodeCosts", "GetPathNodeCost"}
ROTATION = {"SetUnitRotation", "SetFeatureHeadingAndUpDir"}


def lane_rows():
    rows = []
    for line in open(INVENTORY, encoding="utf-8"):
        c = line.rstrip("\n").split("\t")
        if c[0] == "lua-callout" and (c[2].startswith("synced") or c[2] in ("MoveCtrl", "pathfinder")) and (c[4] == "stub" or c[8] == "lane-L"):
            rows.append(c)
        elif c[0] == "lua-callin" and c[2] == "synced" and (c[4] == "missing" or c[8] == "lane-L"):
            rows.append(c)
    return rows


def step_calls():
    """(probe, step number) -> names its text calls"""
    out = {}
    for fn in sorted(os.listdir(PROBES)):
        if not fn.endswith(".lua"):
            continue
        probe = fn[:-4]
        text = open(os.path.join(PROBES, fn), encoding="utf-8").read()
        at = text.find("steps = {")
        starts = [m.start() for m in re.finditer(r"\{ frame = \d+, run = function\(\)", text[at:])]
        for i, s in enumerate(starts):
            body = text[at + s: at + (starts[i + 1] if i + 1 < len(starts) else len(text))]
            out[(probe, str(i + 1))] = set(re.findall(r"(?:Spring|MC|Script|Spring\.MoveCtrl)\.(\w+)", body))
    return out


# Where a step differs, which of its values did and which functions they
# belong to (read from compare.txt, 2026-11-28): a function named here is judged
# by its values ("differs", or "unproven" where the difference is not its own:
# no projectile natively because UnitWeaponFire is lane W's), the step's other
# functions by the rest of the step. A differing value not listed here makes
# the whole step "probe-differs".
KEY_FUNCS = {
    ("game", "1"): {"allyInfo0": [("GetAllyTeamInfo", "probe-differs")], "ceg": [("GetCEGID", "probe-differs")],
                    "globalLos0": [("GetGlobalLos", "unproven")]},
    ("objects", "1"): {"planes": [("GetUnitsInPlanes", "unproven")]},
    ("objects", "3"): {"pAlly": [("GetProjectileAllyTeamID", "unproven")], "pGrav": [("GetProjectileGravity", "unproven")],
                       "pInt": [("SetProjectileIsIntercepted", "unproven")],
                       "proj": [("UnitWeaponFire", "unproven"), ("GetAllProjectiles", "unproven")]},
    ("terrain", "1"): {"grass": [("GetGrass", "probe-differs")]},
    ("terrain", "5"): {"grass": [("GetGrass", "probe-differs"), ("AddGrass", "probe-differs")],
                       "grass2": [("RemoveGrass", "probe-differs")]},
    ("terrain", "6"): {"meshRebuilt": [("RebuildSmoothMesh", "probe-differs")]},
    ("callins", "3"): {"seen": [("UnitConstructionDecayed", "unproven")]},
}


def compare_results(path):
    """(probe, step) -> EQUAL / DIFFER, and the differing value names of each step"""
    res, keys = {}, {}
    if not path or not os.path.exists(path):
        return res, keys
    current = None
    for line in open(path, encoding="utf-8"):
        m = re.match(r"(EQUAL|DIFFER)\s+(\S+) (\S+)", line)
        if m:
            current = (m.group(2), m.group(3))
            res[current] = m.group(1)
            keys[current] = set()
            continue
        m = re.match(r"    (\w*): Recoil", line)
        if m and current:
            keys[current].add(m.group(1))
        elif line.startswith("    only in") and current:
            keys[current].add("*")
    return res, keys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--compare", default=os.path.join(ROOT, "tmp/sim-oracle/luaprobe/lua_api_probe/compare.txt"))
    args = ap.parse_args()
    calls = step_calls()
    res, diffkeys = compare_results(args.compare)
    oracle_lines = {}
    probe_txt = os.path.join(os.path.dirname(args.compare), "oracle_probe.txt")
    native_txt = os.path.join(os.path.dirname(args.compare), "native_probe.txt")
    callin_seen = {}
    for path, side in ((probe_txt, "recoil"), (native_txt, "native")):
        if os.path.exists(path):
            for line in open(path, encoding="utf-8", errors="replace"):
                m = re.match(r"\S+ callin (\w+) ", line)
                if m:
                    callin_seen.setdefault(m.group(1), set()).add(side)
    out = ["# lane L (SIM-LUA) hand-read rows; written by sim/lua/oracle/lane_l_status.py",
           "category\tname\tscope\tstatus\toracle\tsim_file\tnote"]
    for c in lane_rows():
        cat, name, scope = c[0], c[1], c[2]
        status, note = NOTES.get(name, ("implemented", ""))
        if cat == "lua-callin":
            sim_file = "sim/lua/src/api_game.cpp"
            seen = callin_seen.get(name, set())
            if name == "UnitConstructionDecayed":
                # the only decaying unit in the probe is a factory's buildee that
                # Recoil keeps after Spring.DestroyUnit (ForcedKillUnit skips
                # CFactory::KillUnit) and the Sim kills with its factory: lane R
                oracle = "unproven"
            elif seen == {"recoil", "native"}:
                oracle = "probe"
            elif seen:
                oracle = "probe-differs"
            else:
                oracle = "unproven"
        else:
            if scope == "MoveCtrl":
                sim_file = FILES["MoveCtrl"]
            elif name in TERRAIN:
                sim_file = FILES["terrain"]
            elif name in GAME:
                sim_file = "sim/lua/src/api_game.cpp"
            elif name in ROTATION:
                sim_file = "sim/lua/src/api_rotation.cpp"
            else:
                sim_file = "sim/lua/src/api_objects.cpp"
            steps = [k for k, names in calls.items() if name in names]
            verdicts = []
            for k in steps:
                if k not in res:
                    continue
                if res[k] == "EQUAL":
                    verdicts.append("probe")
                    continue
                known = KEY_FUNCS.get(k, {})
                if diffkeys.get(k, set()) - set(known):
                    verdicts.append("probe-differs")
                    continue
                own = [v for key in diffkeys.get(k, set()) for (fn, v) in known.get(key, []) if fn == name]
                verdicts.append(own[0] if own else "probe")
            if not verdicts:
                oracle = "unproven"
            elif "probe-differs" in verdicts:
                oracle = "probe-differs"
            elif all(v == "probe" for v in verdicts):
                oracle = "probe"
            elif "probe" in verdicts:
                oracle = "probe"
            else:
                oracle = "unproven"
        if status in ("missing", "stub", "lane W"):
            oracle = "no"
        out.append("\t".join([cat, name, scope, status, oracle, sim_file, note]))
    with open(OUT, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    counts = {}
    for line in out[2:]:
        c = line.split("\t")
        counts[(c[3], c[4])] = counts.get((c[3], c[4]), 0) + 1
    for k in sorted(counts):
        print(k[0], k[1], counts[k])
    print("rows", len(out) - 2, "->", os.path.relpath(OUT, ROOT))


if __name__ == "__main__":
    main()
