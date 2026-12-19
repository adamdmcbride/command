#!/usr/bin/env python3
"""demo_check.py RUNDIR NATIVE_ANSWERS.txt LABELPREFIX: every timed Recoil run's demo answers against the native sync chain."""
import glob, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))), "sim/oracle"))
import demo
nat = {int(a): int(b, 16) for a, b in (l.split() for l in open(sys.argv[2]))}
for d in sorted(glob.glob(os.path.join(sys.argv[1], sys.argv[3] + "*"))):
    p = os.path.join(d, "recording.sdfz")
    if not os.path.exists(p): print(os.path.basename(d), "no demo"); continue
    ans = [(fr, cs) for _, fr, cs, _ in demo.sync_responses(demo.load(p))]
    diff = [fr for fr, cs in ans if fr in nat and nat[fr] != cs]
    print(os.path.basename(d), f"answers {len(ans)}, equal to native {sum(1 for fr, cs in ans if nat.get(fr) == cs)}, differing frames {diff[:5]}")
