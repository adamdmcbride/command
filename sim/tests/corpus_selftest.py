#!/usr/bin/env python3
"""The corpus runner's and the layer checker's own test: planted faults must be found.

  corpus_selftest.py [--runner sim/build.nosync/barsim_run] [--keep]

On a scratch copy of the two shortest recordings of the manifest
(sim/tests/corpus/manifest.json), with the manifest's own expectations:
  1. unchanged: corpus_run.py passes;
  2. one float of the trace changed by a stand-in runner (the real runner, then one
     digit of one unit's x position altered on its way out): CHANGED, exit 1;
  3. a recording's scenario missing: MISSING, exit 1;
  4. a scenario's bytes changed (its trace would not be): INPUT, exit 1.
On a scratch copy of sim/'s sources, layer_check.py:
  5. passes unchanged;
  6. fails on an include of a higher layer (fmath.cpp -> sim.h), a Recoil header, a
     Godot header in the core, a game's name in the core, the core linking Lua.
Prints CORPUS_SELFTEST_PASS or CORPUS_SELFTEST_FAIL <what>; CORPUS_SELFTEST_SKIPPED
without recordings or runner. Standard library only.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.dirname(HERE)
ROOT = os.path.dirname(SIM)

PLANT = r'''import os, re, subprocess, sys, tempfile
real, args = sys.argv[1], sys.argv[2:]
scenario, out, rest = args[0], args[1], args[2:]
fd, tmp = tempfile.mkstemp(suffix=".jsonl"); os.close(fd)
rc = subprocess.run([real, scenario, tmp] + rest).returncode
lines = open(tmp, "rb").read().split(b"\n")
os.remove(tmp)
pat = re.compile(rb'("u":\[\[-?\d+,-?\d+,-?\d+,-?\d+\.\d*)(\d)')
done = False
for i in range(min(50, len(lines) - 1), len(lines)):
    m = pat.search(lines[i])
    if m:
        d = m.group(2)
        nd = b"1" if d != b"1" else b"2"
        lines[i] = lines[i][:m.start(2)] + nd + lines[i][m.end(2):]
        done = True
        break
if not done:
    sys.stderr.write("plant: no unit row found\n")
    sys.exit(97)
with open(out, "wb") as f:
    f.write(b"\n".join(lines))
sys.exit(rc)
'''


def run(cmd):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--runner", default=os.path.join(SIM, "build.nosync/barsim_run"))
    ap.add_argument("--manifest", default=os.path.join(HERE, "corpus/manifest.json"))
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    fails, skipped = [], None
    scratch = tempfile.mkdtemp(prefix="corpus-selftest-")
    try:
        # ---- the layer checker on a copy of the sources
        simcopy = os.path.join(scratch, "sim")
        rules = json.load(open(os.path.join(HERE, "layer_rules.json"), encoding="utf-8"))
        for d in rules["scan"]:
            src = os.path.join(SIM, d)
            if os.path.isdir(src):
                shutil.copytree(src, os.path.join(simcopy, d), ignore=shutil.ignore_patterns("*.nosync"), symlinks=True)
        os.makedirs(os.path.join(simcopy, "tests"), exist_ok=True)
        shutil.copy(os.path.join(HERE, "layer_rules.json"), os.path.join(simcopy, "tests/layer_rules.json"))
        shutil.copy(os.path.join(SIM, "CMakeLists.txt"), os.path.join(simcopy, "CMakeLists.txt"))
        check = [sys.executable, "-I", os.path.join(HERE, "layer_check.py"), "--sim", simcopy, "--rules", os.path.join(simcopy, "tests/layer_rules.json")]
        rc, out = run(check)
        if rc != 0:
            fails.append("layer check on an unchanged copy: " + out.strip().splitlines()[-1])
        plants = [
            ("core/src/fmath.cpp", '#include "barsim/sim.h"\n', "NEW INCLUDE core/src/fmath.cpp -> core/include/barsim/sim.h"),
            ("core/src/map.cpp", '#include "Sim/Units/Unit.h"\n', "[recoil]"),
            ("core/src/sim.cpp", "#include <godot_cpp/core/class_db.hpp>\n", "[godot]"),
            ("core/src/json.cpp", 'static const char* planted = "corcom";\n', "NEW TOKEN commander-name in core/src/json.cpp"),
            ("CMakeLists.txt", "target_link_libraries(barsim_core PRIVATE barsim_lua)\n", "NEW TARGET barsim_core: links barsim_lua"),
        ]
        for rel, line, expect in plants:
            path = os.path.join(simcopy, rel)
            before = open(path, encoding="utf-8").read()
            with open(path, "a", encoding="utf-8") as f:
                f.write("\n" + line)
            rc, out = run(check)
            if rc != 1 or expect not in out:
                fails.append("layer plant %s %r not found (exit %d): %s" % (rel, line.strip(), rc, out.strip().splitlines()[-1]))
            with open(path, "w", encoding="utf-8") as f:
                f.write(before)
        # a comment is not a violation
        path = os.path.join(simcopy, "core/src/json.cpp")
        before = open(path, encoding="utf-8").read()
        with open(path, "a", encoding="utf-8") as f:
            f.write('\n// armcom and #include "barsim/sim.h" in a comment\n/* corcom */\n')
        rc, out = run(check)
        if rc != 0:
            fails.append("layer check counted a comment: " + out.strip().splitlines()[-1])
        with open(path, "w", encoding="utf-8") as f:
            f.write(before)

        # ---- the corpus runner on a copy of two recordings
        recs = []
        if os.path.exists(args.manifest) and os.access(args.runner, os.X_OK):
            manifest = json.load(open(args.manifest, encoding="utf-8"))
            recs = [r for r in manifest["recordings"] if "plain" in r["modes"] and os.path.isfile(os.path.join(ROOT, r["path"]))]
        if len(recs) < 2:
            skipped = "corpus part: no manifest, runner (%s) or two recordings on disk" % args.runner
            raise SystemExit
        recs.sort(key=lambda r: (r["modes"]["plain"]["bytes"], r["path"]))
        pick = recs[:2]
        root = os.path.join(scratch, "root")
        os.makedirs(os.path.join(root, "sim/core/include/barsim"))
        shutil.copy(os.path.join(SIM, "core/include/barsim/state_hash.h"), os.path.join(root, "sim/core/include/barsim/state_hash.h"))
        small = dict(manifest)
        small["modes"] = {"plain": manifest["modes"]["plain"]}
        small["recordings"] = []
        for r in pick:
            new = dict(r)
            new["path"] = "tmp/sim-oracle/traces-selftest/%s/native_scenario.json" % r["path"].split("/")[-2]
            new["modes"] = {"plain": r["modes"]["plain"]}
            new.pop("ref", None)
            os.makedirs(os.path.dirname(os.path.join(root, new["path"])))
            shutil.copy(os.path.join(ROOT, r["path"]), os.path.join(root, new["path"]))
            small["recordings"].append(new)
        mpath = os.path.join(scratch, "manifest.json")
        json.dump(small, open(mpath, "w", encoding="utf-8"), indent=1)
        tmpdir = os.path.join(scratch, "pipes")
        os.makedirs(tmpdir)
        corpus = [sys.executable, "-I", os.path.join(HERE, "corpus_run.py"), "--root", root, "--manifest", mpath, "--threads", "1",
                  "--modes", "plain", "--jobs", "2", "--tmp", tmpdir]

        rc, out = run(corpus + ["--runner", "real=" + args.runner])
        if rc != 0 or "CORPUS_RUN_PASS" not in out:
            fails.append("unchanged corpus did not pass (exit %d): %s" % (rc, out.strip()))

        plant = os.path.join(scratch, "plant_runner")
        with open(plant + ".py", "w", encoding="utf-8") as f:
            f.write(PLANT)
        with open(plant, "w", encoding="utf-8") as f:
            f.write('#!/bin/sh\nexec "%s" -I "%s.py" "%s" "$@"\n' % (sys.executable, plant, os.path.abspath(args.runner)))
        os.chmod(plant, 0o755)
        rc, out = run(corpus + ["--runner", "planted=" + plant])
        if rc != 1 or out.count("CHANGED ") < 2:
            fails.append("one planted float was not found (exit %d): %s" % (rc, out.strip()))

        changed = os.path.join(root, small["recordings"][0]["path"])
        with open(changed, "ab") as f:
            f.write(b" ")
        rc, out = run(corpus + ["--runner", "real=" + args.runner])
        if rc != 1 or "INPUT   " not in out:
            fails.append("a changed scenario was not found (exit %d): %s" % (rc, out.strip()))

        os.remove(os.path.join(root, small["recordings"][1]["path"]))
        rc, out = run(corpus + ["--runner", "real=" + args.runner])
        if rc != 1 or "MISSING " not in out:
            fails.append("a missing scenario was not found (exit %d): %s" % (rc, out.strip()))
    except SystemExit:
        pass
    finally:
        if args.keep:
            print("kept", scratch)
        else:
            shutil.rmtree(scratch, ignore_errors=True)
    if fails:
        for f in fails:
            print("CORPUS_SELFTEST_FAIL " + f)
        return 1
    if skipped:
        print("CORPUS_SELFTEST_SKIPPED %s (layer plants passed)" % skipped)
        return 0
    print("CORPUS_SELFTEST_PASS planted float, missing scenario, changed scenario, 5 layer plants and a comment")
    return 0


if __name__ == "__main__":
    sys.exit(main())
