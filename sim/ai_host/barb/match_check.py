#!/usr/bin/env python3
# Command Engine, Skirmish AI host (GPL v2 or later).
"""A BARb match on this machine, and the same match again on this or another one.

  match_check.py live   --runner BARSIM_RUN --host BARSIM_AI_HOST --library LIB --data DIR
                        --defs FILE --scenario SCENARIO --sim-data DIR --out DIR [--frames N]
  match_check.py replay --runner BARSIM_RUN --sim-data DIR --out DIR

live: BARb (the library, its own process) plays every team of SCENARIO; its orders and
every frame's state hash and random stream position are kept in --out (replay.json,
hashes.txt: no machine's paths in them), then played again without BARb: the same states.
replay: plays --out's replay.json here and compares with its hashes.txt: the same match on
another machine (cross_arch_check.py does both processors of one Mac). BARb itself is not
frame-reproducible (README.md, P1), so two live matches are not compared.
Prints BARB_MATCH_PASS or BARB_MATCH_FAIL.
"""
import argparse
import json
import os
import subprocess
import sys

MARK = "@SIM_DATA@"


def rows(path):
    out = []
    with open(path) as f:
        for line in f:
            row = json.loads(line)
            if "f" in row:
                out.append("%s %s %s" % (row["f"], row.get("hash"), row.get("rng")))
    return out


def run(command, out, name):
    with open(os.path.join(out, name + ".log"), "w") as log:
        return subprocess.call(command, stdout=log, stderr=subprocess.STDOUT, env=dict(os.environ, HOME=out))


def start_script(teams):
    lines = ["[game]", "{", "[player0]", "{", "name=Watcher;", "spectator=1;", "}"]
    for t in teams:
        lines += ["[team%d]" % t["team"], "{", "allyteam=%d;" % t["team"], "teamleader=0;", "side=%s;" % t["side"], "}",
                  "[allyteam%d]" % t["team"], "{", "numallies=0;", "}",
                  "[ai%d]" % t["team"], "{", "name=BARb;", "shortname=BARb;", "team=%d;" % t["team"], "host=0;", "version=stable;", "}"]
    return "\n".join(lines + ["gametype=Command;", "mapname=Angel Crossing 1.4;", "ishost=1;", "numplayers=1;",
                              "numteams=%d;" % len(teams), "numallyteams=%d;" % len(teams), "}"]) + "\n"


def replay(a, out):
    text = open(os.path.join(out, "replay.json")).read().replace(MARK, a.sim_data)
    here = os.path.join(out, "replay_here.json")
    open(here, "w").write(text)
    trace = os.path.join(out, "replay.jsonl")
    code = run([a.runner, here, trace], out, "replay")
    want = open(os.path.join(out, "hashes.txt")).read().split("\n")[:-1]
    got = rows(trace) if os.path.exists(trace) else []
    first = next((x for x, y in zip(want, got) if x != y), None)
    if first is not None or len(want) != len(got):
        return "replayed (exit %d, %d frames of %d), first different: %s" % (code, len(got), len(want), first)
    return ""


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", choices=("live", "replay"))
    for name in ("runner", "sim-data", "out"):
        p.add_argument("--" + name, required=True)
    for name in ("host", "library", "data", "defs", "scenario"):
        p.add_argument("--" + name)
    p.add_argument("--frames", type=int, default=3600)
    a = p.parse_args()
    for name in ("runner", "sim_data", "out", "host", "library", "data", "defs", "scenario"):
        if getattr(a, name):
            setattr(a, name, os.path.abspath(getattr(a, name)).replace("\\", "/"))
    out = a.out
    os.makedirs(out, exist_ok=True)
    packets = 0
    if a.what == "live":
        scenario = json.load(open(a.scenario))
        scenario["frames"] = a.frames
        scenario["syncedRng"] = {"seed": scenario.get("syncedRng", {}).get("seed", 1)}
        where = scenario["scripts"]           # (the simulation data of the machine that made it)
        live = os.path.join(out, "live.json")
        marked = json.dumps(scenario).replace(where, MARK)
        open(live, "w").write(marked.replace(MARK, a.sim_data))
        teams = scenario["matchTeams"]
        script = os.path.join(out, "script.txt")
        open(script, "w").write(start_script(teams))
        trace, orders = os.path.join(out, "live.jsonl"), os.path.join(out, "live.packets")
        command = [a.runner, live, trace] + ["--skirmish-ai=%d,%s,%s" % (t["team"], a.library, a.data) for t in teams]
        command += ["--skirmish-ai-option=%s=%s" % kv for kv in teams[0].get("aiOptions", {}).items()]
        command += ["--skirmish-ai-host=" + a.host, "--skirmish-ai-defs=" + a.defs, "--skirmish-ai-script=" + script, "--skirmish-ai-record=" + orders]
        code = run(command, out, "live")
        got = rows(trace) if os.path.exists(trace) else []
        frames = {}
        for line in open(orders) if os.path.exists(orders) else []:
            frame, packet = json.loads(line)
            frames.setdefault(frame, []).append(packet)
            packets += 1
        if len(got) < a.frames or not packets:
            print("BARB_MATCH_FAIL live: exit %d, %d frames, %d orders" % (code, len(got), packets))
            return 1
        if "the team plays on without its AI" in open(os.path.join(out, "live.log"), errors="replace").read():
            print("BARB_MATCH_FAIL live: BARb stopped (live.log)")
            return 1
        again = json.loads(marked)
        again["net"] = {"before": [], "frames": [[f, frames[f]] for f in sorted(frames)]}
        json.dump(again, open(os.path.join(out, "replay.json"), "w"))
        with open(os.path.join(out, "hashes.txt"), "w", newline="\n") as f:
            f.write("\n".join(got) + "\n")
    problem = replay(a, out)
    if problem:
        print("BARB_MATCH_FAIL " + problem)
        return 1
    print("BARB_MATCH_PASS %s frames=%d%s: every frame's state the same" % (a.what, len(open(os.path.join(out, "hashes.txt")).readlines()), " orders=%d" % packets if packets else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
