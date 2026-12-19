#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""BAR's unit multipliers (the 13 multiplier_* mod options) on the oracle and on the
native simulation (CX-PORT-3, R-0396).

  multiplier_runs.py export  [SET...]       definitions under each set (export_variant.py)
  multiplier_runs.py record  [SET...]       each scenario recorded on Recoil with the set
  multiplier_runs.py replay  RUNNER [SET...] each recording on the native simulation
  multiplier_runs.py report  [SET...]       the comparisons, against the default's

The sets are below (values inside BAR's own ranges, modoptions.lua; each multiplier
away from 1, some up and some down). A set's definitions are Recoil's own
answers under its mod options (sim/data.nosync/variants/<set>, export_variant.py),
so the native run plays on BAR's numbers; what this checks is that the
simulation, its own derived tables (sensor and air definitions, scripts) and
BAR's gadgets reading the multiplied definitions give Recoil's match, frame by
frame. Recordings go to tmp/sim-oracle/multipliers/<set>/<scenario> (about 0.2 to
2 GB each); the default recordings the comparison stands beside are the corpus'
(sim/tests/corpus/manifest.json "ref").
"""
import argparse
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "tmp/sim-oracle/multipliers")

SETS = {
    "mult_a": {"multiplier_resourceincome": "1.1", "multiplier_metalextraction": "1.4", "multiplier_energyconversion": "1.15",
               "multiplier_energyproduction": "0.9", "multiplier_maxvelocity": "1.3", "multiplier_turnrate": "0.8",
               "multiplier_builddistance": "1.25", "multiplier_buildpower": "1.7", "multiplier_losrange": "1.2",
               "multiplier_radarrange": "0.85", "multiplier_weaponrange": "1.15", "multiplier_weapondamage": "0.75",
               "multiplier_shieldpower": "1.3"},
    "mult_b": {"multiplier_resourceincome": "1.3", "multiplier_metalextraction": "0.7", "multiplier_energyconversion": "0.9",
               "multiplier_energyproduction": "1.6", "multiplier_maxvelocity": "0.7", "multiplier_turnrate": "1.5",
               "multiplier_builddistance": "0.8", "multiplier_buildpower": "0.6", "multiplier_losrange": "0.9",
               "multiplier_radarrange": "1.4", "multiplier_weaponrange": "0.85", "multiplier_weapondamage": "1.5",
               "multiplier_shieldpower": "0.7"},
}

# scenario -> the corpus recording of it with no multipliers (its comparison is the bar)
SCENARIOS = {
    "ai_simple_duel": "traces/ai_simple_duel",      # SimpleAI duel: economy, building, factories, movement, fights
    "duel_stats": "traces-left/duel_stats",         # a longer SimpleAI duel (9,000 frames)
    "wpn_shield": "traces-weapons/wpn_shield",      # shield power, weapon damage
    "wpn_tanks_fight": "traces-weapons/wpn_tanks_fight",  # weapon range, turning, speed
    "los_radar": "traces-los/los_radar",            # radar and sight ranges
    "eco_wind": "traces/eco_wind",                  # wind energy
    "eco_mex_share": "traces/eco_mex_share",        # metal extraction
    "build_assist": "traces/build_assist",          # build power, build distance
}
MODES = {"plain": [], "lua": ["--lua=all"]}


def chosen(names):
    for n in names:
        if n not in SETS:
            raise SystemExit(f"unknown set {n} (known: {', '.join(SETS)})")
    return names or list(SETS)


def cmd_export(args):
    for name in chosen(args.sets):
        options = [f"{k}={v}" for k, v in SETS[name].items()]
        subprocess.run([sys.executable, os.path.join(HERE, "export_variant.py"), name, *options], check=True)


def scenario_for(set_name, scn):
    """The scenario with the set's definitions and mod options (export_variant.py's "variant")."""
    s = json.load(open(os.path.join(ROOT, "sim/scenarios", scn + ".json")))
    if s.get("variant"):
        raise SystemExit(f"{scn} has a variant already")
    s["variant"] = set_name
    s["defs"] = f"../data.nosync/variants/{set_name}/defs.json"
    s["about"] = f"{s.get('about', '')} With BAR's unit multipliers of {set_name} (sim/oracle/multiplier_runs.py)."
    return s


def cmd_record(args):
    for name in chosen(args.sets):
        for scn in args.only or SCENARIOS:
            dest = os.path.join(OUT, name, scn)
            if os.path.exists(os.path.join(dest, "native_scenario.json")) and not args.again:
                print(f"have {name}/{scn}")
                continue
            os.makedirs(dest, exist_ok=True)
            path = os.path.join(dest, "scenario.json")
            json.dump(scenario_for(name, scn), open(path, "w"), indent=1)
            print(f"record {name}/{scn}", flush=True)
            with open(os.path.join(dest, "record.log"), "w") as log:
                code = subprocess.run([sys.executable, os.path.join(HERE, "run_oracle.py"), "trace", path, "--out", dest,
                                       "--timeout", str(args.timeout)], stdout=log, stderr=subprocess.STDOUT).returncode
            print(f"  exit {code}", flush=True)


def metrics(text):
    """The comparison's headline numbers: random stream frames differing, the largest
    unit position difference (elmos), units created / on the same frame..., rows
    differing in the economy, build, builder and factory comparisons."""
    m = {}
    r = re.search(r"synced random stream: (\d+) frames compared, (\d+) differ", text)
    if r:
        m["rng"] = f"{r.group(2)}/{r.group(1)}"
    pos, header = [], False
    for line in text.splitlines():
        if line.startswith("unit   def  pos max"):
            header = True
            continue
        if header:
            cols = line.split()
            if len(cols) >= 3 and cols[0].isdigit():
                pos.append(float(cols[2]))
            elif not line.startswith(" ") and not (cols and cols[0].isdigit()):
                header = False
    if pos:
        m["pos max"] = max(pos)
    r = re.search(r"units created: (\d+); (\d+) on the same frame", text)
    if r:
        m["created"] = f"{r.group(2)}/{r.group(1)}"
    for key, pattern in (("team rows", r"team \d+ resources: \d+ frames compared, (\d+) differ"),
                         ("build rows", r"build frames [^:]*: \d+ compared over \d+ rows, (\d+) rows differ"),
                         ("builder rows", r"builder state [^:]*: \d+ compared over \d+ rows, (\d+) rows differ"),
                         ("factory rows", r"factory state [^:]*: \d+ compared over \d+ rows, (\d+) rows differ")):
        found = re.findall(pattern, text)
        if found:
            m[key] = sum(int(x) for x in found)
    return m


def run_and_compare(runner, native_scenario, oracle, mode, trace):
    run = subprocess.run([runner, native_scenario, trace, *MODES[mode]], capture_output=True, text=True)
    cmp_ = subprocess.run([sys.executable, "-I", os.path.join(HERE, "compare_traces.py"), trace, oracle], capture_output=True, text=True)
    return run.returncode, cmp_.returncode, cmp_.stdout


def cmd_replay(args):
    runner = os.path.abspath(args.runner)
    for name in chosen(args.sets):
        for scn in args.only or SCENARIOS:
            dest = os.path.join(OUT, name, scn)
            if not os.path.exists(os.path.join(dest, "native_scenario.json")):
                print(f"no recording {name}/{scn}")
                continue
            for mode in MODES:
                trace = os.path.join(dest, f"native_{mode}.jsonl")
                code, cmp_code, text = run_and_compare(runner, os.path.join(dest, "native_scenario.json"), os.path.join(dest, "oracle_trace.jsonl"), mode, trace)
                open(os.path.join(dest, f"compare_{mode}.txt"), "w").write(text)
                os.remove(trace)
                print(f"{name}/{scn} {mode}: run exit {code}, compare exit {cmp_code}", flush=True)
            # the default's recording, on the same runner, for the comparison beside it
            base = os.path.join(ROOT, "tmp/sim-oracle", SCENARIOS[scn])
            for mode in MODES:
                out = os.path.join(OUT, "default", scn, f"compare_{mode}.txt")
                if os.path.exists(out) or not os.path.exists(os.path.join(base, "native_scenario.json")):
                    continue
                os.makedirs(os.path.dirname(out), exist_ok=True)
                trace = out[:-4] + ".jsonl"
                code, cmp_code, text = run_and_compare(runner, os.path.join(base, "native_scenario.json"), os.path.join(base, "oracle_trace.jsonl"), mode, trace)
                open(out, "w").write(text)
                os.remove(trace)


def cmd_report(args):
    """One line per recording and mode: the multiplied run's headline numbers, the
    default recording's beside them (sim/tests/corpus "ref" recordings on this runner)."""
    failed = 0
    for name in chosen(args.sets):
        for scn in SCENARIOS:
            for mode in MODES:
                path = os.path.join(OUT, name, scn, f"compare_{mode}.txt")
                base = os.path.join(OUT, "default", scn, f"compare_{mode}.txt")
                if not os.path.exists(path):
                    print(f"{name:7} {scn:16} {mode:5} not run")
                    continue
                got = metrics(open(path).read())
                want = metrics(open(base).read()) if os.path.exists(base) else {}
                rng = got.get("rng", "")
                ok = rng.startswith("0/") or (not rng and not want.get("rng"))
                failed += not ok
                cells = "  ".join(f"{k} {got[k]}" + (f" [{want[k]}]" if k in want else "") for k in got)
                print(f"{name:7} {scn:16} {mode:5} {'ok ' if ok else 'RNG'} {cells}")
    print("MULTIPLIER_RUNS_" + ("PASS" if failed == 0 else f"FAIL {failed} with the random stream apart"))
    return 1 if failed else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("export")
    p.add_argument("sets", nargs="*")
    p.set_defaults(func=cmd_export)
    p = sub.add_parser("record")
    p.add_argument("sets", nargs="*")
    p.add_argument("--only", action="append", help="one scenario (repeatable)")
    p.add_argument("--again", action="store_true")
    p.add_argument("--timeout", type=int, default=1800)
    p.set_defaults(func=cmd_record)
    p = sub.add_parser("replay")
    p.add_argument("runner")
    p.add_argument("sets", nargs="*")
    p.add_argument("--only", action="append")
    p.set_defaults(func=cmd_replay)
    p = sub.add_parser("report")
    p.add_argument("sets", nargs="*")
    p.set_defaults(func=cmd_report)
    args = parser.parse_args()
    return args.func(args) or 0


if __name__ == "__main__":
    sys.exit(main())
