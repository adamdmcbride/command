#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""Lane L (SIM-LUA): the synced Lua API against Recoil, probe by probe.

  run_lua_api_oracle.py record [--probes terrain,movectrl,game,objects,callins] [--frames 450]
  run_lua_api_oracle.py native --runner sim/build.nosync/barsim_run
  run_lua_api_oracle.py compare

A probe (sim/lua/oracle/probes/<name>.lua) is a list of steps, Lua functions
that call the API and return what they saw; barsim_lua_probe.lua runs them in
a synced gadget and Echo's each result as one line.

record: a real start on Angel Crossing (both teams without an AI, the
recorder plays team 0) through run_oracle.py trace, with the gadget and the
probes in a mutator archive the start script names as its game
(games/barsim_lua_probe.sdd in the session, depending on BAR test-30013): the
definitions are BAR's, BAR's gadgets all run, and the probe gadget with them.
The Recoil lines go to <dest>/oracle_probe.txt.

native: the same match in barsim_run (--lua=all --lua-gaia, the files added
with --lua-add, --lua-echo); its lines go to <dest>/native_probe.txt.

compare: step by step; a step is equal when its whole line is, otherwise the
values that differ are listed. Nothing here proves a row that no step looks at.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(SIM, "oracle"))
import run_oracle  # noqa: E402

GADGET = os.path.join(HERE, "barsim_lua_probe.lua")
PROBES = os.path.join(HERE, "probes")
GAME = "Beyond All Reason test-30013-3ca00a0"
MUTATOR = "BarSim Lua Probe 1"
PREFIX = "[barsim-lua-probe] "
DEFAULT_PROBES = ["game", "objects", "terrain", "movectrl", "callins"]


def dest_dir(name):
    return os.path.join(run_oracle.RUNS, "luaprobe", name)


def probe_files(probes):
    """VFS path -> local file, as both sides get them."""
    files = {"luarules/gadgets/zz_barsim_lua_probe.lua": GADGET}
    for name in probes:
        files[f"luarules/barsim_probes/{name}.lua"] = os.path.join(PROBES, name + ".lua")
    return files


def list_lua(probes):
    return "return {" + ", ".join(json.dumps(p) for p in probes) + "}\n"


def scenario(frames):
    # the map as the recorded real starts on Angel Crossing name it, with absolute paths
    base = json.load(open(os.path.join(SIM, "scenarios", "ai_simple_vs_idle.json")))
    here = os.path.join(SIM, "scenarios")

    def absolute(v):
        if isinstance(v, dict):
            return {k: absolute(x) for k, x in v.items()}
        if isinstance(v, str) and v.startswith(".."):
            return os.path.normpath(os.path.join(here, v))
        return v
    return {
        "schema": "barsim.scenario.v1",
        "defs": absolute(base["defs"]),
        "map": absolute(base["map"]),
        "tidal": base.get("tidal", 0),
        # (a spectator's own team gets a unit limit of 0 and Spring.CreateUnit
        # fails there: the recorder plays team 0)
        "about": "Lane L API probes on a real start (barsim_lua_probe.lua): both teams without an AI, the recorder plays team 0.",
        "realStart": True, "fromStart": True, "spectator": False,
        "matchTeams": [{"team": 0, "side": "Cortex"}, {"team": 1, "side": "Armada"}],
        "economy": True, "construction": True, "factories": True, "combat": True,
        "frames": frames,
        # (team 1 has neither a player nor an AI: BAR spawns no commander for it)
        "units": [{"def": "corcom", "team": 0, "x": 1500, "z": 1500, "heading": 0, "startUnit": True}],
        "orders": [],
    }


def cmd_record(args):
    probes = args.probes.split(",")
    dest = dest_dir(args.name)
    os.makedirs(dest, exist_ok=True)
    scen_path = os.path.join(dest, "scenario.json")
    with open(scen_path, "w") as f:
        json.dump(scenario(args.frames), f, indent=1)
    files = probe_files(probes)
    original = run_oracle.run_engine
    sessions = []

    def run_engine(session, timeout, startscript=run_oracle.STARTSCRIPT):
        # the mutator: BAR plus the probe gadget and its probes
        root = os.path.join(session, "games", "barsim_lua_probe.sdd")
        os.makedirs(os.path.join(root, "luarules", "gadgets"), exist_ok=True)
        os.makedirs(os.path.join(root, "luarules", "barsim_probes"), exist_ok=True)
        with open(os.path.join(root, "modinfo.lua"), "w") as f:
            f.write("return {\n\tname = 'BarSim Lua Probe', shortname = 'BSLP', version = '1',\n"
                    f"\tmutator = '1', modtype = 1, depend = {{ '{GAME}' }},\n}}\n")
        for vfs, local in files.items():
            shutil.copyfile(local, os.path.join(root, vfs))
        with open(os.path.join(root, "luarules", "barsim_probes", "list.lua"), "w") as f:
            f.write(list_lua(probes))
        text = open(startscript, encoding="utf-8").read()
        text, count = re.subn(r"(?mi)^(\s*gametype\s*=)[^;]*;", lambda m: m.group(1) + MUTATOR + ";", text)
        if count != 1:
            raise SystemExit("the start script has no gametype")
        script = os.path.join(session, "startscript_luaprobe.txt")
        with open(script, "w", encoding="utf-8") as f:
            f.write(text)
        # BAR's widget handler keeps its widget list per game short name
        # (LuaUI/Config/<shortname>.lua): the oracle widget's list for this one too
        cfg = os.path.join(session, "LuaUI", "Config")
        if os.path.exists(os.path.join(cfg, "BYAR.lua")):
            shutil.copyfile(os.path.join(cfg, "BYAR.lua"), os.path.join(cfg, "BSLP.lua"))
        sessions.append(session)
        return original(session, timeout, script)

    run_oracle.run_engine = run_engine
    try:
        run_oracle.cmd_trace(argparse.Namespace(scenario=scen_path, out=dest, timeout=args.timeout))
    finally:
        run_oracle.run_engine = original
    lines = []
    for session in sessions:
        log = os.path.join(session, "engine.log")
        for line in open(log, encoding="utf-8", errors="replace"):
            at = line.find(PREFIX)
            if at >= 0:
                lines.append(line[at + len(PREFIX):].rstrip("\n"))
    with open(os.path.join(dest, "oracle_probe.txt"), "w") as f:
        f.write("\n".join(lines) + ("\n" if lines else ""))
    with open(os.path.join(dest, "probes.json"), "w") as f:
        json.dump({"probes": probes}, f)
    print(f"LUA_PROBE_RECORDED {len(lines)} lines -> {dest}/oracle_probe.txt")


