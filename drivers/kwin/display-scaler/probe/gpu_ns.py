#!/usr/bin/env python3
# gpu_ns.py PID: total drm-engine-* ns of one process over distinct DRM clients (run with sudo for a capable compositor).
import os, sys
pid = sys.argv[1]; clients = {}
for fd in os.listdir(f"/proc/{pid}/fdinfo"):
    try: lines = open(f"/proc/{pid}/fdinfo/{fd}").read().splitlines()
    except OSError: continue
    kv = dict(l.split(":", 1) for l in lines if ":" in l)
    if "drm-client-id" not in kv: continue
    ns = sum(float(v.split()[0]) for k, v in kv.items() if k.startswith("drm-engine-") and not k.startswith("drm-engine-capacity"))
    key = kv.get("drm-driver", "").strip() + kv["drm-client-id"].strip()
    clients[key] = max(clients.get(key, 0), ns)
print(int(sum(clients.values())))
