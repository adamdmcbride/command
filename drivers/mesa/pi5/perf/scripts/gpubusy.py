#!/usr/bin/env python3
# gpubusy.py "q=ns ... ts=ns" "q=ns ... ts=ns": per-queue V3D busy percent between two gpu_stats samples.
import sys
a, b = (dict(x.split("=") for x in s.split()) for s in sys.argv[1:3])
dt = int(b["ts"]) - int(a["ts"])
print("gpu_busy_pct " + " ".join(f"{q}={100.0*(int(b[q])-int(a[q]))/dt:.1f}" for q in a if q != "ts") + f" over_s={dt/1e9:.1f}")
