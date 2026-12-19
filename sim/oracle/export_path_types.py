#!/usr/bin/env python3
"""Numbers the move definitions of exported definitions as the engine does.

  export_path_types.py [defs.json ...]

run_oracle.py export writes every move definition's "pathType". Definitions
exported before it did have none, and their order (by name) is not the
engine's: MoveDefHandler numbers path types in the order gamedata/movedefs.lua
returns them, which is the order Lua's pairs() walks a table in. This script
has BAR's own file run by the sim's Lua VM (the same fork of Lua, so the same
order), checks the numbers against the ones the engine showed
(UnitDefs[].moveDef.id in lua/lua_unitdefs.json) and adds "pathType" to the
files named (default: sim/data.nosync/defs.json and every variant's).
Needs a recording with Lua under tmp/sim-oracle and sim/build.nosync/barsim_run
(or BARSIM_RUN).
"""
import glob
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DATA = os.environ.get("BARSIM_DATA_OUT") or os.path.join(ROOT, "sim", "data.nosync")
CODE = ('local d = VFS.Include("gamedata/movedefs.lua") local s = "" '
        'for i = 1, #d do s = s .. " " .. d[i].name end return s')


def engine_order(scenario):
    runner = os.environ.get("BARSIM_RUN", os.path.join(ROOT, "sim", "build.nosync", "barsim_run"))
    with tempfile.TemporaryDirectory() as tmp:
        out = subprocess.run([runner, scenario, os.path.join(tmp, "trace.jsonl"), "--lua=all", "--lua-eval=" + CODE],
                             capture_output=True, text=True).stderr
    line = next((x for x in out.splitlines() if x.startswith("BARSIM_LUA_EVAL ok ")), None)
    if line is None:
        raise SystemExit("the runner answered no move definitions:\n" + out[-500:])
    return line.split()[2:]


def main():
    paths = sys.argv[1:] or [os.path.join(DATA, "defs.json")] + sorted(glob.glob(os.path.join(DATA, "variants", "*", "defs.json")))
    scenario = os.path.join(ROOT, "tmp", "sim-oracle", "traces-weapons", "wpn_flame", "native_scenario.json")
    order = engine_order(scenario)
    for path in paths:
        defs = json.load(open(path))
        if sorted(order) != sorted(m["name"] for m in defs["moveDefs"]):
            raise SystemExit(f"{path}: other move definitions than gamedata/movedefs.lua's")
        shown = {}
        for unit in json.load(open(os.path.join(os.path.dirname(path), "lua", "lua_unitdefs.json"))):
            move = unit.get("moveDef")
            if isinstance(move, dict) and move.get("name") and move.get("id") is not None:
                shown[move["name"].lower()] = move["id"]
        wrong = [(n, i, order[i].lower()) for n, i in shown.items() if order[i].lower() != n]
        if wrong or not shown:
            raise SystemExit(f"{path}: the order does not agree with the engine's numbers: {wrong}")
        for move in defs["moveDefs"]:
            move["pathType"] = order.index(move["name"])
        with open(path, "w") as f:
            json.dump(defs, f, separators=(",", ":"))
        print(f"{path}: {len(order)} move definitions numbered, {len(shown)} of them checked against the engine")


if __name__ == "__main__":
    main()
