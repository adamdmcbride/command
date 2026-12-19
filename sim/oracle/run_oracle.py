#!/usr/bin/env python3
"""Runs the BarSim oracle widget inside real Recoil + BAR (headless).

  run_oracle.py export
      Writes sim/data.nosync/defs.json (BAR's unit and move definitions as the
      engine resolved them) and sim/data.nosync/maps/<map>/ (corner heights,
      terrain types, feature positions, the metal map and the map's
      extractor radius, tidal strength and wind range) for the map in the
      start script.

  run_oracle.py trace <scenario.json> [--out DIR]
      Spawns the scenario's units in a real match, issues its orders and
      records a per-frame trace. Also writes native_scenario.json next to it:
      the same scenario pointed at the exported terrain and definitions, ready
      for sim/build.nosync/barsim_run. A scenario with "teams" is an economy
      scenario: team and unit resource rows are recorded, its team 0 entry
      sets BAR's start resources and storage, "alliedTeams": true puts team 1
      on team 0's side, "wind": "replay" copies the recorded wind strengths
      into the native scenario, "spectate": true records as a spectator, who
      can read the resources of teams that are not allied (enemy teams).

The engine runs as a separate process with its own private write directory
under tmp/sim-oracle/, the same way the Godot client launches it. Standard
library only.
"""
import argparse
import fcntl
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# UPSTREAM-SYNC: another oracle (scripts/upstream-sync.sh build-oracle), another game (a BAR
# checkout as games/*.sdd in BARSIM_ORACLE_DATA) and another output folder, by environment;
# unset, the corpus's Recoil 2026.06.08 with BAR test-30013 (sim/oracle/upstream_pins.json)
ENGINE = os.environ.get("BARSIM_ORACLE_ENGINE") or os.path.join(ROOT, "tmp/command-engine-2026.06.08-arm64-headless/spring-headless")
DATA_DIR = os.environ.get("BARSIM_ORACLE_DATA") or os.path.join(ROOT, "dist/Beyond All Reason Mac.app/Contents/Resources/data")
GAME = os.environ.get("BARSIM_ORACLE_GAME") or "Beyond All Reason test-30013-3ca00a0"
# BAR after test-30013 (2026-11, luaui/barwidgets.lua) sandboxes user widgets: writes only
# under LuaUI/Config/ and LuaUI/Widgets/, reads only under LuaUI/, and a widget that
# allocates more than 256 MB in one call is turned off. The oracle widget then comes in a
# mutator archive of the session (games/barsim_oracle.sdd, depending on the game): a game
# archive's widget is not sandboxed. test-30013 keeps the user widget.
SANDBOXED = GAME != "Beyond All Reason test-30013-3ca00a0"
MUTATOR = "BarSim Oracle Mutator 1"
STARTSCRIPT = os.path.join(ROOT, "scenarios/command/angel_crossing_cortex/startscript.txt")
# the same match with a second, uncontrolled team that is not allied to the first
STARTSCRIPT_TWO_TEAMS = os.path.join(ROOT, "sim/oracle/startscript_two_teams.txt")
WIDGET = os.path.join(ROOT, "sim/oracle/barsim_oracle.lua")
DENY_CONFIG = os.path.join(ROOT, "godot/bridge/command_engine_luaui/godot_bridge_widget_config_v1.lua")
# (BARSIM_ORACLE_RUNS: another session folder with its own engine lock; BARSIM_ORACLE_SLOTS:
# how many engines may run at once there, one lock file each; 1 by default)
RUNS = os.environ.get("BARSIM_ORACLE_RUNS") or os.path.join(ROOT, "tmp/sim-oracle")
SLOTS = max(1, int(os.environ.get("BARSIM_ORACLE_SLOTS") or 1))
DATA_OUT = os.environ.get("BARSIM_DATA_OUT") or os.path.join(ROOT, "sim/data.nosync")
# the map archives read for mapinfo.lua and the feature placer (a worktree without data/: the
# oracle's own maps folder)
MAPS_DIR = os.path.join(ROOT, "data/maps") if os.path.isdir(os.path.join(ROOT, "data/maps")) else os.path.join(DATA_DIR, "maps")


def lua_value(value, indent=0):
    """Serialises JSON-like data as a Lua table literal."""
    pad = "\t" * indent
    if value is None:
        return "nil"
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (int, float)):
        return repr(value)
    if isinstance(value, str):
        return json.dumps(value)
    if isinstance(value, list):
        return "{\n" + "".join(f"{pad}\t{lua_value(v, indent + 1)},\n" for v in value) + pad + "}"
    if isinstance(value, dict):
        return "{\n" + "".join(f"{pad}\t[{json.dumps(str(k))}] = {lua_value(v, indent + 1)},\n" for k, v in value.items()) + pad + "}"
    raise TypeError(type(value))


# Game folders (.sdd) put beside BAR for a run, such as a faction that depends on it
# (export_variant.py --game): copied into the session, whose games/ Recoil also scans.
GAMES = []


def game_name(folder):
    """A game folder's archive name, as Recoil makes it: its modinfo name and version."""
    text = open(os.path.join(folder, "modinfo.lua"), encoding="utf-8").read()
    name = re.search(r"\bname\s*=\s*\"([^\"]*)\"", text)
    version = re.search(r"\bversion\s*=\s*\"([^\"]*)\"", text)
    if not name:
        raise SystemExit("no name in " + os.path.join(folder, "modinfo.lua"))
    return name.group(1) + (" " + version.group(1) if version and version.group(1) else "")


def game_widget_names():
    """The names (GetInfo) of the widgets in the oracle's game archives, when the
    game is a folder (games/*.sdd in DATA_DIR, and the GAMES put beside it); none
    for a packed game."""
    names = []
    games_dir = os.path.join(DATA_DIR, "games")
    folders = [os.path.join(games_dir, g) for g in sorted(os.listdir(games_dir))] if os.path.isdir(games_dir) else []
    for game in folders + list(GAMES):
        widgets = os.path.join(game, "luaui", "Widgets")
        for folder, _, files in os.walk(widgets):
            for name in files:
                if not name.endswith(".lua"):
                    continue
                with open(os.path.join(folder, name), encoding="utf-8", errors="replace") as f:
                    m = re.search(r'GetInfo\s*\(\s*\)\s*return\s*\{.*?\bname\s*=\s*"((?:[^"\\]|\\.)*)"', f.read(), re.S)
                if m:
                    names.append(m.group(1))
    return names


def prepare_session(mode, scenario=None, settings=()):
    session = os.path.join(RUNS, f"{mode}-{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}")
    os.makedirs(os.path.join(session, "LuaUI/Widgets"))
    for folder in GAMES:
        shutil.copytree(folder, os.path.join(session, "games", os.path.basename(os.path.normpath(folder))))
    os.makedirs(os.path.join(session, "LuaUI/Config"))
    if SANDBOXED:
        root = os.path.join(session, "games", "barsim_oracle.sdd")
        os.makedirs(os.path.join(root, "LuaUI", "Widgets"))
        with open(os.path.join(root, "modinfo.lua"), "w", encoding="utf-8") as f:
            f.write("return {\n\tname = 'BarSim Oracle Mutator', shortname = 'BSOM', version = '1',\n"
                    f"\tmutator = '1', modtype = 1, depend = {{ {json.dumps(GAME)} }},\n}}\n")
        shutil.copyfile(WIDGET, os.path.join(root, "LuaUI", "Widgets", "barsim_oracle.lua"))
    else:
        shutil.copyfile(WIDGET, os.path.join(session, "LuaUI/Widgets/barsim_oracle.lua"))

    # BAR auto-enables its own widgets unless told otherwise; reuse the pinned
    # deny-by-name list and enable only the oracle widget.
    config = open(DENY_CONFIG, encoding="utf-8").read()
    # The pinned list names test-30013's widgets. A later BAR adds widgets that are
    # enabled by default, and some give orders the scenario does not record
    # (master: "Auto Repair Idle Builders", "BombersDefaultHoldFire"). So every
    # widget of the game's own archive is turned off by name as well.
    denied = set(re.findall(r'\["((?:[^"\\]|\\.)*)"\]\s*=', config))
    extra = sorted(set(game_widget_names()) - denied - {"BarSim Oracle"})
    config, count = re.subn(r"order\s*=\s*\{", 'order = {\n\t\t["BarSim Oracle"] = 1,'
                            + "".join(f'\n\t\t["{name}"] = 0,' for name in extra), config, count=1)
    if count != 1:
        raise SystemExit("could not patch the widget order table")
    with open(os.path.join(session, "LuaUI/Config/BYAR.lua"), "w", encoding="utf-8") as f:
        f.write(config)

    with open(os.path.join(session, "springsettings.cfg"), "w", encoding="utf-8") as f:
        f.write("\n".join([
            "LuaSocketEnabled = 0",
            "TCPAllowConnect =",
            "TCPAllowListen =",
            "UDPAllowConnect =",
            "UDPAllowListen =",
            "LuaAutoEnableUserWidgets = 1",
            f"BarSimOracleMode = {mode}",
            "ServerRecordDemos = 0",
            "DemoFromDemo = 0",
            "ThreadPinPolicy = 0",
            *settings,
            "",
        ]))

    if scenario is not None:
        with open(os.path.join(session, "barsim_scenario.lua"), "w", encoding="utf-8") as f:
            f.write("return " + lua_value(scenario) + "\n")
    return session


