#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""Finds how many synced random numbers a game version draws before Recoil's
unit handler shuffles its unit ids (run_oracle.py's UNIT_ID_POOL "skip").

  find_unit_id_skip.py <native_scenario.json>... [--seed 1] [--max 4000]

Recoil hands out unit ids in the order of a permutation (SimObjectIDPool::Expand,
two Fisher-Yates passes over 32000 ids) drawn from the synced generator, which the
game's definition files have already used a number of times by then. The ids of the
recorded units (a recording's "units" and "otherUnits", which come from the engine)
are the first ids of that permutation. For each candidate count this tells how deep
into the permutation the last recorded id sits; the right count puts every recorded
id among the first few. Prints "UNIT_ID_SKIP <n> depth <d> ids <k>".

The shuffle is written in C (cc from the Command Line Tools) because Python takes
minutes per candidate. No engine run.
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile

SOURCE = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct { uint64_t val, seq; } pcg;
static uint32_t next(pcg *g) {
	uint64_t o = g->val; g->val = o * 6364136223846793005ull + g->seq;
	uint32_t xsh = (uint32_t)(((o >> 18u) ^ o) >> 27u), rot = (uint32_t)(o >> 59u);
	return (xsh >> rot) | (xsh << ((0u - rot) & 31u));
}
static uint32_t bnext(pcg *g, uint32_t b) { uint32_t t = (0u - b) % b, r; for (r = next(g); r < t; r = next(g)) {} return r % b; }
int main(int argc, char **argv) {
	uint64_t seed = strtoull(argv[1], 0, 10); int maxSkip = atoi(argv[2]); int n = argc - 3;
	static uint32_t ids[32000], pos[32000];
	for (int skip = 0; skip <= maxSkip; ++skip) {
		pcg g = {0, (0xda3e39cb94b95bdbull << 1u) | 1u};
		next(&g); g.val += seed; next(&g);
		for (int i = 0; i < skip; ++i) next(&g);
		for (uint32_t i = 0; i < 32000; ++i) ids[i] = i;
		for (int pass = 0; pass < 2; ++pass)
			for (uint32_t i = 32000 - 1; i > 0; --i) { uint32_t j = bnext(&g, i + 1), t = ids[i]; ids[i] = ids[j]; ids[j] = t; }
		for (uint32_t i = 0; i < 32000; ++i) pos[ids[i]] = i;
		uint32_t depth = 0;
		for (int k = 0; k < n; ++k) { uint32_t p = pos[atoi(argv[3 + k])]; if (p > depth) depth = p; }
		printf("%d %u\n", skip, depth);
	}
	return 0;
}
"""


def recorded_ids(path):
    scenario = json.load(open(path))
    return sorted({int(u["id"]) for key in ("units", "otherUnits") for u in scenario.get(key, []) if "id" in u})


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("scenarios", nargs="+")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--max", type=int, default=4000)
    args = parser.parse_args()
    ids = sorted({i for path in args.scenarios for i in recorded_ids(path)})
    if not ids:
        raise SystemExit("no recorded unit ids")
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = os.path.join(tmp, "skip.c"), os.path.join(tmp, "skip")
        with open(src, "w") as f:
            f.write(SOURCE)
        subprocess.run(["cc", "-O2", "-o", exe, src], check=True)
        out = subprocess.run([exe, str(args.seed), str(args.max)] + [str(i) for i in ids], check=True, capture_output=True, text=True).stdout
    rows = sorted((int(d), int(s)) for s, d in (line.split() for line in out.splitlines()))
    depth, skip = rows[0]
    runner_up = rows[1][0] if len(rows) > 1 else None
    print(f"UNIT_ID_SKIP {skip} depth {depth} ids {len(ids)} (next best depth {runner_up})")
    # a match puts every recorded id near the front; anything else is a guess
    return 0 if depth < 64 * len(ids) and (runner_up is None or runner_up > 4 * max(depth, 1)) else 1


if __name__ == "__main__":
    sys.exit(main())
