#!/usr/bin/env python3
# Command Engine, Skirmish AI host (GPL v2 or later).
"""BARb on both processors (CX-PORT-3): a live BARb match on each, each replayed on the other.

  cross_arch_check.py --arm64 BUILD --x86 BUILD --library LIB --data DIR --defs FILE
                      --scenario SCENARIO --script STARTSCRIPT --out DIR [--frames N]

BUILD is a sim build folder with barsim_run and ai_host/barsim_ai_host (the x86_64
one runs under Rosetta: arch -x86_64). LIB is BARb's library holding both
processors (make_universal.sh), DIR BARb's data (AIInfo.lua, config/, script/),
FILE Recoil's definition answers (BarsimDefExport). For each processor:

  1. BARb plays every team of SCENARIO live (its own process, the host of that
     processor, the library's slice of that processor): trace and BARb's packets;
  2. the packets, as the match's network orders, are played with no AI on the
     same processor and on the other one: every frame's state hash and random
     stream position must be the live match's (a BARb match recorded on an Intel
     Mac is the same match on Apple's, and the other way round), and the two
     replays' traces byte-identical. (Live, BARb's orders come in at the top of
     the frame loop, a replay's after the trace's builder and factory rows are
     read, so those rows show an order a frame apart; the state is the same.)

BARb itself is not frame-reproducible (sim/ai_host/README.md, P1), so the two live
matches are not compared with each other beyond their first orders.
Prints CROSS_ARCH_PASS or CROSS_ARCH_FAIL; the logs stay in --out.
"""
import argparse
import hashlib
import json
import os
import subprocess
import sys


def run(cmd, log, env, x86=False):
    if x86:
        cmd = ["arch", "-x86_64"] + cmd
    with open(log, "w") as f:
        f.write(" ".join(cmd) + "\n")
        f.flush()
        return subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, env=env).returncode


def hashes(path):
    """Each frame's state hash and random stream position."""
    out = []
    for line in open(path) if os.path.exists(path) else []:
        row = json.loads(line)
        if "f" in row:
            out.append((row["f"], row.get("hash"), row.get("rng")))
    return out


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest() if os.path.exists(path) else "missing"


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("arm64", "x86", "library", "data", "defs", "scenario", "script", "out"):
        p.add_argument("--" + name, required=True)
    p.add_argument("--frames", type=int, default=3600)
    a = p.parse_args()
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ)
    scenario = json.load(open(a.scenario))
    scenario["frames"] = a.frames
    # a match of its own: the native random stream, not the oracle recording's
    scenario["syncedRng"] = {"seed": scenario.get("syncedRng", {}).get("seed", 1)}
    teams = [t["team"] for t in scenario["matchTeams"]]
    options = scenario["matchTeams"][0].get("aiOptions", {})
    live_path = os.path.join(out, "live_scenario.json")
    json.dump(scenario, open(live_path, "w"))
    builds = {"arm64": os.path.abspath(a.arm64), "x86_64": os.path.abspath(a.x86)}
    problems = []
    report = {}
    for cpu, build in builds.items():
        x86 = cpu == "x86_64"
        trace = os.path.join(out, f"live_{cpu}.jsonl")
        packets = os.path.join(out, f"live_{cpu}.packets")
        cmd = [os.path.join(build, "barsim_run"), live_path, trace]
        cmd += [f"--skirmish-ai={t},{os.path.abspath(a.library)},{os.path.abspath(a.data)}" for t in teams]
        cmd += [f"--skirmish-ai-option={k}={v}" for k, v in options.items()]
        cmd += [f"--skirmish-ai-host={os.path.join(build, 'ai_host/barsim_ai_host')}", f"--skirmish-ai-defs={os.path.abspath(a.defs)}",
                f"--skirmish-ai-script={os.path.abspath(a.script)}", f"--skirmish-ai-record={packets}"]
        code = run(cmd, os.path.join(out, f"live_{cpu}.log"), env, x86)
        lines = [json.loads(l) for l in open(packets)] if os.path.exists(packets) else []
        report[cpu] = {"live_exit": code, "packets": len(lines), "trace_sha256": sha(trace), "frames": len(hashes(trace))}
        if code not in (0, 2) or not lines:
            problems.append(f"live {cpu}: exit {code}, {len(lines)} packets")
            continue
        # the packets as the replay's network orders, grouped by the frame they come in before
        frames = {}
        for frame, packet in lines:
            frames.setdefault(frame, []).append(packet)
        replay = dict(scenario)
        replay["net"] = {"before": [], "frames": [[f, frames[f]] for f in sorted(frames)]}
        replay_path = os.path.join(out, f"replay_{cpu}.json")
        json.dump(replay, open(replay_path, "w"))
        live = hashes(trace)
        for other, other_build in builds.items():
            rtrace = os.path.join(out, f"replay_{cpu}_on_{other}.jsonl")
            rcode = run([os.path.join(other_build, "barsim_run"), replay_path, rtrace], os.path.join(out, f"replay_{cpu}_on_{other}.log"), env, other == "x86_64")
            got = hashes(rtrace)
            first = next((i for i, (x, y) in enumerate(zip(live, got)) if x != y), None)
            same = first is None and len(got) == len(live) >= a.frames
            report[cpu][f"replay_on_{other}"] = {"exit": rcode, "frames_equal": same, "first_differing": live[first][0] if first is not None else None, "trace_sha256": sha(rtrace)}
            if not same:
                problems.append(f"the {cpu} match replayed on {other} leaves the live one at frame {report[cpu][f'replay_on_{other}']['first_differing']} (exit {rcode})")
        if report[cpu]["replay_on_arm64"]["trace_sha256"] != report[cpu]["replay_on_x86_64"]["trace_sha256"]:
            problems.append(f"the {cpu} match's replays on the two processors are not byte-identical")
    # the first orders of the two live matches (the same until BARb's threads differ)
    try:
        pa = [l for l in open(os.path.join(out, "live_arm64.packets"))]
        px = [l for l in open(os.path.join(out, "live_x86_64.packets"))]
        same_prefix = next((i for i, (x, y) in enumerate(zip(pa, px)) if x != y), min(len(pa), len(px)))
        report["first_orders_equal"] = same_prefix
    except OSError:
        pass
    json.dump(report, open(os.path.join(out, "report.json"), "w"), indent=1)
    print(json.dumps(report))
    if problems:
        print("CROSS_ARCH_FAIL " + "; ".join(problems))
        return 1
    print(f"CROSS_ARCH_PASS frames={a.frames} packets arm64={report['arm64']['packets']} x86_64={report['x86_64']['packets']} "
          f"first_orders_equal={report.get('first_orders_equal')}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