def take_engine_slot():
    """An open, locked lock file: engine.lock (SLOTS 1), else the first free engine-<n>.lock."""
    if SLOTS == 1:
        lock = open(os.path.join(RUNS, "engine.lock"), "w")
        fcntl.flock(lock, fcntl.LOCK_EX)
        return lock
    while True:
        for n in range(SLOTS):
            lock = open(os.path.join(RUNS, f"engine-{n}.lock"), "w")
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                return lock
            except BlockingIOError:
                lock.close()
        time.sleep(1)


def run_engine(session, timeout, startscript=STARTSCRIPT):
    for path in (ENGINE, DATA_DIR, startscript):
        if not os.path.exists(path):
            raise SystemExit(f"missing: {path}")
    if SANDBOXED:
        # (the start script names the game: the session's copy names the mutator over
        # BARSIM_ORACLE_GAME; BAR keeps its widget list per short name)
        text = open(startscript, encoding="utf-8").read()
        text, count = re.subn(r"(?mi)^(\s*gametype\s*=)[^;]*;", lambda m: m.group(1) + MUTATOR + ";", text)
        cfg = os.path.join(session, "LuaUI", "Config")
        if os.path.exists(os.path.join(cfg, "BYAR.lua")):
            shutil.copyfile(os.path.join(cfg, "BYAR.lua"), os.path.join(cfg, "BSOM.lua"))
        if count == 0:
            raise SystemExit(f"the start script has no gametype: {startscript}")
        startscript = os.path.join(session, "startscript.txt")
        with open(startscript, "w", encoding="utf-8") as f:
            f.write(text)
    args = [ENGINE, "--config", os.path.join(session, "springsettings.cfg"), "--write-dir", session,
            "--isolation", "--isolation-dir", DATA_DIR, "--only-local", startscript]
    log_path = os.path.join(session, "engine.log")
    out = os.path.join(session, "barsim_out")
    # one engine at a time: two recordings running together disturb each other
    os.makedirs(RUNS, exist_ok=True)
    with take_engine_slot() as lock, open(log_path, "wb") as log:
        proc = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT, cwd=session, start_new_session=True)
        deadline = time.time() + timeout
        finished_at = None
        try:
            while proc.poll() is None:
                if finished_at is None and os.path.exists(os.path.join(out, "done.txt")):
                    finished_at = time.time()
                # the widget asks the engine to quit; give it a moment, then insist
                if finished_at is not None and time.time() > finished_at + 20:
                    break
                if time.time() > deadline:
                    break
                time.sleep(0.5)
        finally:
            if proc.poll() is None:
                os.killpg(proc.pid, signal.SIGTERM)
                try:
                    proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    os.killpg(proc.pid, signal.SIGKILL)
                    proc.wait()
    if os.path.exists(os.path.join(out, "error.txt")):
        raise SystemExit("oracle widget reported: " + open(os.path.join(out, "error.txt")).read().strip() + f"\nlog: {log_path}")
    if not os.path.exists(os.path.join(out, "done.txt")):
        tail = subprocess.run(["tail", "-25", log_path], capture_output=True, text=True).stdout
        raise SystemExit(f"oracle run did not finish within {timeout}s\nlog: {log_path}\n{tail}")
    return out


def map_slug(name):
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")


def feature_creation_order(map_name, features):
    """The order the map created its features in. BAR maps place them with a
    gadget that walks mapconfig/featureplacer/set.lua; the pathfinder's result
    depends on that order, and feature ids do not reveal it. Returns the
    features re-ordered, or None when the list cannot be read or matched."""
    stem = map_slug(map_name)
    archive = None
    maps_dir = MAPS_DIR
    for name in sorted(os.listdir(maps_dir)) if os.path.isdir(maps_dir) else []:
        if name.endswith(".sd7") and map_slug(os.path.splitext(name)[0]) == stem:
            archive = os.path.join(maps_dir, name)
    if archive is None or shutil.which("7z") is None:
        return None
    listing = subprocess.run(["7z", "x", "-so", archive, "mapconfig/featureplacer/set.lua"], capture_output=True)
    if listing.returncode != 0:
        return None
    entries = re.findall(r'\{\s*name\s*=\s*"([^"]+)"\s*,\s*x\s*=\s*(-?[\d.]+)\s*,\s*z\s*=\s*(-?[\d.]+)', listing.stdout.decode("utf-8", "replace"))
    by_key = {}
    for f in features:
        by_key.setdefault((f["def"].lower(), round(float(f["x"])), round(float(f["z"]))), []).append(f)
    ordered = []
    for name, x, z in entries:
        bucket = by_key.get((name.lower(), round(float(x)), round(float(z))))
        if bucket:
            ordered.append(bucket.pop(0))
    if len(ordered) != len(features):
        return None
    return ordered


def map_gravity(value):
    """The map's own gravity from Game.gravity, which is it divided by 900 and
    multiplied by 900 again in floats (70 comes out as 70.0000076)."""
    near = round(value, 2)
    return near if abs(value - near) < 1e-4 else value


def smf_feature_order(map_name, features):
    """The features in the order of the map's SMF file (CFeatureHandler::
    LoadFeaturesFromMap), or None when the file does not hold exactly them."""
    import struct
    stem = map_slug(map_name)
    maps_dir = MAPS_DIR
    archive = next((os.path.join(maps_dir, n) for n in sorted(os.listdir(maps_dir) if os.path.isdir(maps_dir) else [])
                    if n.endswith(".sd7") and map_slug(os.path.splitext(n)[0]) == stem), None)
    if archive is None or shutil.which("bsdtar") is None:
        return None
    names = subprocess.run(["bsdtar", "-tf", archive], capture_output=True, text=True).stdout.splitlines()
    smf_name = next((n for n in names if n.lower().endswith(".smf")), None)
    if smf_name is None:
        return None
    smf = subprocess.run(["bsdtar", "-xOf", archive, smf_name], capture_output=True).stdout
    feature_ptr = struct.unpack("<16s7i2f7i", smf[:80])[15]
    num_types, count = struct.unpack_from("<2i", smf, feature_ptr)
    at = feature_ptr + 8
    types = []
    for _ in range(num_types):
        end = smf.index(b"\0", at)
        types.append(smf[at:end].decode("latin-1"))
        at = end + 1
    by_key = {}
    for f in features:
        by_key.setdefault((f["def"].lower(), round(float(f["x"])), round(float(f["z"]))), []).append(f)
    ordered = []
    for n in range(count):
        kind, x, _y, z, _rotation, _size = struct.unpack_from("<i5f", smf, at + n * 24)
        bucket = by_key.get((types[kind].lower(), round(x), round(z)))
        if bucket:
            ordered.append(bucket.pop(0))
    return ordered if len(ordered) == len(features) else None


def map_hardness(map_name):
    """(maphardness, [hardness of each terrain type]) from the map archive's
    mapinfo.lua: how deep explosions dig (CBasicMapDamage). None when it
    cannot be read."""
    stem = map_slug(map_name)
    maps_dir = MAPS_DIR
    if not os.path.isdir(maps_dir) or shutil.which("7z") is None:
        return None
    for name in sorted(os.listdir(maps_dir)):
        if name.endswith(".sd7") and map_slug(os.path.splitext(name)[0]) == stem:
            text = subprocess.run(["7z", "x", "-so", os.path.join(maps_dir, name), "mapinfo.lua"], capture_output=True).stdout.decode("utf-8", "replace")
            match = re.search(r"(?im)^\s*maphardness\s*=\s*([\d.]+)", text)
            types = {}
            block = re.search(r"(?is)terrainTypes\s*=\s*\{(.*)", text)
            if block:
                for entry in re.finditer(r"(?is)\[(\d+)\]\s*=\s*\{(.*?)moveSpeeds", block.group(1)):
                    hard = re.search(r"(?i)hardness\s*=\s*([\d.]+)", entry.group(2))
                    types[int(entry.group(1))] = float(hard.group(1)) if hard else 1.0
            return (float(match.group(1)) if match else 100.0, [types.get(i, 1.0) for i in range(max(types) + 1)] if types else [])
    return None