def cmd_native(args):
    dest = dest_dir(args.name)
    probes = json.load(open(os.path.join(dest, "probes.json")))["probes"]
    files = probe_files(probes)
    listing = os.path.join(dest, "list.lua")
    with open(listing, "w") as f:
        f.write(list_lua(probes))
    files["luarules/barsim_probes/list.lua"] = listing
    cmd = [args.runner, os.path.join(dest, "native_scenario.json"), os.path.join(dest, "native_trace.jsonl"),
           "--lua=all", "--lua-gaia", "--lua-echo"] + [f"--lua-add={vfs}={local}" for vfs, local in files.items()]
    proc = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    lines = []
    for line in proc.stderr.splitlines():
        at = line.find(PREFIX)
        if at >= 0:
            lines.append(line[at + len(PREFIX):])
    with open(os.path.join(dest, "native_probe.txt"), "w") as f:
        f.write("\n".join(lines) + ("\n" if lines else ""))
    with open(os.path.join(dest, "native_run.log"), "w") as f:
        f.write(proc.stdout[-20000:] + "\n---- stderr (no probe lines) ----\n" +
                "\n".join(l for l in proc.stderr.splitlines() if PREFIX not in l)[-40000:])
    print(f"LUA_PROBE_NATIVE exit={proc.returncode} {len(lines)} lines -> {dest}/native_probe.txt")


def parse(path):
    """(probe, step) -> (frame, text); call-in lines are numbered in order."""
    out = {}
    counts = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        parts = line.rstrip("\n").split(" ", 3)
        if len(parts) < 3:
            continue
        if parts[1] == "callin":
            more = parts[3].split(" ", 2) if len(parts) > 3 else []
            key = (parts[0], "callin#%d" % counts.setdefault(parts[0], 0))
            counts[parts[0]] += 1
            out[key] = " ".join(parts[2:])
        else:
            out[(parts[0], parts[1])] = " ".join(parts[2:])
    return out


def split_values(text):
    """the top-level key=value pairs of a serialised table"""
    text = text.split(" ", 1)[1] if " " in text else text
    if not (text.startswith("{") and text.endswith("}")):
        return {"": text}
    body, out, depth, start, key = text[1:-1], {}, 0, 0, None
    i = 0
    while i < len(body):
        c = body[i]
        if c == '"':
            i += 1
            while i < len(body) and body[i] != '"':
                i += 2 if body[i] == "\\" else 1
        elif c in "{":
            depth += 1
        elif c == "}":
            depth -= 1
        elif c == "=" and depth == 0 and key is None:
            key = body[start:i]
            start = i + 1
        elif c == "," and depth == 0:
            out[key] = body[start:i]
            key, start = None, i + 1
        i += 1
    if key is not None:
        out[key] = body[start:]
    return out


def cmd_compare(args):
    dest = dest_dir(args.name)
    rec = parse(os.path.join(dest, "oracle_probe.txt"))
    nat = parse(os.path.join(dest, "native_probe.txt"))
    keys = sorted(set(rec) | set(nat), key=lambda k: (k[0], k[1].startswith("callin"), int(k[1]) if k[1].isdigit() else k[1]))
    equal = differ = 0
    report = []
    for key in keys:
        a, b = rec.get(key), nat.get(key)
        if a == b:
            equal += 1
            report.append(f"EQUAL   {key[0]} {key[1]}")
            continue
        differ += 1
        report.append(f"DIFFER  {key[0]} {key[1]}")
        if a is None or b is None:
            report.append(f"    only in {'native' if a is None else 'Recoil'}: {(a or b)[:300]}")
            continue
        va, vb = split_values(a), split_values(b)
        for k in sorted(set(va) | set(vb)):
            if va.get(k) != vb.get(k):
                report.append(f"    {k}: Recoil {str(va.get(k))[:200]}  native {str(vb.get(k))[:200]}")
    text = "\n".join(report) + f"\nLUA_PROBE_COMPARE equal={equal} differ={differ}\n"
    with open(os.path.join(dest, "compare.txt"), "w") as f:
        f.write(text)
    print(text)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--name", default="lua_api_probe")
    sub = parser.add_subparsers(dest="command", required=True)
    rec = sub.add_parser("record")
    rec.add_argument("--probes", default=",".join(DEFAULT_PROBES))
    rec.add_argument("--frames", type=int, default=450)
    rec.add_argument("--timeout", type=int, default=1800)
    rec.set_defaults(func=cmd_record)
    nat = sub.add_parser("native")
    nat.add_argument("--runner", required=True)
    nat.set_defaults(func=cmd_native)
    cmp_ = sub.add_parser("compare")
    cmp_.set_defaults(func=cmd_compare)
    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
