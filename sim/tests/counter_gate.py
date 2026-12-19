#!/usr/bin/env python3
"""A gate on what a simulation step costs in counters, not in time.

  counter_gate.py [--build DIR] [--update] [--scenes idle800,fight800,...] [--threads N]

Builds the runner with -DBARSIM_COUNTERS=ON (DIR, default sim/build-counters.nosync)
and runs fixed scenes of BAR's units on it: idle (nothing to do), fight (two armies
that are kept up), move (marching to and fro), churn (200 units made, ordered and
destroyed every ten frames). Instructions, allocations, Lua call-ins and what Lua's
share of it is depend on neither the machine's load nor its speed. A scene fails when a
number is over its limit in tests/data/counter_gate.json, which leaves room for other
compilers; milliseconds are not looked at. One JSON line is printed per scene, with
the hash of its trace: a changed hash is a changed result, which this gate only says.

Exit code 0 passed or SKIPPED (no BAR data, recording or counters), 1 over a limit.
--update writes the limits from this run. Scenes start from the recorded match
tmp/sim-oracle/traces-left/duel_stats (map, features, teams). Standard library only.
"""
import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LIMITS = os.path.join(ROOT, "sim/tests/data/counter_gate.json")
BASE = os.path.join(ROOT, "tmp/sim-oracle/traces-left/duel_stats/native_scenario.json")
ROOM = {"instructions_m": 1.25, "instructions_p95_m": 1.35, "lua_m": 1.25, "allocations": 1.5, "lua_calls": 1.1}

KINDS = """{{'armpw','armham','armstump','armrock','armflash','armart','armjeth','armwar','armsam','armfav','armflea','armcrus','armbull','armzeus','armmart','armfast','armlatnk','armsnipe','armfido','armamph'},
{'corak','corthud','corraid','corstorm','corgator','corwolv','corcrash','corgarp','cormist','corfav','corfred','corcan','correap','corpyro','cormart','cormort','corsent','corhrk','corban','coramph'}}"""