def add_map_hardness(info):
    """Writes the map's crater hardness into an exported map.json's dict: "hardness"
    (mapinfo maphardness) and each terrain type's "hardness". barsim_run takes them
    when a scenario carries none. False when mapinfo.lua cannot be read."""
    hardness = map_hardness(info["mapName"])
    if hardness is None:
        return False
    info["hardness"] = hardness[0]
    types = info.setdefault("terrainTypes", [])
    for i, value in enumerate(hardness[1]):
        while len(types) <= i:
            types.append({"index": len(types), "tank": 1, "kbot": 1, "hover": 1, "ship": 1})
        types[i]["hardness"] = value
    return True


def map_max_metal(map_name):
    """maxMetal from the map archive's mapinfo.lua: the step of the engine's
    metal map (a byte per square times this). None when it cannot be read."""
    stem = map_slug(map_name)
    maps_dir = MAPS_DIR
    if not os.path.isdir(maps_dir) or shutil.which("7z") is None:
        return None
    for name in sorted(os.listdir(maps_dir)):
        if name.endswith(".sd7") and map_slug(os.path.splitext(name)[0]) == stem:
            text = subprocess.run(["7z", "x", "-so", os.path.join(maps_dir, name), "mapinfo.lua"], capture_output=True).stdout.decode("utf-8", "replace")
            match = re.search(r"(?im)^\s*maxmetal\s*=\s*([\d.]+)", text)
            return float(match.group(1)) if match else None
    return None


def cmd_export(args):
    session = prepare_session("export")
    out = run_engine(session, args.timeout)
    os.makedirs(DATA_OUT, exist_ok=True)
    shutil.copyfile(os.path.join(out, "defs.json"), os.path.join(DATA_OUT, "defs.json"))
    shutil.copyfile(os.path.join(out, "feature_defs.json"), os.path.join(DATA_OUT, "feature_defs.json"))
    # weapons, armor classes, hit volumes and the rest of what combat reads
    if os.path.exists(os.path.join(out, "combat_defs.json")):
        shutil.copyfile(os.path.join(out, "combat_defs.json"), os.path.join(DATA_OUT, "combat_defs.json"))
        combat = json.load(open(os.path.join(DATA_OUT, "combat_defs.json")))
        print(f"combat: {len(combat['armorTypes'])} armor classes, {len(combat['weaponDefs'])} weapon defs, "
              f"{sum(1 for u in combat['units'] if u['weapons'])} armed unit defs -> {os.path.relpath(os.path.join(DATA_OUT, 'combat_defs.json'), ROOT)}")
    # what the definitions say about flying (export_air_defs.py)
    if os.path.exists(os.path.join(DATA_OUT, "lua/lua_unitdefs.json")):
        subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "export_air_defs.py")], check=True)
    else:
        print("WARNING: no lua/lua_unitdefs.json: the flying definitions have no air fields (run export_air_defs.py later)")
    info = json.load(open(os.path.join(out, "map.json")))
    map_dir = os.path.join(DATA_OUT, "maps", map_slug(info["mapName"]))
    os.makedirs(map_dir, exist_ok=True)
    for name in ("heights.f32", "types.u8"):
        shutil.copyfile(os.path.join(out, name), os.path.join(map_dir, name))
    # the metal map (amount per metal square, float32) for extractors
    if os.path.exists(os.path.join(out, "metal.f32")):
        shutil.copyfile(os.path.join(out, "metal.f32"), os.path.join(map_dir, "metal.f32"))
        metal_size = os.path.getsize(os.path.join(map_dir, "metal.f32"))
        print(f"metal: {info.get('metalSquares', 0)} squares with metal, {metal_size} bytes "
              f"(expected {(info['mapx'] // 2) * (info['mapy'] // 2) * 4}), extractor radius {info.get('extractorRadius')}, "
              f"tidal {info.get('tidalStrength')}, wind {info.get('windMin')}..{info.get('windMax')}")
    # the step of the engine's metal map (mapinfo.lua; Sim::SetMaxMetal)
    max_metal = map_max_metal(info["mapName"])
    if max_metal is not None:
        info["maxMetal"] = max_metal
    add_map_hardness(info)
    ordered = feature_creation_order(info["mapName"], info["features"])
    info["featureOrder"] = "map_creation_order" if ordered is not None else "by_id"
    if ordered is not None:
        info["features"] = ordered
    with open(os.path.join(map_dir, "map.json"), "w") as f:
        json.dump(info, f)
    defs = json.load(open(os.path.join(DATA_OUT, "defs.json")))
    mobile = sum(1 for u in defs["unitDefs"] if u.get("moveDef"))
    expected = (info["mapx"] + 1) * (info["mapy"] + 1) * 4
    actual = os.path.getsize(os.path.join(map_dir, "heights.f32"))
    print(f"defs: {len(defs['unitDefs'])} unit defs ({mobile} with a ground move class), {len(defs['moveDefs'])} move defs -> {os.path.relpath(os.path.join(DATA_OUT, 'defs.json'), ROOT)}")
    print(f"map:  {info['mapName']} {info['mapx']}x{info['mapy']} squares, {len(info['features'])} features, heights {actual} bytes (expected {expected}) -> {os.path.relpath(map_dir, ROOT)}")
    print(f"feature order: {info['featureOrder']}")
    print(f"run:  {os.path.relpath(session, ROOT)}")
    return 0 if actual == expected else 1


# Recoil hands out unit ids in the order of a permutation it draws from its
# synced random numbers when the unit handler starts. With the start scripts'
# fixedrngseed=1, BAR test-30013's definition files have drawn 396 numbers by
# then (found by matching the ids of the first recorded units; it is a
# property of the game version, not of a scenario).
UNIT_ID_POOL = {"seed": 1, "skip": int(os.environ.get("BARSIM_UNIT_ID_SKIP") or 396)}
# UPSTREAM-SYNC: BARSIM_UNIT_ID_SKIP is that count for another game version (BAR master
# e2e195430: sim/oracle/find_unit_id_skip.py); BARSIM_NATIVE_ENGINE names the Recoil version the
# native replay follows (barsim_run --engine; "master", "2026.11.06", ...), written into the
# native scenario as "engine"
NATIVE_ENGINE = os.environ.get("BARSIM_NATIVE_ENGINE") or ""
# how far above the ground the maps' feature placer gadget creates features
# (LuaGaia/Gadgets/FP_featureplacer.lua in the map archive)
FEATURE_PLACER_DROP = 5.0
CONSTRUCTION_ORDERS = ("build", "repair", "reclaim", "guard")
FACTORY_ORDERS = ("produce",)
COMBAT_ORDERS = ("selfd", "attack", "manualfire")


TEAM_ROW_FIELDS = ("", "Storage", "Pull", "Income", "Expense", "Share", "Sent", "Received", "Excess")


def economy_startscript(session, base, team, max_units=None, restrict=None):
    """The start script with BAR's start resources and storage set from the
    scenario's team 0 (game_team_resources.lua reads these mod options; it
    never sets storage below 1000, the start amount or the commander's own).
    `max_units` is the engine's MaxUnits mod option (units per team),
    `restrict` {unit name: limit} its [RESTRICT] section (how many of a
    definition a team may have)."""
    text = open(base, encoding="utf-8").read()
    options = {
        "startmetal": team.get("metal"), "startenergy": team.get("energy"),
        "startmetalstorage": team.get("metalStorage"), "startenergystorage": team.get("energyStorage"),
        "maxunits": max_units,
    }
    if restrict:
        section = "\t[restrict]\n\t{\n" + "".join(f"\t\tunit{i}={name};\n\t\tlimit{i}={limit};\n" for i, (name, limit) in enumerate(restrict.items())) + "\t}\n\n"
        text, count = re.subn(r"(\[modoptions\])", lambda m: section.lstrip("\t") + "\t" + m.group(1), text, count=1)
        text, count2 = re.subn(r"(?m)^(\s*)numteams=", lambda m: f"{m.group(1)}numrestrictions={len(restrict)};\n{m.group(1)}numteams=", text, count=1)
        if count != 1 or count2 != 1:
            raise SystemExit("could not add unit restrictions to the start script")
    for key, value in options.items():
        if value is None:
            continue
        line = f"{key}={value:g};"
        text, count = re.subn(rf"(?m)^(\s*){key}=[^;]*;", lambda m: m.group(1) + line, text)
        if count == 0:
            text, count = re.subn(r"(\[modoptions\]\s*\{\n)", lambda m: m.group(1) + "\t\t" + line + "\n", text, count=1)
            if count != 1:
                raise SystemExit("start script has no [modoptions] section")
    path = os.path.join(session, "startscript.txt")
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
    return path


