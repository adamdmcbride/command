"""Alternate pinned V3DV builds on the same verified pixels. Keep times and syscall logs."""

import fcntl
import json
import os
import re
import statistics
import subprocess
import sys
import time
from pathlib import Path

root = Path(__file__).resolve().parent
fixed = sys.argv[1:] == ["--crt"]
if sys.argv[1:] and not fixed:
    raise SystemExit("usage: profile-on-pi.py [--crt]")
suffix = "-crt" if fixed else ""
out = root / time.strftime(("crt-profile-" if fixed else "profile-") + "%Y%m%d-%H%M%S")
out.mkdir()
rows = []
ordered = [
    ("record", "baseline"),
    ("record", "descriptor-stages"),
    ("submit", "baseline"),
    ("submit", "recorded-handles"),
    ("submit", "signal-once"),
]
with open("/tmp/pi1.lock", "a") as lock:
    fcntl.flock(lock, fcntl.LOCK_EX)
    for mode, name in ordered + list(reversed(ordered)):
        env = dict(
            os.environ,
            VK_DRIVER_FILES=str(root / f"{name}{suffix}.json"),
            XDG_RUNTIME_DIR=f"/run/user/{os.getuid()}",
        )
        t = float(
            subprocess.check_output(["vcgencmd", "measure_temp"], text=True)
            .split("=")[1]
            .split("'")[0]
        )
        throttle = int(
            subprocess.check_output(["vcgencmd", "get_throttled"], text=True).split(
                "="
            )[1],
            16,
        )
        if t >= 78 or throttle & 15:
            raise RuntimeError("thermal guard")
        s = subprocess.check_output(
            ["./check-driver", mode], cwd=root, env=env, text=True, timeout=18
        )
        if "PI_DRIVER_PIXELS_PASS" not in s:
            raise RuntimeError(s)
        times = {
            key: float(value)
            for key, value in re.findall(r"(\w+)=([\d.]+)", s.split("PROFILE ")[1])
        }
        rows.append(dict(case=mode, driver=name, temp=t, throttle=throttle, **times))
    counts = {}
    for name in ["baseline", "signal-once"]:
        path = out / f"{name}-ioctls.txt"
        env = dict(
            os.environ,
            VK_DRIVER_FILES=str(root / f"{name}{suffix}.json"),
            XDG_RUNTIME_DIR=f"/run/user/{os.getuid()}",
        )
        s = subprocess.check_output(
            [
                "strace",
                "-f",
                "-qq",
                "-e",
                "trace=ioctl",
                "-o",
                str(path),
                "./check-driver",
            ],
            cwd=root,
            env=env,
            text=True,
            timeout=12,
        )
        assert "PI_DRIVER_PIXELS_PASS" in s
        log = path.read_text()
        counts[name] = {key: log.count(key) for key in ("SYNC_IOC_MERGE",)}
summary = {}
for mode, name in ordered:
    metric = (
        "record_ns_per_update_draw"
        if mode == "record"
        else "process_ns_per_pair_through_wait"
    )
    summary[f"{mode}:{name}"] = statistics.mean(
        r[metric] for r in rows if r["case"] == mode and r["driver"] == name
    )
(out / "result.json").write_text(
    json.dumps(dict(rows=rows, means=summary, traced_ioctl_counts=counts), indent=2)
    + "\n"
)
print(out.name, json.dumps(summary), json.dumps(counts))
