#!/usr/bin/env python3
"""Compare each native PvE wave, combatant and match outcome to its recorded Recoil match.

From Codex's eb8c50c49 (sim/oracle/test_pve_readiness.py), on the engine's compare_traces.py
(rng_gate, from his 1898aa3cc). Not in the default suite: it fails, visibly, until the
Raptors and Scavengers recordings match (docs/PVE_READINESS.md). The native trace of a case
is written to a temporary folder (about 0.7 GB) and removed after.
"""
import argparse
import hashlib
import json
import math
import re
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path, PurePosixPath

sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python3 -I leaves the folder out)
from compare_traces import COMBAT_PROJECTILE_FIELDS, first_unsupported, rng_gate


def require(condition, message):
    if not condition:
        raise ValueError(message)


def verify_file(path, expected):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            h.update(block)
    require(h.hexdigest() == expected, f"{path}: recording digest differs")


def run(command):
    result = subprocess.run([str(part) for part in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    require(result.returncode == 0, f"{command[0]} exited {result.returncode}\n{result.stdout[-3000:]}")
    return result.stdout


ROOT = Path(__file__).resolve().parents[2]
FRAMES = 9000
UNIT = ("index", "def", "team", "x", "y", "z", "vx", "vy", "vz", "heading", "health", "build_progress")
SHOT = ("id", *COMBAT_PROJECTILE_FIELDS)
SPAWN = ("id", "def", "team", "x", "y", "z", "facing")
PINS = {
    "raptors": {
        "scenario": "9b0a623d13966378e6ede763443702fea719c15e5f5644cd23a70bd026503b11",
        "trace": "1ec5c7a0e808d16cf001939c5a4a3d37be0bb7a47e34a3531c596cb40e38496d",
        "rng": "5c0a62b20aee4077223745b46c33c2ba2c71b16589fb739b7403c35994c6c230",
        "gadget": "raptor_spawner_defense.lua", "line": 931, "errors": 42,
        "script_hash": "18f6b14c1ee361a55decb8c738483cd6c702bc7eb58152bcfa5fb4c85315b51d",
    },
    "scavengers": {
        "scenario": "4a73f39e4b34dcc6f75a0c294bda282fdb889a6e2058b26884c4e921d85dbefd",
        "trace": "1996e06db9a212da0cf4f658fbe91962ac3a37d6f4d6672e77740fb6f715500b",
        "rng": "2fd4a86dd403d45ce567bdc4f8dd31ee73f6a4627554af5f2c570523fcf38b10",
        "gadget": "scav_spawner_defense.lua", "line": 1073, "errors": 78,
        "script_hash": "15c302dca4b687c730ef0fbe0a3c34c669f9d4eb5e79db67e06bfbd13198a3ba",
    },
}


def row_difference(native, oracle, fields):
    def by_id(rows):
        result = {row[0]: row for row in rows}
        require(len(rows) == len(result) and all(len(row) == len(fields) for row in rows), "invalid trace row")
        return result

    a, b = by_id(native), by_id(oracle)
    for key in sorted(a.keys() | b.keys()):
        if key not in a or key not in b:
            return {"id": key, "field": "presence", "native": a.get(key), "oracle": b.get(key)}
        for field, x, y in zip(fields, a[key], b[key]):
            # The runner prints 9 significant digits, the widget 9 decimal places.
            if not math.isclose(x, y, rel_tol=5e-9, abs_tol=1e-7):
                return {"id": key, "field": field, "native": x, "oracle": y}
    if fields == SPAWN and [r[0] for r in native] != [r[0] for r in oracle]:
        return {"field": "creation order", "native": list(a), "oracle": list(b)}
    return None


def checked_frame(stream, number):
    row = json.loads(next(stream, "null"))
    require(row and type(row.get("f")) is int and row["f"] == number and isinstance(row.get("u"), list),
            f"missing or malformed frame {number}")
    return row


def note_events(totals, outcome, row, frame, next_native=None):
    for unit_id, definition, team, *_ in row.get("uc", []):
        if team == 1:
            totals[definition] += 1
    # The widget sees a gadget's GameFrame events one row earlier.
    for key in ("td", "go"):
        if key in row:
            outcome.append((frame, key, row[key]))
        if next_native and key + "0" in next_native:
            outcome.append((frame, key, next_native[key + "0"]))


def compare_match(native, oracle, names):
    unsupported = first_unsupported(native, oracle)
    require(unsupported is None, f"unsupported unit in match: {unsupported}")
    issues = {}
    counts = [Counter(), Counter()]
    events = [[], []]
    rng_samples = {}
    opponents = [set(), set()]
    first_shots = [None, None]
    at_win = [None, None]
    created = []
    known_units = {}
    with native.open() as a, oracle.open() as b:
        nh, oh = json.loads(next(a)), json.loads(next(b))
        for header, source in [(nh, "barsim"), (oh, "recoil_oracle")]:
            require(header.get("schema") == "barsim.trace.v1" and header.get("source") == source
                    and header.get("frames") == FRAMES, f"invalid {source} header")
        prev = checked_frame(a, 0)
        checked_frame(b, 0)
        for f in range(FRAMES - 1):
            after, ref = checked_frame(a, f + 1), checked_frame(b, f + 1)
            rng_samples[f] = (prev.get("rng"), prev.get("rngResyncs"))
            spawned = ref.get("uc", [])
            for unit in spawned:
                known_units[unit[0]] = (names[unit[1]], unit[2])
                created.append(unit[0])
            note_events(counts[0], events[0], prev, f, after)
            note_events(counts[1], events[1], ref, f)
            native_shots = after.get("pjs", prev.get("pj", []))
            for side, row, shots in [(0, prev, native_shots), (1, ref, ref.get("pj", []))]:
                for uid, _, team, *_ in row.get("uc", []):
                    opponents[side].discard(uid)
                    if team == 1:
                        opponents[side].add(uid)
                if first_shots[side] is None:
                    first_shots[side] = next(((f, s[0], s[1], s[-1]) for s in shots
                                             if s[1] >= 0 and s[-1] in opponents[side]), None)
                if at_win[side] is None and any(event[1] == "go" for event in events[side]):
                    at_win[side] = sum(counts[side].values())
            removed = prev.get("ud", []) + after.get("ud0", [])
            if "unit_removals" not in issues and removed != ref.get("ud", []):
                issues["unit_removals"] = {"native_frame": f, "oracle_frame": f + 1,
                                           "native": removed, "oracle": ref.get("ud", [])}
            for label, left, right, fields in [
                    ("unit", prev["u"], ref["u"], UNIT),
                    ("projectile", native_shots, ref.get("pj", []), SHOT),
                    ("spawn", prev.get("uc", []), spawned, SPAWN)]:
                if label in issues:
                    continue
                diff = row_difference(left, right, fields)
                if diff:
                    diff.update(native_frame=f, oracle_frame=f + 1)
                    if label == "unit":
                        index = diff["id"]
                        uid = created[index - 1000] if 1000 <= index < 1000 + len(created) else None
                        if 0 <= index < len(oh["unitIds"]):
                            uid = oh["unitIds"][index]
                        unit = next((u for u in ref["u"] if u[0] == index), None)
                        if unit is not None:
                            diff.update(unit_id=uid, definition=names[unit[1]], team=unit[2])
                    if label == "projectile" and isinstance(diff["oracle"], list):
                        owner = diff["oracle"][-1]
                        diff.update(owner_id=owner, owner=known_units.get(owner))
                    issues[label] = diff
            prev = after
        rng_samples[FRAMES - 1] = (prev.get("rng"), prev.get("rngResyncs"))
        require(not a.read().strip() and not b.read().strip(), "unexpected extra frames")

    rng = rng_gate(native, oracle, 46)
    if rng["frames_differ"]:
        issues["rng"] = {"first_frame": rng["first_differing_frame"], "different": rng["frames_differ"]}
    if events[0] != events[1] or not any(e[1] == "go" for e in events[0]):
        issues["outcome"] = events
    if None in first_shots or first_shots[0] != first_shots[1]:
        issues["team_1_first_shot"] = first_shots
    if counts[0] != counts[1] or min(map(len, counts)) < 2:
        issues["team_1_spawns"] = [{names[k]: v for k, v in side.items()} for side in counts]
    return {"team_1_created": [sum(c.values()) for c in counts], "team_1_distinct_defs": list(map(len, counts)),
            "team_1_created_at_win": at_win, "team_1_first_shot": first_shots,
            "native_events": events[0], "oracle_events": events[1], "issues": issues}


def check_case(case, recordings, data, runner, work, extra=()):
    pin = PINS[case]
    folder = recordings / ("pve_" + case)
    oracle = folder / "oracle_trace.jsonl"
    verify_file(oracle, pin["trace"])
    verify_file(folder / "oracle_rng.json", pin["rng"])
    scenario = json.loads((folder / "native_scenario.json").read_text())
    # Recorded scenarios contain the exporting machine's absolute data prefix.
    old = PurePosixPath(scenario["defs"]).parents[2].as_posix() + "/"
    normalized = json.dumps(scenario, sort_keys=True, separators=(",", ":")).replace(old, "DATA/")
    require(hashlib.sha256(normalized.encode()).hexdigest() == pin["scenario"], "fixture setup differs")
    new_prefix = json.dumps(data.resolve().as_posix() + "/")[1:-1]
    relocated = json.loads(normalized.replace("DATA/", new_prefix))
    settings = Path(relocated["defs"]).parent
    definitions = json.loads((settings / "defs.json").read_text())
    require(definitions["engine"] == "2026.06.08" and definitions["game"] == "Beyond All Reason test-30013-3ca00a0",
            "unexpected BAR or Recoil revision")
    verify_file(settings / "vfs/game/luarules/gadgets" / pin["gadget"], pin["script_hash"])
    names = {row["id"]: row["name"] for row in definitions["unitDefs"]}
    spec, trace, report = work / "scenario.json", work / "native.jsonl", work / "lua.tsv"
    spec.write_text(json.dumps(relocated))
    log = run([runner, spec, trace, "--lua=all", "--lua-gaia", "--sample=widget", f"--lua-report={report}", *extra])
    summary = compare_match(trace, oracle, names)
    records = report.read_text().splitlines()
    loaded = any(row.startswith("gadget\t" + pin["gadget"] + "\t") for row in records)
    errors = [row for row in records if row.startswith("error\t")]
    signature = (f'{pin["gadget"]}"]:{pin["line"]}: bad argument #2 to '
                 "'SetGameRulesParam' (number expected, got +-NaN (check your code for div0))")
    allowed = sum(signature in row for row in errors)
    if (not loaded or allowed != pin["errors"] or len(errors) != allowed
            or not re.search(rf"^BARSIM_LUA gadgets=\d+ load_failures=0 errors={allowed} api_gaps=0 ", log, re.M)):
        summary["issues"]["lua"] = {"spawner_loaded": loaded, "reference_errors": allowed, "total_errors": len(errors)}
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runner", type=Path, default=ROOT / "sim/build.nosync/barsim_run")
    parser.add_argument("--data", type=Path, default=ROOT / "sim/data.nosync")
    parser.add_argument("--recordings", type=Path, default=ROOT / "tmp/sim-oracle/traces-ai")
    parser.add_argument("--case", choices=PINS)
    parser.add_argument("--runner-option", action="append", default=[], help="passed on to the runner (e.g. --recoil-exact)")
    args = parser.parse_args()
    failed = False
    for case in [args.case] if args.case else PINS:
        try:
            with tempfile.TemporaryDirectory(prefix=f"barsim-{case}-") as directory:
                summary = check_case(case, args.recordings, args.data, args.runner.resolve(), Path(directory), args.runner_option)
            print(case, json.dumps(summary, sort_keys=True), flush=True)
            failed |= bool(summary["issues"])
        except (ValueError, OSError, KeyError, StopIteration, TypeError) as error:
            print(f"{case} failed: {error}", file=sys.stderr)
            failed = True
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
