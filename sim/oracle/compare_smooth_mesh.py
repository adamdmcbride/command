#!/usr/bin/env python3
"""Compares the smoothed height mesh dumps of a recording ("smoothMesh" scenario
key) float by float: oracle_smoothmesh_<f>.f32 against native_smoothmesh_<f>.f32.

  compare_smooth_mesh.py <trace directory>
"""
import array
import glob
import os
import re
import sys


def load(path):
    a = array.array("f")
    a.frombytes(open(path, "rb").read())
    return a


def main():
    d = sys.argv[1]
    bad = 0
    previous = None
    frames = sorted(int(re.search(r"_(\d+)\.f32", p).group(1)) for p in glob.glob(os.path.join(d, "oracle_smoothmesh_*.f32")))
    for f in frames:
        native = os.path.join(d, f"native_smoothmesh_{f}.f32")
        o = load(os.path.join(d, f"oracle_smoothmesh_{f}.f32"))
        if not os.path.exists(native):
            print(f"frame {f}: no native dump (frame 0 has no step before it)")
            previous = o
            continue
        n = load(native)
        diff = [abs(a - b) for a, b in zip(n, o) if a != b]
        changed = sum(1 for a, b in zip(previous, o) if a != b) if previous is not None else 0
        bad += len(diff) + (len(n) != len(o))
        print(f"frame {f}: {len(o)} samples, {len(diff)} differ (worst {max(diff) if diff else 0:.9g}); {changed} changed in the engine since the dump before")
        previous = o
    print("SMOOTH_MESH_EQUAL" if not bad else f"SMOOTH_MESH_DIFFERS {bad}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
