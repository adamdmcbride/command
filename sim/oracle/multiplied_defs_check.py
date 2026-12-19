#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""The native multiplier definitions (barsim_defs make, sim/lua/src/multiplied_defs.cpp)
against Recoil's own exports (CX-PORT-3, R-0396).

  multiplied_defs_check.py BARSIM_DEFS [--data sim/data.nosync] [--out DIR]

1. Self-check: BAR's base definitions and every exported variant (Legion, Raptors,
   ...) with no multipliers: the native run of BAR's Lua gives every value the files
   hold for the fields multipliers reach (barsim_defs fails on any mismatch), and
   with multipliers on each variant too.
2. The multiplier sets of multiplier_runs.py (mult_a, mult_b): every value of the
   five files that exists in the base files, against Recoil's own export of that set
   (sim/data.nosync/variants/<set>, export_variant.py). A float the export writes with
   nine decimals counts as the same float.
3. With --ai-export (Recoil's AI definition answers for the base definitions,
   BarsimDefExport): the set's patched answers (ai_def_export.json) against Recoil's own
   answers under the set (tmp/sim-oracle/multipliers/<set>/barb_defs/def_export.json,
   sim/scenarios/barb_def_export_<set>.json): every entry of every unit and weapon.

Prints MULTIPLIED_DEFS_PASS or MULTIPLIED_DEFS_FAIL; exit 0 or 1.
"""
import argparse
import collections
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from multiplier_runs import SETS  # noqa: E402

FILES = [("defs.json", "unitDefs"), ("combat_defs.json", "units"), ("combat_defs.json", "weaponDefs"),
         ("sensor_defs.json", "units"), ("lua/lua_unitdefs.json", None), ("lua/lua_weapondefs.json", None)]


def load(path):
    # (lua_weapondefs.json holds bytes that are not UTF-8)
    return json.loads(open(path, "rb").read().decode("utf-8", "surrogateescape"))


def f32(x):
    return struct.unpack("f", struct.pack("f", x))[0]


def same(a, b):
    if isinstance(a, bool) or isinstance(b, bool) or not isinstance(a, (int, float)) or not isinstance(b, (int, float)):
        return a == b
    if a == b:
        return True
    try:
        if f32(a) == f32(b):
            return True
    except OverflowError:
        pass
    return abs(a - b) <= 5e-10 * max(1.0, abs(b))


def walk(base, made, want, path, out):
    if isinstance(base, dict):
        for k in base:
            if isinstance(made, dict) and isinstance(want, dict) and k in made and k in want:
                walk(base[k], made[k], want[k], path + (k,), out)
    elif isinstance(base, list):
        if isinstance(made, list) and isinstance(want, list) and len(made) == len(want) == len(base):
            for i, b in enumerate(base):
                walk(b, made[i], want[i], path + ("[]",), out)
    else:
        out["fields"] += 1
        if not same(base, want):
            out["changed by Recoil"] += 1
        if not same(made, want):
            out["differ"] += 1
            if len(out.setdefault("examples", [])) < 10:
                out["examples"].append(".".join(path) + f": {made} vs {want}")


def compare(data, made, want):
    out = collections.Counter()
    for name, key in FILES:
        b, m, w = (load(os.path.join(d, name)) for d in (data, made, want))
        if key:
            b, m, w = b[key], m[key], w[key]
        m = {d["name"]: d for d in m}
        w = {d["name"]: d for d in w}
        for row in b:
            if row["name"] in m and row["name"] in w:
                sub = collections.Counter()
                walk(row, m[row["name"]], w[row["name"]], (name, row["name"]), sub)
                for k, v in sub.items():
                    if k == "examples":
                        out.setdefault("examples", []).extend(v)
                    else:
                        out[k] += v
    return out


def same_deep(a, b):
    if isinstance(a, list) and isinstance(b, list):
        return len(a) == len(b) and all(same_deep(x, y) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return a.keys() == b.keys() and all(same_deep(a[k], b[k]) for k in a)
    return same(a, b)


def compare_ai(made, want):
    """(entries, differing, examples) over every unit and weapon entry"""
    ours, theirs = load(made), load(want)
    entries, differ, examples = 0, 0, []
    for table in ("unit", "weapon"):
        for key, row in theirs[table].items():
            for entry, value in row.items():
                entries += 1
                if not same_deep(ours[table].get(key, {}).get(entry), value):
                    differ += 1
                    if len(examples) < 10:
                        examples.append(f"{table} {key} {entry}")
    return entries, differ, examples


def make(tool, vfs, data, out, base, options, ai_export=None):
    os.makedirs(out, exist_ok=True)
    cmd = [tool, "make", "--vfs", vfs, "--data", data, "--out", out]
    if ai_export:
        cmd += ["--ai-export", ai_export]
    for k, v in base.items():
        cmd += ["--base", f"{k}={v}"]
    cmd += [f"{k}={v}" for k, v in options.items()]
    run = subprocess.run(cmd, capture_output=True, text=True)
    last = (run.stdout.strip().splitlines() or [run.stderr.strip()])[-1]
    return run.returncode == 0, last


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("tool")
    parser.add_argument("--data", default=os.path.join(SIM, "data.nosync"))
    parser.add_argument("--out")
    parser.add_argument("--ai-export", help="Recoil's AI definition answers for the base definitions")
    args = parser.parse_args()
    data = os.path.abspath(args.data)
    vfs = os.path.join(data, "vfs")
    out = args.out or tempfile.mkdtemp(prefix="multiplied_defs_")
    failed = 0
    try:
        some = {"multiplier_weapondamage": "2", "multiplier_maxvelocity": "1.5", "multiplier_buildpower": "0.5"}
        checks = [("base", data, {}, {}), ("base+mult", data, {}, some)]
        if args.ai_export:
            checks.append(("base+mult+ai", data, {}, some))
        variants = os.path.join(data, "variants")
        for name in sorted(os.listdir(variants)) if os.path.isdir(variants) else []:
            info = os.path.join(variants, name, "variant.json")
            if name in SETS or not os.path.exists(info):
                continue
            opts = json.load(open(info))["modOptions"]
            checks.append((name, os.path.join(variants, name), opts, {}))
            checks.append((name + "+mult", os.path.join(variants, name), opts, some))
        for label, where, base, options in checks:
            ok, last = make(args.tool, vfs, where, os.path.join(out, label), base, options,
                            args.ai_export if label.endswith("+ai") else None)
            failed += not ok
            print(f"self-check {label:22} {'ok ' if ok else 'BAD'} {last}", flush=True)
        for name, options in SETS.items():
            want = os.path.join(variants, name)
            if not os.path.isdir(want):
                print(f"set {name}: no export (export_variant.py)")
                failed += 1
                continue
            made = os.path.join(out, name)
            ok, last = make(args.tool, vfs, data, made, {}, options, args.ai_export)
            if not ok:
                failed += 1
                print(f"set {name} BAD {last}")
                continue
            got = compare(data, made, want)
            failed += got["differ"] != 0
            print(f"set {name:6} {'ok ' if got['differ'] == 0 else 'BAD'} fields {got['fields']} changed by Recoil "
                  f"{got['changed by Recoil']} differ {got['differ']} ({last})")
            for e in got.get("examples", []):
                print("   ", e)
            if args.ai_export:
                recoil = os.path.join(SIM, "..", "tmp/sim-oracle/multipliers", name, "barb_defs/def_export.json")
                if not os.path.exists(recoil):
                    print(f"set {name}: no Recoil AI answers ({recoil})")
                    failed += 1
                    continue
                entries, differ, examples = compare_ai(os.path.join(made, "ai_def_export.json"), recoil)
                failed += differ != 0
                print(f"set {name:6} {'ok ' if differ == 0 else 'BAD'} AI answers: {entries} entries, differ {differ}")
                for e in examples:
                    print("   ", e)
    finally:
        if not args.out:
            shutil.rmtree(out, ignore_errors=True)
    print("MULTIPLIED_DEFS_" + ("PASS" if failed == 0 else f"FAIL {failed}"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