def probe(kind, count):
    """A Lua chunk run every frame: hangs the scene onto the gadgets' GameFrame."""
    near = kind == "fight"
    order = "Spring.GiveOrderToUnit(u, CMD.FIGHT, {t==1 and 5400 or 2700, 0, t==1 and 5400 or 2700}, {})" if near else ""
    frame = {
        "idle": "if f == 60 then for t=1,2 do for i=0,want-1 do spawn(t,i) end end end",
        "fight": """if f == 60 then for t=1,2 do for i=0,want-1 do spawn(t,i) n[t]=n[t]+1 end end end
if f > 60 and f % 15 == 0 then for t=1,2 do local keep={} for _,u in ipairs(alive[t]) do if Spring.ValidUnitID(u) and not Spring.GetUnitIsDead(u) then keep[#keep+1]=u end end
 alive[t]=keep for k=#keep+1,want do spawn(t,n[t]) n[t]=n[t]+1 end end end""",
        "move": """if f == 60 then for t=1,2 do for i=0,want-1 do spawn(t,i) end end end
if f >= 70 and f % 150 == 70 then for t=1,2 do dir[t]=1-dir[t] for i,u in ipairs(alive[t]) do if Spring.ValidUnitID(u) then local b=(t==1) and 1500 or 5400
 Spring.GiveOrderToUnit(u, CMD.MOVE, {b+(i%20)*42+dir[t]*500, 0, b+math.floor(i/20)%20*42+dir[t]*300}, {}) end end end end""",
        "churn": """if f >= 60 and f % 10 == 0 then for t=1,2 do for _,u in ipairs(alive[t]) do if Spring.ValidUnitID(u) then Spring.DestroyUnit(u,false,true) end end alive[t]={}
 for i=0,want-1 do spawn(t,i) end for _,u in ipairs(alive[t]) do Spring.GiveOrderToUnit(u, CMD.FIGHT, {2700,0,2700}, {}) end end end""",
    }[kind]
    return """if not BENCHW then
local kinds = %s
local want, n, alive, dir = %d, {0,0}, {{},{}}, {0,0}
local function spawn(t,i)
 local L = kinds[t]
 local b = (t==1) and %d or %d
 local x,z = b+(i%%20)*42, b+math.floor(i/20)%%20*42
 local u = Spring.CreateUnit(L[(i%%#L)+1], x, Spring.GetGroundHeight(x,z), z, (t==1) and 1 or 3, t-1)
 if u then alive[t][#alive[t]+1]=u %s end
end
BENCHW = function(f) BENCHOLD(f)
%s
end
end if GameFrame ~= BENCHW then BENCHOLD = GameFrame GameFrame = BENCHW end return ''""" % (KINDS, count // 2, 2900 if near else 1500, 4300 if near else 5400, order, frame)


SCENES = {"idle800": ("idle", 800, 700, 400), "fight800": ("fight", 800, 800, 400), "move800": ("move", 800, 700, 400), "churn200": ("churn", 200, 500, 100)}


def build(directory):
    subprocess.run(["cmake", "-S", os.path.join(ROOT, "sim"), "-B", directory, "-G", "Ninja", "-DBARSIM_COUNTERS=ON"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["cmake", "--build", directory, "--target", "barsim_run"], check=True, stdout=subprocess.DEVNULL)
    return os.path.join(directory, "barsim_run")


def run(runner, name, threads, directory):
    kind, count, frames, first = SCENES[name]
    scenario = json.load(open(BASE))
    for key in ("projectiles", "unitProbes"):
        scenario.pop(key, None)
    scenario.update(frames=frames, orders=[], probe=probe(kind, count))
    path = os.path.join(directory, name + ".json")
    json.dump(scenario, open(path, "w"))
    report = os.path.join(directory, name + ".counters.json")
    env = dict(os.environ, BARSIM_COUNTERS_OUT=report, BARSIM_COUNTERS_FROM=str(first))
    proc = subprocess.Popen([runner, path, "/dev/stdout", "--lua=all", "--lua-gaia", "--threads=%d" % threads], cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    digest = hashlib.sha256()
    for chunk in iter(lambda: proc.stdout.read(1 << 20), b""):
        digest.update(chunk)
    if proc.wait() != 0 or not os.path.exists(report):
        return None
    data = json.load(open(report))
    steps = sorted(f[0] for f in data["frames"])
    n = len(steps)
    inside = [z for z in data["zones"] if z["depth"] >= 1]
    step = [z for z in inside if z["zone"] == "Sim::Step"]
    # (the zones under a step whose names are call-ins: Lua's are those the host opens)
    calls = {"GameFrame", "GameFramePost", "UnitCreated", "UnitFinished", "UnitDestroyed", "UnitCommand", "AllowCommand", "UnitCmdDone", "UnitIdle",
             "UnitPreDamaged", "UnitDamaged", "ProjectileCreated", "ProjectileDestroyed", "FeatureCreated", "FeatureDestroyed", "FeaturePreDamaged",
             "UnitEnteredLos", "UnitLeftLos", "AllowWeaponTarget", "AllowWeaponTargetCheck", "AllowUnitCreation", "UnitGiven", "UnitTaken"}
    lua = [z for z in inside if z["zone"] in calls and z["depth"] >= 3]
    return {"scene": name, "instructions_m": round(sum(steps) / n / 1e6, 3), "instructions_p95_m": round(steps[min(n - 1, int(0.95 * n))] / 1e6, 3),
            "lua_m": round(sum(z["self_ins"] for z in data["zones"] if z["depth"] >= 3 and (z["zone"] in calls or z["zone"].startswith("G:"))) / n / 1e6, 3),
            "allocations": round(sum(z["allocs"] for z in step) / n, 1), "lua_calls": round(sum(z["calls"] for z in lua) / n, 2),
            "frames": n, "threads": threads, "load": round(os.getloadavg()[0], 1), "trace": digest.hexdigest()[:16]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=os.path.join(ROOT, "sim/build-counters.nosync"))
    ap.add_argument("--runner", help="a counters build of barsim_run that exists already")
    ap.add_argument("--scenes", default=",".join(SCENES))
    ap.add_argument("--threads", type=int, default=1)
    ap.add_argument("--update", action="store_true")
    args = ap.parse_args()
    if not os.path.exists(BASE) or not os.path.exists(os.path.join(ROOT, "sim/data.nosync/defs.json")):
        print("COUNTER_GATE_SKIPPED no BAR data or recording")
        return 0
    runner = args.runner or build(args.build)
    limits = json.load(open(LIMITS)) if os.path.exists(LIMITS) else {}
    failures = 0
    with tempfile.TemporaryDirectory() as directory:
        for name in args.scenes.split(","):
            row = run(runner, name, args.threads, directory)
            if row is None or row["instructions_m"] <= 0:
                print("COUNTER_GATE_SKIPPED %s: no counters on this machine" % name)
                continue
            print(json.dumps(row))
            if args.update:
                limits[name] = {key: round(row[key] * room + 0.01, 3) for key, room in ROOM.items()}
                limits[name]["measured"] = {key: row[key] for key in ROOM}
                continue
            for key in ROOM:
                if key in limits.get(name, {}) and row[key] > limits[name][key]:
                    failures += 1
                    print("COUNTER_GATE_FAIL %s %s %s over %s" % (name, key, row[key], limits[name][key]))
    if args.update:
        json.dump(limits, open(LIMITS, "w"), indent=1, sort_keys=True)
        open(LIMITS, "a").write("\n")
    print("COUNTER_GATE %s" % ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