def variant_options(scenario):
    """The mod options of the scenario's "variant" (export_variant.py)."""
    if not scenario.get("variant"):
        return {}
    return json.load(open(os.path.join(DATA_OUT, "variants", scenario["variant"], "variant.json")))["modOptions"]


def match_startscript(session, scenario):
    """A start script written from the scenario's "matchTeams" (a real match:
    [{"team", "side", "ai": AI short name or absent, "aiVersion", "aiOptions":
    a native AI's version and options}], each team in an ally
    team of its own, start positions the map's). The one player leads every
    team; "spectator": true makes him a spectator (who then sees every team),
    otherwise he plays the first team without an AI. Lua AIs are [aiN]
    sections, as a lobby writes them (ExternalAI/SkirmishAIHandler: a short
    name listed in the game's LuaAI.lua is a Lua AI)."""
    teams = scenario["matchTeams"]
    spectator = bool(scenario.get("spectator"))
    human = next((t["team"] for t in teams if not t.get("ai")), None)
    if not spectator and human is None:
        raise SystemExit("matchTeams: a playing recorder needs a team without an AI")
    options = {"minimalsetup": 1, "startmetal": 1000, "startenergy": 1000}
    options.update(variant_options(scenario))
    options.update(scenario.get("modOptions", {}))
    out = ["[game]", "{", "\t[player0]", "\t{", "\t\tname=UnnamedPlayer;", f"\t\tteam={teams[0]['team'] if spectator else human};",
           f"\t\tspectator={1 if spectator else 0};", "\t}", ""]
    for t in teams:
        out += [f"\t[team{t['team']}]", "\t{", f"\t\tallyteam={t.get('allyTeam', t['team'])};", "\t\tteamleader=0;", f"\t\tside={t.get('side', 'Cortex')};", "\t}", ""]
    for i, t in enumerate(t for t in teams if t.get("ai")):
        # a native (C/C++) AI also names its version and may carry options
        # ("aiVersion", "aiOptions"); a Lua AI has neither, and its section
        # stays as it was
        section = [f"\t[ai{i}]", "\t{", f"\t\tname={t['ai']};", f"\t\tshortname={t['ai']};", f"\t\tteam={t['team']};", "\t\thost=0;"]
        if t.get("aiVersion"):
            section.append(f"\t\tversion={t['aiVersion']};")
        if t.get("aiOptions"):
            section += ["\t\t[options]", "\t\t{"] + [f"\t\t\t{k}={v};" for k, v in t["aiOptions"].items()] + ["\t\t}"]
        out += section + ["\t}", ""]
    ally_teams = sorted({t.get("allyTeam", t["team"]) for t in teams})
    for ally in ally_teams:
        out += [f"\t[allyteam{ally}]", "\t{", "\t\tnumallies=0;", "\t}", ""]
    out += ["\t[modoptions]", "\t{"] + [f"\t\t{k}={v};" for k, v in options.items()] + ["\t}", ""]
    out += [f"\tgametype={GAME};", f"\tmapname={scenario.get('mapName', 'Angel Crossing 1.4')};", "\tmyplayername=UnnamedPlayer;", "\tishost=1;",
            f"\tfixedrngseed={scenario.get('seed', 1)};", "\tnumplayers=1;", f"\tnumteams={len(teams)};", f"\tnumallyteams={len(ally_teams)};", "\trecorddemo=0;", "}", ""]
    path = os.path.join(session, "startscript_match.txt")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    return path


