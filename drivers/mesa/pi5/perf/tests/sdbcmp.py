#!/usr/bin/env python3
# sdbcmp.py A.log B.log: compare V3D_DEBUG=shaderdb output of two driver builds over the same shaders.
# Matches lines by (shader name, stage, occurrence), prints totals and helped/hurt counts per statistic,
# then the 10 largest instruction changes.
import re, sys
from collections import Counter
pat = re.compile(r"SHADER-DB-(\S+) - (MESA_SHADER_\w+) shader: (\d+) inst, (\d+) threads, (\d+) loops, (\d+) uniforms, (\d+) max-temps, (\d+):(\d+) spills:fills, (\d+) sfu-stalls, (\d+) inst-and-stalls, (\d+) nops")
keys = ["inst", "threads", "loops", "uniforms", "max-temps", "spills", "fills", "sfu-stalls", "inst-and-stalls", "nops"]
def load(p):
    d, seen = {}, Counter()
    for line in open(p, errors="replace"):
        m = pat.search(line)
        if not m: continue
        k = (m.group(1), m.group(2)); seen[k] += 1
        d[k + (seen[k],)] = [int(x) for x in m.groups()[2:]]
    return d
a, b = load(sys.argv[1]), load(sys.argv[2])
common = sorted(set(a) & set(b))
print(f"shaders: A={len(a)} B={len(b)} common={len(common)}")
for i, k in enumerate(keys):
    ta = sum(a[s][i] for s in common); tb = sum(b[s][i] for s in common)
    helped = sum(1 for s in common if (b[s][i] > a[s][i] if k == "threads" else b[s][i] < a[s][i]))
    hurt = sum(1 for s in common if (b[s][i] < a[s][i] if k == "threads" else b[s][i] > a[s][i]))
    print(f"{k:16s} {ta:10d} -> {tb:10d} ({(tb - ta) / ta * 100 if ta else 0:+.2f}%)  helped {helped} hurt {hurt}")
diff = sorted(common, key=lambda s: b[s][0] - a[s][0])
print("largest instruction cuts:"); [print(f"  {s[1]} {s[0][:40]} {a[s][0]} -> {b[s][0]} spills {a[s][5]}->{b[s][5]} threads {a[s][1]}->{b[s][1]}") for s in diff[:6]]
print("largest instruction growth:"); [print(f"  {s[1]} {s[0][:40]} {a[s][0]} -> {b[s][0]} spills {a[s][5]}->{b[s][5]} threads {a[s][1]}->{b[s][1]}") for s in diff[-6:]]
