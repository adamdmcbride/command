#!/usr/bin/env python3
# Command Engine native simulation tooling (GPL v2 or later).
"""Adds the crater hardness to maps exported before run_oracle.py wrote it.

  export_map_hardness.py [MAP_DIR ...]     (default: every sim/data.nosync/maps/*/ and variants' maps)

Reads the map archive's mapinfo.lua (run_oracle.map_hardness: maphardness and each terrain type's
hardness) and writes "hardness" and terrainTypes[i]["hardness"] into the map's map.json. barsim_run
takes them when a scenario's map carries none. Nothing else in map.json changes. Standard library only.
"""
import glob
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run_oracle  # noqa: E402


def main(argv):
    dirs = argv or sorted(glob.glob(os.path.join(run_oracle.DATA_OUT, "maps", "*")) +
                          glob.glob(os.path.join(run_oracle.DATA_OUT, "variants", "*", "maps", "*")))
    failed = 0
    for d in dirs:
        path = os.path.join(d, "map.json")
        if not os.path.isfile(path) or os.path.islink(path):
            continue
        info = json.load(open(path))
        if not run_oracle.add_map_hardness(info):
            print(f"{path}: mapinfo.lua not readable, left as it was")
            failed += 1
            continue
        tmp = path + ".tmp"
        with open(tmp, "w") as f:
            json.dump(info, f)
        os.replace(tmp, path)
        print(f"{path}: hardness {info['hardness']}, terrain types {[t.get('hardness') for t in info['terrainTypes'] if t.get('hardness', 1) != 1]} (others 1)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