def cmd_trace(args):
    scenario = json.load(open(args.scenario))
    if scenario.get("schema") != "barsim.scenario.v1":
        raise SystemExit("scenario: expected schema barsim.scenario.v1")
    for unit in scenario["units"]:
        if unit.get("heading", 0) != 0:
            raise SystemExit("oracle scenarios must spawn units with heading 0 (the engine's default facing)")
    # Economy scenarios ("teams" or "economy"): team and unit resource rows are
    # recorded, and scenario frame 0 is put right after a team update.
    economy = bool(scenario.get("teams") or scenario.get("economy"))
    spec = {"frames": scenario["frames"], "units": scenario["units"], "orders": scenario.get("orders", [])}
    if economy:
        spec["economy"] = True
    # "pieces": also record every unit piece's matrix per frame (unit scripts)
    if scenario.get("pieces"):
        spec["pieces"] = True
    # Construction: creation and death events, a row per created unit, builder
    # state, reclaimed features, watched terrain heights.
    construction = bool(scenario.get("construction")) or any(o.get("cmd") in CONSTRUCTION_ORDERS for o in scenario.get("orders", []))
    # Factories: also rows for factories and for the units they make (which
    # are then traced like the scenario's own units, as 1000 + creation order).
    factories = bool(scenario.get("factories")) or any(o.get("cmd") in FACTORY_ORDERS for o in scenario.get("orders", []))
    if factories:
        construction = True
        spec["factories"] = True
        if scenario.get("debugMove"):
            spec["debugMove"] = True
    # Combat: health and paralysis per unit, watched and new features with
    # health and velocity, every projectile; with the construction rows
    # (creation and death events).
    combat = bool(scenario.get("combat")) or any(o.get("cmd") in COMBAT_ORDERS for o in scenario.get("orders", []))
    # "los": true, or {"grid": [x0, z0, x1, z1, step]}: the match keeps its fog
    # of war (the widget does not ask for /globallos) and the trace gets the
    # line-of-sight rows (losRows in the widget); record with "spectate"
    if scenario.get("los"):
        spec["los"] = scenario["los"]
    if combat:
        construction = True
        spec["combat"] = True
        if scenario.get("featureWatch"):
            spec["featureWatch"] = scenario["featureWatch"]
    if construction:
        spec["construction"] = True
        if scenario.get("heightWatch"):
            spec["heightWatch"] = scenario["heightWatch"]
    # "queues": also a row per unit with its move state, repeat state and
    # queued order ids
    if scenario.get("queues"):
        spec["queues"] = True
    # "unitProbes": [[x, z, radius], ...]: Spring.GetUnitsInCylinder around each
    # ("qp" rows), for finding a difference in the quad field's order
    if scenario.get("unitProbes"):
        spec["unitProbes"] = scenario["unitProbes"]
    # "air": a row per aircraft (airRows in the widget); "smoothMesh":
    # {"frames": [...], "offset": [x, z]} dumps Spring.GetSmoothMeshHeight
    # "probe": "return ..." is a debugging chunk whose result is in every row
    for key in ("air", "airProbe", "smoothMesh", "probe", "transports", "untilGameOver"):
        if scenario.get(key):
            spec[key] = scenario[key]
    # "fromStart": scenario frame 0 is the first frame of the match (nothing is
    # given, every unit is a "startUnit"); "matchTeams": the teams of a real
    # match, Lua AIs among them (match_startscript)
    if scenario.get("fromStart"):
        spec["fromStart"] = True
        if any(not u.get("startUnit") for u in scenario["units"]):
            raise SystemExit("fromStart: every unit must be a startUnit")
    # "--reuse-run SESSION": the engine already ran this scenario in SESSION (a
    # "run:" line of an earlier trace); only the native scenario is made again,
    # e.g. after a map export was corrected
    session = os.path.abspath(args.reuse_run) if args.reuse_run else prepare_session("trace", spec)
    two_teams = any(unit.get("team", 0) != 0 for unit in scenario["units"])
    allowed_teams = (1, 2) if scenario.get("spectate") else (0, 1)
    if scenario.get("matchTeams"):
        allowed_teams = tuple(t["team"] for t in scenario["matchTeams"])
    if any(unit.get("team", 0) not in allowed_teams for unit in scenario["units"]):
        raise SystemExit(f"this scenario can use teams {allowed_teams} only (\"spectate\": teams 1 and 2, otherwise 0 and 1)")
    startscript = STARTSCRIPT_TWO_TEAMS if two_teams else STARTSCRIPT
    if scenario.get("alliedTeams"):
        # the two-team match with team 1 on team 0's side: excess resources
        # then flow between them at every team update
        text = open(STARTSCRIPT_TWO_TEAMS, encoding="utf-8").read()
        text, count = re.subn(r"(\[team1\]\s*\{\s*allyteam=)1;", r"\g<1>0;", text)
        if count != 1:
            raise SystemExit("could not make team 1 an ally in the start script")
        startscript = os.path.join(session, "startscript_allied.txt")
        with open(startscript, "w", encoding="utf-8") as f:
            f.write(text)
    if scenario.get("spectate"):
        # The recording player watches instead of playing: a spectator reads
        # every team's resources (Spring.GetTeamResources answers a player for
        # allied teams only), and with god mode still orders the units. The
        # spectator's own team 0 may not have units (the engine gives it a
        # unit limit of 0), so the match gets a third team and the scenario
        # uses teams 1 and 2, which are enemies of each other.
        text = open(STARTSCRIPT_TWO_TEAMS, encoding="utf-8").read()
        text, count = re.subn(r"(\[player0\]\s*\{[^}]*?spectator=)0;", r"\g<1>1;", text, flags=re.S)
        text, count2 = re.subn(r"(\[allyteam0\])", "[team2]\n\t{\n\t\tallyteam=2;\n\t\tteamleader=0;\n\t\tside=Cortex;\n\t}\n\t[allyteam2]\n\t{\n\t\tnumallies=0;\n\t}\n\t\\1", text, count=1)
        text, count3 = re.subn(r"numteams=2;", "numteams=3;", text)
        text, count4 = re.subn(r"numallyteams=2;", "numallyteams=3;", text)
        if (count, count2, count3, count4) != (1, 1, 1, 1):
            raise SystemExit("could not make the spectator start script")
        startscript = os.path.join(session, "startscript_spectator.txt")
        with open(startscript, "w", encoding="utf-8") as f:
            f.write(text)
    # (the start options are the match's, not one team's: the first entry sets them)
    team0 = next((t for t in scenario.get("teams", []) if t.get("team", 0) == 0), None) or next(iter(scenario.get("teams", [])), None)
    if scenario.get("matchTeams"):
        startscript = match_startscript(session, scenario)
        team0 = None
    if team0 is not None:
        # "maxUnits" (units per team) and "restrict" ({definition: limit}) are
        # the engine's own limits, set in the start script
        startscript = economy_startscript(session, startscript, team0, scenario.get("maxUnits"), scenario.get("restrict"))
    if scenario.get("variant") and not scenario.get("matchTeams"):
        # a scenario on the plain start script with a variant's units: its mod
        # options go into the script (and to the native run's Lua)
        text = open(startscript, encoding="utf-8").read()
        lines = "".join(f"\t\t{key}={value};\n" for key, value in variant_options(scenario).items())
        text, count = re.subn(r"(\[modoptions\]\s*\{\n)", lambda m: m.group(1) + lines, text, count=1)
        if count != 1:
            raise SystemExit("start script has no [modoptions] section")
        startscript = os.path.join(session, "startscript_variant.txt")
        with open(startscript, "w", encoding="utf-8") as f:
            f.write(text)
    # "mapOptions": the map's own options (its mapconfig/mapinfo Lua reads them),
    # e.g. {"waterdamage": "1"}: Angel Crossing's acid water, water.damage = 50
    if scenario.get("mapOptions"):
        text = open(startscript, encoding="utf-8").read()
        lines = "".join(f"\t\t{key}={value};\n" for key, value in scenario["mapOptions"].items())
        text, count = re.subn(r"(?i)(\[mapoptions\]\s*\{\n)", lambda m: m.group(1) + lines, text, count=1)
        if count != 1:
            text, count = re.subn(r"(?i)(\[modoptions\])", lambda m: "[mapoptions]\n\t{\n" + lines + "\t}\n\t" + m.group(1), text, count=1)
        if count != 1:
            raise SystemExit("start script has neither a [mapoptions] nor a [modoptions] section")
        startscript = os.path.join(session, "startscript_mapoptions.txt")
        with open(startscript, "w", encoding="utf-8") as f:
            f.write(text)
    # "demo": the engine's own demo of the match (demo_to_scenario.py reads it)
    if scenario.get("demo"):
        text = open(startscript, encoding="utf-8").read()
        text = re.sub(r"(?mi)^\s*recorddemo\s*=[^;]*;[^\n]*\n", "", text)
        text, count = re.subn(r"(?i)(\[game\]\s*\{\n)", r"\1\trecorddemo=1;\n", text, count=1)
        if count != 1:
            raise SystemExit("start script has no [game] section")
        startscript = os.path.join(session, "startscript_demo.txt")
        with open(startscript, "w", encoding="utf-8") as f:
            f.write(text)
    # "demoFile": the engine plays this demo (a real match, or one recorded with
    # "demo") instead of a match of its own; the widget watches. "fromStart" and
    # "spectator" must be set; the native run then comes from demo.py scenario.
    if scenario.get("demoFile"):
        if not scenario.get("fromStart") or not scenario.get("spectator") or scenario.get("orders"):
            raise SystemExit("demoFile: needs fromStart and spectator, and no orders")
        startscript = os.path.join(session, "replayed.sdfz")
        shutil.copyfile(os.path.join(os.path.dirname(os.path.abspath(args.scenario)), scenario["demoFile"]), startscript)
    if args.reuse_run:
        out = os.path.join(session, "barsim_out")
        if not os.path.exists(os.path.join(out, "trace.jsonl")):
            raise SystemExit(f"--reuse-run: no trace in {out}")
    else:
        out = run_engine(session, args.timeout, startscript)

    dest = args.out or os.path.join(RUNS, "traces", os.path.splitext(os.path.basename(args.scenario))[0])
    os.makedirs(dest, exist_ok=True)
    shutil.copyfile(os.path.join(out, "trace.jsonl"), os.path.join(dest, "oracle_trace.jsonl"))
    if scenario.get("demo"):
        demos = sorted(os.path.join(d, n) for d, _, names in os.walk(os.path.join(session, "demos")) for n in names if n.endswith(".sdfz"))
        if not demos:
            raise SystemExit("the engine wrote no demo")
        shutil.copyfile(demos[-1], os.path.join(dest, "recording.sdfz"))
    for name in os.listdir(out):
        if name.startswith("smoothmesh_"):
            shutil.copyfile(os.path.join(out, name), os.path.join(dest, "oracle_" + name))
    # every draw from the engine's synced random numbers (the widget's /DumpRNG)
    rng_dumps = sorted(name for name in os.listdir(session) if "SyncedRNG-" in name and name.endswith(".txt"))
    rng = None
    if rng_dumps:
        shutil.copyfile(os.path.join(session, rng_dumps[-1]), os.path.join(dest, "oracle_rng.txt"))
        # where on the generator's stream each engine frame began (rng_dump.py)
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import rng_dump
        try:
            rng = rng_dump.positions(os.path.join(dest, "oracle_rng.txt"))
        except SystemExit as problem:
            print(f"WARNING: {problem}; the native run will not follow the engine's random stream")
    elif os.path.exists(os.path.join(dest, "oracle_rng.txt")):
        os.remove(os.path.join(dest, "oracle_rng.txt"))
    if rng is None and os.path.exists(os.path.join(dest, "oracle_rng.json")):
        os.remove(os.path.join(dest, "oracle_rng.json"))

    # The same scenario for the native runner, on the exported terrain.
    header = json.loads(open(os.path.join(dest, "oracle_trace.jsonl")).readline())
    map_dir = os.path.join(DATA_OUT, "maps", map_slug(header["map"]))
    info = json.load(open(os.path.join(map_dir, "map.json")))
    native = dict(scenario)
    # "variant": other definitions (export_variant.py), with their mod options
    data_dir = os.path.join(DATA_OUT, "variants", scenario["variant"]) if scenario.get("variant") else DATA_OUT
    if scenario.get("untilGameOver"):
        # the recording ended with the match: as many frames as it has rows
        native["frames"] = sum(1 for _ in open(os.path.join(dest, "oracle_trace.jsonl"))) - 1
    if scenario.get("variant") and not scenario.get("matchTeams"):
        native["lua"] = {"gadgets": "all", "gaia": True, "modOptions": variant_options(scenario)}
    # "realStart": the native run is BAR's own start as well: every gadget and
    # the map's LuaGaia, with the mod options of the start script the engine ran
    if scenario.get("realStart"):
        if scenario.get("demoFile"):
            sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
            import demo
            script_text = demo.load(startscript).script
        else:
            script_text = open(startscript, encoding="utf-8").read()
        block = re.search(r"\[modoptions\]\s*\{([^}]*)\}", script_text, re.I)
        mod_options = dict(re.findall(r"(\w+)\s*=\s*([^;]*);", block.group(1))) if block else {}
        native["lua"] = {"gadgets": "all", "gaia": True, "modOptions": mod_options}
        if scenario.get("matchTeams"):
            # the teams as the start script sets them up (the Lua host's TeamSetup)
            spectator = bool(scenario.get("spectator"))
            human = next((t["team"] for t in scenario["matchTeams"] if not t.get("ai")), None)
            native["lua"]["teamSetup"] = [
                {"team": t["team"], "allyTeam": t.get("allyTeam", t["team"]), "side": t.get("side", "Cortex").lower(), "leader": 0,
                 "isAI": bool(t.get("ai")), "luaAI": "" if t.get("aiVersion") else t.get("ai", "")} for t in scenario["matchTeams"]]
            native["lua"]["playerTeam"] = scenario["matchTeams"][0]["team"] if spectator else human
            native["lua"]["spectator"] = spectator
    # "teamSides": each team's side as the start script set it ([teamN] side=);
    # a team without one rolls its commander in BAR's game_initial_spawn, so a
    # native run that gives no side rolls for every team (with Legion's three
    # commanders team 0 then got armcom where Recoil spawned corcom: XP-6)
    if not scenario.get("matchTeams") and not scenario.get("demoFile"):
        script_text = open(startscript, encoding="utf-8").read()
        sides = {m.group(1): m.group(2).strip().lower() for m in re.finditer(r"\[team(\d+)\]\s*\{[^}]*?\bside\s*=\s*([^;]*);", script_text, re.I)}
        if sides:
            native["teamSides"] = sides
        if scenario.get("variant") and scenario.get("spectate") and "lua" in native:
            # (SIM-WEAP) a variant recorded as a spectator: teams 0 (the spectating
            # player's, no units), 1 and 2, all led by player 0, and Gaia team 3;
            # without this the native Lua takes Gaia's team 3 for a playing team
            native["lua"]["teamSetup"] = [{"team": t, "allyTeam": t, "leader": 0, "side": sides.get(str(t), "")} for t in (0, 1, 2)]
            native["lua"]["gaiaTeam"] = 3
            native["lua"]["spectator"] = True
        # "startModOptions": the start script's [modoptions] (startenergy=10000
        # and so on), which BAR's gadgets read (game_team_resources sets every
        # team's resources from them). A run with Lua takes them when the
        # scenario's "lua" names none; without them a spawned recording's
        # native run with --lua=all started with BAR's defaults (9,000 energy
        # and storage less than Recoil: script_mix's metal maker never ran, XP-6)
        block = re.search(r"\[modoptions\]\s*\{([^}]*)\}", script_text, re.I)
        options = dict((k, v.strip()) for k, v in re.findall(r"(\w+)\s*=\s*([^;]*);", block.group(1))) if block else {}
        if options and "lua" not in native:
            native["startModOptions"] = options
        elif options and not scenario.get("realStart"):
            # (a variant's own Lua: its options and the start script's)
            native["lua"]["modOptions"] = {**options, **native["lua"].get("modOptions", {})}
    # the map options reach the native run's Lua too (Spring.GetMapOptions)
    if scenario.get("mapOptions") and "lua" in native:
        native["lua"]["mapOptions"] = dict(scenario["mapOptions"])
    # "mapName": another map, as export_map.py exported it (its own feature
    # definitions, Lua definition tables and map files)
    if scenario.get("mapName"):
        native.setdefault("lua", {"gadgets": "all", "gaia": True})
        native["lua"]["vfs"] = os.path.join(map_dir, "vfs")
        native["lua"]["defs"] = os.path.join(map_dir, "lua")
    # Start the native run from what the engine actually had at scenario frame
    # 0: the same positions and headings, the same unit ids and frame number
    # (several rules are staggered by frame + id), and the units that were in
    # the match besides the scenario's own, created first as they were there.
    lines = open(os.path.join(dest, "oracle_trace.jsonl")).read().splitlines()
    first = json.loads(lines[1])
    rows = {row[0]: row for row in first["u"]}
    ids = header.get("unitIds", [])
    # The engine made the units in its unit order, so none is older than one made before
    # it. A unit of another team is found by a scan and gets the frame the /give batch
    # was sent on; at Recoil master the batch runs a frame later (the own units report
    # that frame in UnitCreated), which made such a unit a frame older than the rest.
    if header.get("createdFrames") and header.get("unitOrder"):
        rank = {uid: i for i, uid in enumerate(header["unitOrder"])}
        frames = list(header["createdFrames"])
        latest = -1
        for _, i in sorted((rank[uid], i) for i, uid in enumerate(ids[:len(frames)]) if uid in rank):
            if frames[i] >= 0:
                frames[i] = max(frames[i], latest)
                latest = frames[i]
        header["createdFrames"] = frames
    units = []
    for index, unit in enumerate(scenario["units"]):
        row = rows[index]
        entry = dict(unit)
        entry.update({"x": row[3], "z": row[5], "heading": row[9]})
        # "startHealth": true in the scenario: the health at scenario frame 0 too
        # (barsim_run sets it after the idle frames before it, which run no slow updates)
        if scenario.get("startHealth"):
            entry["startHealth"] = row[10]
        # where the oracle gave it (barsim_oracle.lua: /give at the scenario's
        # x, z, facing south), for a native run that replays the match start
        if not unit.get("startUnit") and "x" in unit and "z" in unit:
            entry.update({"giveX": float(unit["x"]), "giveZ": float(unit["z"])})
        if index < len(ids):
            entry["id"] = ids[index]
        # the engine frame the unit was given on (it exists from the end of it)
        if index < len(header.get("createdFrames", [])) and header["createdFrames"][index] >= 0:
            entry["createdFrame"] = header["createdFrames"][index]
        units.append(entry)
    # stockpiles as they stood at scenario frame 0
    for row in first.get("us", []):
        units[row[0]]["stockpile"] = row[1:]
    for row in first.get("sh", []):
        units[row[0]]["shield"] = row[1:]
    native["units"] = units
    native["otherUnits"] = [
        {"id": o["id"], "def": o["def"], "team": o["team"], "x": float(o["x"]), "z": float(o["z"]), "heading": o["heading"]}
        for o in header.get("others", [])
    ]
    if economy and header.get("unitOrder"):
        # Resource totals depend on which frame each unit's slow update falls
        # on, which goes by the engine's unit order (creation order), not ids.
        rank = {uid: i for i, uid in enumerate(header["unitOrder"])}
        native["otherUnits"].sort(key=lambda o: rank.get(o["id"], len(rank)))
        native_order = [o["id"] for o in native["otherUnits"]] + [u["id"] for u in units if "id" in u]
        if native_order != [uid for uid in header["unitOrder"] if uid in set(native_order)]:
            print("WARNING: the scenario's units were not created in scenario order after the match's own units; "
                  "slow-update timing in the native run will differ")
    native["startFrame"] = header["startEngineFrame"]
    # The start of the match itself: BAR's maps create their features above the
    # ground (FP_featureplacer.lua: ground height + 5), they fall during the
    # first frames and leave the pathfinder a backlog that lasts 330 to 400
    # frames. The native run replays that ("matchStart", see barsim_run.cpp)
    # unless the scenario says "matchStart": false.
    # (a map whose features are in its SMF file creates those on the ground, in
    # the file's order; a map without any has nothing to settle)
    smf_features = smf_feature_order(header["map"], info.get("features", [])) if scenario.get("mapName") and info.get("featureOrder") != "map_creation_order" else None
    if smf_features is not None:
        info["features"] = smf_features
        native["matchStart"] = {"featureDrop": 0.0}
    elif scenario.get("matchStart", True) is not False and info.get("featureOrder") == "map_creation_order" and (header.get("features") or scenario.get("mapName")):
        native["matchStart"] = {"featureDrop": FEATURE_PLACER_DROP}
        # A feature the map made and that was gone before scenario frame 0 (a
        # structure given on it: BAR's unit_footprint_clearance destroys it in
        # UnitCreated) is listed from the map's export with "gone": true; the
        # native match start makes it as the map did, so the creation order and
        # the feature id pool stay the engine's (XP-10: wpn_juno_emp, air_aa,
        # air_raid lost their load-time order without it)
        recorded = {f["id"] for f in header["features"]}
        gone = [f for f in info.get("features", []) if f["id"] not in recorded]
        if gone:
            print(f"note: {len(gone)} of the map's features were gone before scenario frame 0; listed with \"gone\"")
            header["features"] = header["features"] + [dict(f, gone=True) for f in gone]
    # the widget puts every scenario unit on hold fire and hold position
    # before the scenario starts
    native["holdStates"] = not scenario.get("fromStart")
    # ... on the engine frame the units were ready on; the orders reach them on
    # the next frame (a widget's order of frame n counts from frame n + 1). The
    # runner uses it with whole frames before the scenario. (XP-8 took n + 2
    # from cloak_com, whose 2026.06.08 recording matches with n + 0 to n + 2;
    # its master recording, ordered one frame later, only with n - 1 to n + 1.)
    if native["holdStates"] and header.get("holdOrdersEngineFrame", -1) >= 0:
        native["holdStatesFrame"] = header["holdOrdersEngineFrame"] + 1
    # Unit scripts: the native run loads BAR's COB scripts and starts each
    # unit's script as old as the engine's was at scenario frame 0. A unit
    # created on engine frame c had its script ticked on frames c+1 .. start-1.
    created_frames = header.get("createdFrames") or [p.get("createdFrame", -1) for p in header.get("pieces", [])]
    # (with the random stream followed, always: COB scripts draw from it)
    if header.get("pieces") or construction or scenario.get("scripts") or rng is not None:
        native["scripts"] = data_dir
        for entry, created in zip(units, created_frames):
            if created >= 0:
                entry["scriptAge"] = max(0, header["startEngineFrame"] - 1 - created)
    if construction:
        # units built during the run get their ids from the engine's own pool
        native["construction"] = True
        native["unitIdPool"] = dict(UNIT_ID_POOL, seed=scenario.get("seed", UNIT_ID_POOL["seed"]))
    # the /give cheat the widget spawns units with levels the ground under
    # every structure at once
    if construction or scenario.get("flattenGround"):
        native["flattenGround"] = True
    # BAR gadgets that change engine behaviour and are loaded in every
    # recording; the native runner stands in for them (see barsim_run.cpp)
    if construction or scenario.get("barGadgets"):
        native["barGadgets"] = scenario.get("barGadgets") or ["unit_reclaim_fix", "unit_mex_upgrade_reclaimer"]
    if factories:
        native["factories"] = True
        if not scenario.get("barGadgets"):
            native["barGadgets"].append("unit_factory_unblocking")
            native["barGadgets"].append("unit_refund_on_lab_reclaimed")
            native["barGadgets"].append("unit_prevent_lab_hax2")
        # The positions of the MOVE orders each unit was given by its factory.
        # Recoil draws the rally jitter and a random empty spot from its
        # synced random numbers, whose state the native sim cannot know; the
        # native run takes those positions from the recording
        # ("buildeeOrders", see barsim_run.cpp).
        given = {}
        for line in lines[1:]:
            for key, orders in json.loads(line).get("fo", []):
                given[str(key - 1000)] = [o[2:5] for o in orders if o[0] == 10 and len(o) >= 5]
        if scenario.get("replayBuildeeOrders", True):
            native["buildeeOrders"] = given
    # Team resources as the engine had them at scenario frame 0 (the scenario's
    # own "teams" only steer BAR's start options): current, storage, the
    # previous interval's pull/income/expense, share levels.
    if first.get("t"):
        teams = []
        for row in first["t"]:
            entry = {"team": row[0]}
            for base, name in ((1, "metal"), (10, "energy")):
                for offset, suffix in enumerate(TEAM_ROW_FIELDS):
                    entry[name + suffix] = row[base + offset]
            # the team's unit limit (CTeam::maxUnits), as the engine reports it
            if str(row[0]) in header.get("teamMaxUnits", {}):
                entry["maxUnits"] = header["teamMaxUnits"][str(row[0])]
            teams.append(entry)
        # Sharing at the team update just before scenario frame 0 is counted
        # in the interval that is running at frame 0; the engine only shows it
        # once that interval is over, in the first row after the next update.
        start = header["startEngineFrame"]
        after_update = next((i for i in range(1, len(lines) - 1) if (start + i - 1) % 30 == 0), None)
        if after_update is not None:
            later = {row[0]: row for row in json.loads(lines[1 + after_update]).get("t", [])}
            for entry in teams:
                row = later.get(entry["team"])
                if row is not None:
                    entry.update({"metalSentNow": row[7], "metalReceivedNow": row[8],
                                  "energySentNow": row[16], "energyReceivedNow": row[17]})
        native["teams"] = teams
        native["economy"] = True
    native["allyTeams"] = [[int(team), ally] for team, ally in sorted(header.get("allyTeams", {}).items())]
    # (the header has the teams whose units the widget knows; a match has all of its own)
    known = {team for team, _ in native["allyTeams"]}
    native["allyTeams"] += [[t["team"], t.get("allyTeam", t["team"])] for t in scenario.get("matchTeams", []) if t["team"] not in known]
    native["defs"] = os.path.join(data_dir, "defs.json")
    # The map's features as the engine had them at scenario frame 0, ids included.
    if header.get("features") or scenario.get("mapName"):
        own = os.path.join(map_dir, "feature_defs.json")
        native["featureDefs"] = own if scenario.get("mapName") and os.path.exists(own) else os.path.join(data_dir, "feature_defs.json")
        # in the order the map created them (the pathfinder depends on it);
        # anything the export did not have goes last
        rank = {f["id"]: i for i, f in enumerate(info.get("features", []))}
        native["features"] = [
            {"id": f["id"], "def": f["def"], "x": float(f["x"]), "z": float(f["z"]), "heading": f["heading"],
             "blocking": f["blocking"], "collidable": f["collidable"], **({"gone": True} if f.get("gone") else {})}
            for f in sorted(header.get("features") or [], key=lambda f: (rank.get(f["id"], len(rank)), f["id"]))
        ]
    native["map"] = {
        "heights": os.path.join(map_dir, "heights.f32"),
        "types": os.path.join(map_dir, "types.u8"),
        "mapx": info["mapx"],
        "mapy": info["mapy"],
        # the match's own (a map option can change it), else the exported map's
        "waterDamage": header.get("waterDamage", info.get("waterDamage", 0)),
        "gravity": map_gravity(header.get("gravity", info.get("gravity", 130))),
        "terrainTypes": [{k: t.get(k, 1) for k in ("tank", "kbot", "hover", "ship")} for t in info.get("terrainTypes", [])],
    }
    # how hard the ground is (craters): for every recording, since a match
    # from its start (AI against AI, PvE) fights without "combat" being asked
    # for (XP-5: pve_raptors_x dug its craters four times as deep natively)
    hardness = map_hardness(header["map"])
    if hardness is not None:
        native["map"]["hardness"] = hardness[0]
        for i, value in enumerate(hardness[1]):
            while len(native["map"]["terrainTypes"]) <= i:
                native["map"]["terrainTypes"].append({"tank": 1, "kbot": 1, "hover": 1, "ship": 1})
            native["map"]["terrainTypes"][i]["hardness"] = value
    if combat:
        native["combat"] = True
        # BAR's combat gadgets the runner stands in for (barsim/command_gadgets.h)
        native.setdefault("barGadgets", [])
        for name in ("unit_collision_damage_behavior", "unit_death_animations", "unit_dynamic_collision_volume", "gfx_tree_feller",
                     "map_explosion_deformation_fix", "fx_reclaim_shards", "unit_prevent_nanoframe_blocking_hax",
                     "unit_tombstones", "mo_preventcombomb", "unit_preaim", "unit_continuous_aim", "unit_dgun_behaviour", "unit_stockpile_limit"):
            if name not in native["barGadgets"]:
                native["barGadgets"].append(name)
    if economy:
        # metal map and the map's resource constants; wind only on request,
        # since it draws from the native sim's own random numbers
        if info.get("metal") and os.path.exists(os.path.join(map_dir, info["metal"])):
            native["map"]["metal"] = os.path.join(map_dir, info["metal"])
        if info.get("extractorRadius") is not None:
            native["map"]["extractorRadius"] = info["extractorRadius"]
        max_metal = map_max_metal(header["map"])
        if max_metal is not None:
            native["map"]["maxMetal"] = max_metal
        if info.get("tidalStrength") is not None:
            native["tidal"] = info["tidalStrength"]
        if scenario.get("wind") is True:
            native["wind"] = {"min": info.get("windMin", 0), "max": info.get("windMax", 0)}
        elif scenario.get("wind") == "replay":
            # the engine's wind strength during native frame f is what the
            # widget read at the start of that engine frame: row f
            native.pop("wind", None)
            native["windTrace"] = [json.loads(line).get("w", 0) for line in lines[1:]]
    # weapons, armor classes, hit volumes: every armed unit's weapons draw from
    # the synced random stream on each of its slow updates
    if os.path.exists(os.path.join(data_dir, "combat_defs.json")):
        native["combatDefs"] = os.path.join(data_dir, "combat_defs.json")
    # line of sight: the native run switches it on with the engine's sensor
    # values (export_sensor_defs.py) and writes rows for the ally teams the
    # widget recorded ("la" on its first line; all of them exist in the engine)
    if scenario.get("los"):
        if not os.path.exists(os.path.join(data_dir, "sensor_defs.json")):
            raise SystemExit("\"los\": sim/data.nosync/sensor_defs.json is missing (run sim/oracle/export_sensor_defs.py)")
        native["sensorDefs"] = os.path.join(data_dir, "sensor_defs.json")
        los = dict(scenario["los"]) if isinstance(scenario["los"], dict) else {}
        los["allyTeams"] = json.loads(open(os.path.join(dest, "oracle_trace.jsonl")).read().splitlines()[1]).get("la", [])
        native["los"] = los
    elif scenario.get("fromStart") and scenario.get("spectator") and os.path.exists(os.path.join(data_dir, "sensor_defs.json")):
        # a match recorded by a spectator runs with the fog of war on (nobody
        # sent /globallos); the native run needs it too, without its rows
        native["sensorDefs"] = os.path.join(data_dir, "sensor_defs.json")
        native["los"] = {"allyTeams": []}
    if rng is not None:
        # The engine's synced random stream: the native sim owns the same
        # generator, so nothing drawn from it has to be replayed. The native
        # run seeds it as the engine did at match start, is put where the
        # engine's stream was at the start of each frame before the scenario
        # (the game's own start-up draws from it too) and at scenario frame 0,
        # and runs free from there; compare_traces.py checks its position on
        # every frame against oracle_rng.json.
        seed, at, end = rng
        start = header["startEngineFrame"]
        if scenario.get("fromStart"):
            # the dump begins some fifty frames into the match (it needs cheats);
            # the native run is seeded and never put anywhere, and the frames
            # before the dump are not compared (null)
            native["syncedRng"] = {"seed": seed, "frames": [[f, p] for f, p in sorted(at.items())]}
            with open(os.path.join(dest, "oracle_rng.json"), "w") as f:
                json.dump({"seed": seed, "startEngineFrame": start, "end": end,
                           "positions": [at.get(start + i) for i in range(scenario["frames"])]}, f)
        else:
            if start not in at:
                raise SystemExit("the random-number dump does not reach scenario frame 0")
            native["syncedRng"] = {"seed": seed, "start": at[start], "frames": [[f, p] for f, p in sorted(at.items()) if f < start]}
            with open(os.path.join(dest, "oracle_rng.json"), "w") as f:
                json.dump({"seed": seed, "startEngineFrame": start, "end": end,
                           "positions": [at[start + i] for i in range(scenario["frames"]) if start + i in at]}, f)
        # BAR's "supply drops" gadget draws once every 30 frames in every match
        native.setdefault("barGadgets", [])
        # and its reclaim effects gadget three times per shard it scatters
        for gadget in ("pve_supply_drops", "gfx_reclaim_fx"):
            if gadget not in native["barGadgets"]:
                native["barGadgets"].append(gadget)
        # game_initial_spawn stuns each start unit as it spawns: paralysis of
        # 1.075 times its health, which has worn off at its slow update on frame 75
        for other in native["otherUnits"]:
            other["paralyze"] = 1.075
        # (a "startUnit" of the scenario is such a unit; a native run without
        # BAR's own spawn gadget creates it stunned the same way)
        for entry in units:
            if entry.get("startUnit"):
                entry["paralyze"] = 1.075
        # the wind runs in every match and draws a new target every 451 frames;
        # it starts from the vector the engine had when the widget loaded
        wind_start = header.get("windStart")
        if wind_start and info.get("windMax", 0) > 0 and scenario.get("wind") is not False:
            native["wind"] = {"min": info.get("windMin", 0), "max": info.get("windMax", 0), "start": wind_start[:2]}
            native.pop("windTrace", None)
        # rally jitter and random spots come out of the stream now
        if scenario.get("replayBuildeeOrders") is not True:
            native.pop("buildeeOrders", None)
    if NATIVE_ENGINE:
        native["engine"] = NATIVE_ENGINE
    with open(os.path.join(dest, "native_scenario.json"), "w") as f:
        json.dump(native, f, indent=1)
    print(f"oracle trace: {os.path.relpath(os.path.join(dest, 'oracle_trace.jsonl'), ROOT)}")
    print(f"native scenario: {os.path.relpath(os.path.join(dest, 'native_scenario.json'), ROOT)}")
    print(f"orders as issued: {json.dumps(header.get('orders', []))}")
    print(f"features at scenario frame 0: {len(header.get('features', []))}")
    print(f"engine unit ids: {ids}; others in the match: {[(o['id'], o['def']) for o in header.get('others', [])]}; scenario frame 0 = engine frame {header['startEngineFrame']}")
    push = {i: m.get("pushResistant") for i, m in enumerate(header.get("moveTypes", [])) if isinstance(m, dict) and "pushResistant" in m}
    if push:
        print(f"pushResistant per unit, as the engine reports it: {push}")
    print(f"run: {os.path.relpath(session, ROOT)}")
    # every order has to reach the engine with the same delay: the native run applies
    # them on their scenario frames, so one late order (an engine under load, a server
    # that ran ahead) makes a recording that no native run can match
    lags = sorted({o["arrivedEngineFrame"] - o["issuedEngineFrame"] for o in header.get("orders", []) if "arrivedEngineFrame" in o})
    if lags:
        print(f"order delays (frames from the widget's order to the unit): {lags}")
    if len(lags) > 1 and not os.environ.get("BARSIM_ORACLE_ALLOW_UNEVEN_DELAY"):
        print("error: the orders reached the engine after different delays; record again with fewer engines at once")
        return 3
    return 0


