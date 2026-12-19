#!/usr/bin/env python3
# reset-trace.py TRACE: for each v3d_reset_begin in an ftrace dump, the last 6 v3d_submit_* events before it
# (queue, task, pid) and the last irq per queue.
import re, sys
lines = open(sys.argv[1], errors="replace").read().splitlines()
ev = re.compile(r"^\s*(.+?)-(\d+)\s+\(\s*[-\d]+\)\s+\[\d+\]\s+\S+\s+([\d.]+):\s+(v3d_\w+):\s*(.*)$")
hist = []
print(f"TRACE {sys.argv[1]} {len(lines)} lines")
for l in lines:
    m = ev.match(l)
    if not m: continue
    task, pid, t, name, rest = m.groups()
    if name == "v3d_reset_begin":
        subs = [h for h in hist if h[2].startswith("v3d_submit")][-6:]
        print(f"  reset_begin t={t}")
        for s in subs: print(f"    {s[0]} {s[2]} task={s[1]} {s[3][:120]}")
        irqs = {}
        for h in hist:
            if "irq" in h[2]: irqs[h[2]] = h[0]
        print("    last irqs: " + " ".join(f"{k}@{v}" for k, v in irqs.items()))
        hist = []
    else:
        hist.append((t, f"{task}-{pid}", name, rest))
        hist = hist[-400:]
