#!/usr/bin/env python3
"""Command's fair AI (AI-FAIR, sim/game_ext/include/barsim/fair_ai.h) against BAR's SimpleAI.

  fair_ai_check.py [--runner sim/build.nosync/barsim_run] [--frames 12000] [--keep DIR]

One match on Angel Crossing from BAR's own start with every gadget in Lua (the recorded
duel tmp/sim-oracle/traces-left/duel_long_s6, its team 1 played by the fair AI instead of
SimpleAI), run three times: twice at 1 thread and once at 4. Passes when
  - every frame's state hash is the same in the three runs;
  - the AI played: structures ordered (extractors, energy, its factory), units produced, a
    scout sent, a battlegroup launched, and its team has structures and an army;
  - it is fair by construction: the only call of fair_ai.cpp that changes the sim is
    GiveOrder (no resources given, no unit made, nothing set).
Prints FAIR_AI_CHECK_PASS (or _FAIL with the reasons; _SKIPPED without the data)."""
import json
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SIM = os.path.join(ROOT, "sim")
BASE = os.path.join(ROOT, "tmp/sim-oracle/traces-left/duel_long_s6/native_scenario.json")
SOURCE = os.path.join(SIM, "game_ext/src/fair_ai.cpp")
# what fair_ai.cpp may call on the Sim: GiveOrder, and questions that change nothing
READS = {
    "ActiveUnits", "GetUnit", "GetTeam", "TeamIds", "AllyTeamOf", "AllyTeamsAllied", "Defs", "GetMap", "Frame",
    "GetMetalMap", "Rules", "Pos2BuildPos", "TestUnitBuildSquare", "GroundBlocked", "GetUnitIsBuilding",
    "GetUnitsInRectangle", "UnitVisibleTo", "IsPosInLos", "Env",
}


def fail(reasons):
    print("FAIR_AI_CHECK_FAIL " + "; ".join(reasons))
    sys.exit(1)


def main():
    args = sys.argv[1:]
    runner = os.path.join(SIM, "build.nosync/barsim_run")
    frames = 12000
    keep = None
    while args:
        if args[0] == "--runner": runner = args[1]
        elif args[0] == "--frames": frames = int(args[1])
        elif args[0] == "--keep": keep = args[1]
        else: raise SystemExit("unknown argument " + args[0])
        args = args[2:]

    reasons = []
    called = set(re.findall(r"\bsim\.(\w+)\(", open(SOURCE).read()))
    writes = sorted(called - READS - {"GiveOrder"})
    if writes:
        reasons.append("fair_ai.cpp calls %s on the sim (only GiveOrder may change it)" % ",".join(writes))
    if "GiveOrder" not in called:
        reasons.append("fair_ai.cpp gives no orders")

    if not os.path.isfile(os.path.join(SIM, "data.nosync/defs.json")) or not os.path.isfile(BASE):
        if reasons: fail(reasons)
        print("FAIR_AI_CHECK_SKIPPED no BAR data under sim/data.nosync or no recorded duel under tmp/sim-oracle/traces-left")
        return

    work = keep or tempfile.mkdtemp(prefix="fair-ai-check.")
    os.makedirs(work, exist_ok=True)
    d = json.load(open(BASE))
    d["frames"] = frames
    d.pop("untilGameOver", None)
    for t in d["lua"]["teamSetup"]:
        if t["team"] == 1:
            t.update({"isAI": True, "luaAI": "", "aiName": "Easy (fair)"})
    d["fairAI"] = [{"team": 1, "level": "easy"}]
    text = re.sub(r'"[^"]*/sim/data\.nosync', '"' + SIM + '/data.nosync', json.dumps(d))
    scenario = os.path.join(work, "fair_vs_simple.json")
    open(scenario, "w").write(text)

    runs = [("1a", 1), ("1b", 1), ("4", 4)]
    procs = []
    for tag, threads in runs:
        err = open(os.path.join(work, "run_%s.err" % tag), "w")
        cmd = [runner, scenario, os.devnull, "--lua=all", "--lua-gaia", "--threads=%d" % threads, "--hash-log=" + os.path.join(work, "hash_%s.txt" % tag)]
        if threads > 1: cmd.append("--thread-jitter=7")
        procs.append((tag, subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=err), err))
    hashes = {}
    report = ""
    for tag, p, err in procs:
        code = p.wait()
        err.close()
        if code != 0:
            reasons.append("run %s exit %d" % (tag, code))
            continue
        hashes[tag] = [" ".join(line.split()[:2]) for line in open(os.path.join(work, "hash_%s.txt" % tag))]
        if tag == "1a": report = open(os.path.join(work, "run_1a.err")).read()
    if len(hashes) == 3:
        a = hashes["1a"]
        if len(a) != frames:
            reasons.append("%d hashed frames, not %d" % (len(a), frames))
        for tag in ("1b", "4"):
            if hashes[tag] != a:
                at = next((i for i, (x, y) in enumerate(zip(a, hashes[tag])) if x != y), min(len(a), len(hashes[tag])))
                reasons.append("run %s differs from 1a at hashed frame %d" % (tag, at))
    ai = re.search(r"^BARSIM_FAIR_AI (.*)$", report, re.M)
    team = re.search(r"^BARSIM_FAIR_AI_TEAM frame=\d+ team=1 (.*)$", report, re.M)
    if ai is None or team is None:
        reasons.append("no BARSIM_FAIR_AI report")
    else:
        v = dict(kv.split("=", 1) for kv in (ai.group(1) + " " + team.group(1)).split() if "=" in kv and not kv.startswith("base="))
        for key, least in (("build_orders", 8), ("produce_orders", 4), ("scout_orders", 1), ("groups_launched", 1), ("attack_orders", 1), ("structures", 6)):
            if int(v.get(key, "0")) < least:
                reasons.append("%s=%s (want %d or more)" % (key, v.get(key), least))
        if int(v.get("refused", "0")) != 0:
            reasons.append("%s orders refused" % v.get("refused"))
    if reasons:
        fail(reasons)
    last = hashes["1a"][-1].split()[-1]
    print("FAIR_AI_CHECK_PASS frames=%d runs=1,1,4_threads same_every_frame=1 last_hash=%s %s" % (frames, last, "thinks=" + ai.group(1).split(" thinks=")[1] if ai else ""))
    if keep is None:
        for name in os.listdir(work): os.remove(os.path.join(work, name))
        os.rmdir(work)


if __name__ == "__main__":
    main()