def cmd_paths(args):
    """Asks the engine's pathfinder for routes: a JSON file {"requests": [{"moveDef": name,
    "sx", "sz", "gx", "gz", "radius"}]} in, tmp/sim-oracle/paths/<name>/oracle_paths.jsonl out."""
    spec = json.load(open(args.requests))
    if not isinstance(spec.get("requests"), list) or not spec["requests"]:
        raise SystemExit("paths: need a non-empty \"requests\" list")
    settings = [f"BarSimOraclePathFrame = {args.frame}"] if args.frame else []
    session = prepare_session("paths", spec, settings)
    out = run_engine(session, args.timeout)
    name = os.path.splitext(os.path.basename(args.requests))[0]
    dest = os.path.join(RUNS, "paths", name)
    os.makedirs(dest, exist_ok=True)
    shutil.copyfile(os.path.join(out, "paths.jsonl"), os.path.join(dest, "oracle_paths.jsonl"))
    shutil.copyfile(args.requests, os.path.join(dest, "requests.json"))
    lines = open(os.path.join(dest, "oracle_paths.jsonl")).read().splitlines()
    found = sum(1 for line in lines[1:] if json.loads(line)["found"])
    print(f"oracle paths: {os.path.relpath(os.path.join(dest, 'oracle_paths.jsonl'), ROOT)} ({found} of {len(lines) - 1} found)")
    print(f"run: {os.path.relpath(session, ROOT)}")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    export = sub.add_parser("export")
    export.add_argument("--timeout", type=int, default=240)
    export.set_defaults(func=cmd_export)
    trace = sub.add_parser("trace")
    trace.add_argument("scenario")
    trace.add_argument("--out")
    trace.add_argument("--timeout", type=int, default=600)
    trace.add_argument("--reuse-run", help="an earlier trace session of this scenario: make only the native scenario again")
    trace.set_defaults(func=cmd_trace)
    paths = sub.add_parser("paths")
    paths.add_argument("requests")
    paths.add_argument("--frame", type=int, default=0, help="engine frame to ask on (default: the widget's setup frame)")
    paths.add_argument("--timeout", type=int, default=600)
    paths.set_defaults(func=cmd_paths)
    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
