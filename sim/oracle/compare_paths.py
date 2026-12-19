#!/usr/bin/env python3
"""Compares native route answers with the engine's (schema barsim.paths.v1).

  compare_paths.py <native_paths.jsonl> <oracle_paths.jsonl> [requests.json]

A route counts as identical when both found it (or both did not) and every
waypoint agrees within 0.001 elmos. Reports; exit code 0 whenever it ran.
"""
import collections
import json
import math
import sys


def load(path):
    return [json.loads(line) for line in open(path).read().splitlines()[1:]]


def main():
    native, oracle = load(sys.argv[1]), load(sys.argv[2])
    requests = json.load(open(sys.argv[3]))["requests"] if len(sys.argv) > 3 else [{}] * len(oracle)
    total, bad = collections.Counter(), collections.Counter()
    worst = []
    for n, o, r in zip(native, oracle, requests):
        name = r.get("moveDef", "?")
        total[name] += 1
        if n["found"] != o["found"]:
            bad[name] += 1
            worst.append((n["i"], name, f"found native {n['found']} / engine {o['found']}"))
        elif len(n["points"]) != len(o["points"]):
            bad[name] += 1
            worst.append((n["i"], name, f"{len(n['points'])} waypoints / engine {len(o['points'])}"))
        elif n["points"]:
            err = max(math.hypot(p[0] - q[0], p[2] - q[2]) for p, q in zip(n["points"], o["points"]))
            if err >= 1e-3:
                bad[name] += 1
                worst.append((n["i"], name, f"waypoints up to {err:.3f} elmos apart"))
    found = sum(1 for o in oracle if o["found"])
    print(f"requests {len(oracle)}, engine found {found}; identical {len(oracle) - sum(bad.values())}, different {sum(bad.values())}")
    for name in sorted(total):
        print(f"  {name:>14}: {total[name] - bad[name]:>3} of {total[name]:>3} identical")
    for row in worst[:12]:
        print("  differs:", row)
    return 0


if __name__ == "__main__":
    sys.exit(main())
