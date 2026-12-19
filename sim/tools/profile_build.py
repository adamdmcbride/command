#!/usr/bin/env python3
"""Builds the simulation with a recorded profile (PGO) and link time optimisation (clang).

  profile_build.py [--build DIR] [--arch arm64|x86_64] [--targets barsim_run,...] [--jobs N]
                   [--no-lto] [--profile-only]

Off by default: no other build trains or uses a profile. A build uses one with
-DBARSIM_PGO=FILE.profdata (CMakeLists.txt; the Godot binding too, which builds the core
through sim/). No result changes: the floating-point rules of the core and of Lua stay
(-ffp-contract=off, no fast math), a profile only moves code and decides what is inlined.

1. DIR/train: built with -DBARSIM_PGO=generate.
2. The training: fixed scenes of the units under all of the gadgets, one thread, each
   from the recorded match tests/counter_gate.py starts from (fight, move, idle, unit
   creation and destruction). Since Lua's table keys go by serial numbers, not
   addresses, two trainings record the same counts: the profile's digest is printed and
   is the same every time on one machine.
3. DIR/barsim.profdata, and DIR/use: built with -DBARSIM_PGO=that -DBARSIM_LTO=ON.

Prints PROFILE_BUILD_PASS profile=<digest> and the programs' digests; exit code 0, or 0
and PROFILE_BUILD_SKIPPED without the game's data, the recording or clang's tools.
Standard library only."""
import argparse
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "sim/tests"))
import counter_gate  # noqa: E402

# (scene, units, frames)
TRAINING = [("fight", 400, 700), ("fight", 100, 500), ("move", 400, 600), ("idle", 200, 300), ("churn", 200, 300)]


def profdata():
    if shutil.which("xcrun"):
        found = subprocess.run(["xcrun", "-f", "llvm-profdata"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        if found.returncode == 0:
            return found.stdout.strip()
    return shutil.which("llvm-profdata")


def build(directory, targets, jobs, *options):
    subprocess.run(["cmake", "-S", os.path.join(ROOT, "sim"), "-B", directory, "-G", "Ninja", *options], check=True, stdout=subprocess.DEVNULL)
    for target in targets:
        done = subprocess.run(["cmake", "--build", directory, "--target", target, "-j", str(jobs)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if done.returncode != 0:
            sys.exit(done.stdout[-4000:])


def digest(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest()[:16]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=os.path.join(ROOT, "sim/build-profile.nosync"))
    ap.add_argument("--arch", default="")
    ap.add_argument("--targets", default="barsim_run")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument("--no-lto", action="store_true")
    ap.add_argument("--profile-only", action="store_true")
    args = ap.parse_args()
    tool = profdata()
    if tool is None or not os.path.exists(counter_gate.BASE) or not os.path.exists(os.path.join(ROOT, "sim/data.nosync/defs.json")):
        print("PROFILE_BUILD_SKIPPED no llvm-profdata, game data or recording")
        return 0
    arch = ["-DCMAKE_OSX_ARCHITECTURES=" + args.arch] if args.arch else []
    run = ["arch", "-" + args.arch] if args.arch and args.arch != platform.machine() else []
    train = os.path.join(args.build, "train")
    build(train, ["barsim_run"], args.jobs, "-DBARSIM_PGO=generate", *arch)
    raw = []
    for kind, count, frames in TRAINING:
        scenario = json.load(open(counter_gate.BASE))
        for key in ("projectiles", "unitProbes"):
            scenario.pop(key, None)
        scenario.update(frames=frames, orders=[], probe=counter_gate.probe(kind, count))
        path = os.path.join(args.build, "%s%d.json" % (kind, count))
        json.dump(scenario, open(path, "w"))
        raw.append(os.path.join(args.build, "%s%d.profraw" % (kind, count)))
        subprocess.run([*run, os.path.join(train, "barsim_run"), path, os.devnull, "--lua=all", "--lua-gaia", "--threads=1"], cwd=ROOT,
                       env=dict(os.environ, LLVM_PROFILE_FILE=raw[-1]), check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    profile = os.path.join(args.build, "barsim.profdata")
    subprocess.run([tool, "merge", "-o", profile, *raw], check=True)
    print("profile %s %s" % (profile, digest(profile)))
    if not args.profile_only:
        use = os.path.join(args.build, "use")
        build(use, args.targets.split(","), args.jobs, "-DBARSIM_PGO=" + profile, "-DBARSIM_LTO=" + ("OFF" if args.no_lto else "ON"), *arch)
        for target in args.targets.split(","):
            print("built %s %s" % (os.path.join(use, target), digest(os.path.join(use, target))))
    print("PROFILE_BUILD_PASS profile=%s" % digest(profile))
    return 0


if __name__ == "__main__":
    sys.exit(main())
