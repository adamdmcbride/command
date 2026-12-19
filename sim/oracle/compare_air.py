#!/usr/bin/env python3
"""Compares the aircraft rows ("av", scenario key "air") of two traces: state,
position, velocity, all three direction vectors, bank, pitch, wanted height,
goal and number of orders of every aircraft on every frame.

  compare_air.py <native.jsonl> <oracle.jsonl> [--shift N] [--verbose]

Floats are compared as floats (the rows are scaled so that the oracle's nine
decimals hold them); --shift defaults to 1, where the oracle reads its rows.
"""
import argparse
import json
import struct
import sys

FIELDS = ("state", "wantedHeight", "bank", "pitch", "x", "y", "z", "vx", "vy", "vz", "fx", "fy", "fz", "ux", "uy", "uz",
          "rx", "ry", "rz", "midx", "midy", "midz", "goalx", "goaly", "goalz", "orders")
UNREADABLE = ("state", "wantedHeight", "bank", "pitch", "goalx", "goaly", "goalz", "orders")


def f32(v):
    return struct.unpack("f", struct.pack("f", v))[0]


def load(path):
    rows = {}
    with open(path) as f:
        for line in f:
            obj = json.loads(line)
            if "f" in obj:
                rows[obj["f"]] = {r[0]: r[1:] for r in obj.get("av", [])}
    return rows


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("native")
    parser.add_argument("oracle")
    parser.add_argument("--shift", type=int, default=1)
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()
    native, oracle = load(args.native), load(args.oracle)
    keys = sorted({k for r in native.values() for k in r} | {k for r in oracle.values() for k in r})
    bad = 0
    for key in keys:
        compared = differing = 0
        first = None
        worst = {}
        only = [None, None]
        for f in sorted(native):
            if (f + args.shift) not in oracle:
                continue
            n, o = native[f].get(key), oracle[f + args.shift].get(key)
            if n is None and o is None:
                continue
            if n is None or o is None:
                i = 0 if o is None else 1
                if only[i] is None:
                    only[i] = f
                continue
            compared += 1
            names = []
            for i, name in enumerate(FIELDS):
                # (the recording widget cannot read these of an enemy's aircraft)
                if o[0] < 0 and name in UNREADABLE:
                    continue
                d = abs(f32(n[i]) - f32(o[i]))
                # nine decimals at most on the oracle's side
                if d and abs(o[i]) < 1.0 and (d <= 5e-10 or ("%.9f" % f32(n[i])) == ("%.9f" % o[i])):
                    d = 0.0
                if d:
                    names.append(name)
                    if d > worst.get(name, (0,))[0]:
                        worst[name] = (d, f)
            if names:
                differing += 1
                if first is None:
                    first = (f, names, [n[FIELDS.index(x)] for x in names], [o[FIELDS.index(x)] for x in names])
        bad += differing + (only[0] is not None) + (only[1] is not None)
        print(f"aircraft {key}: {compared} frames, {differing} differ" + (f", first on frame {first[0]}: {first[1]}" if first else "")
              + (f"; only native from {only[0]}" if only[0] is not None else "") + (f"; only oracle from {only[1]}" if only[1] is not None else ""))
        if first and args.verbose:
            print("   native", first[2], "\n   oracle", first[3])
        if worst:
            print("   worst: " + ", ".join(f"{k} {v[0]:.4g}@{v[1]}" for k, v in worst.items()))
    print("AIR_EQUAL" if not bad else f"AIR_DIFFERS {bad}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
