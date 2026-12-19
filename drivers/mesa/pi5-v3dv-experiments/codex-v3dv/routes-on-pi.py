"""Check real draw routes and the loader's exit behavior separately."""

import fcntl
import hashlib
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

root = Path(__file__).resolve().parent
fixed = sys.argv[1:] == ["--crt"]
if sys.argv[1:] and not fixed:
    raise SystemExit("usage: routes-on-pi.py [--crt]")
out = root / time.strftime(("crt-routes-" if fixed else "routes-") + "%Y%m%d-%H%M%S")
out.mkdir()
base = [
    "direct",
    "indexed",
    "instanced",
    "indirect",
    "indirect-indexed",
    "ext",
    "ext-indexed",
    "secondary",
    "bda",
    "ordered",
]
jobs = [(n, r) for n in ("baseline", "multidraw") for r in base]
jobs += [
    (n, r)
    for n in ("recorded-handles", "descriptor-stages", "signal-once")
    for r in ("secondary", "bda", "ordered", "ext-indexed")
]
results = []


def run(name, route, hold, validation, mode="check"):
    env = dict(os.environ, XDG_RUNTIME_DIR=f"/run/user/{os.getuid()}")
    if fixed and name != "system":
        name += "-crt"
        hold = False
        so = root / f"{name}.so"
        with so.open("rb") as f:
            digest = hashlib.file_digest(f, "sha256").hexdigest()
        assert digest == (root / f"{name}.sha256").read_text().split()[0]
        template = json.loads((root / "baseline.json").read_text())
        template["ICD"]["library_path"] = str(so)
        (root / f"{name}.json").write_text(json.dumps(template, indent=2) + "\n")
    icd = (
        root / f"{name}.json"
        if name != "system"
        else Path("/usr/share/vulkan/icd.d/broadcom_icd.json")
    )
    env["VK_DRIVER_FILES"] = str(icd)
    if hold:
        env["LD_PRELOAD"] = str(root / f"{name}.so")
    if validation:
        env.update(
            VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation",
            VK_LAYER_PATH=str(
                root / "validation/root/usr/share/vulkan/explicit_layer.d"
            ),
            LD_LIBRARY_PATH=str(root / "validation/root/usr/lib/aarch64-linux-gnu"),
            VK_LOADER_DEBUG="error",
        )
    p = subprocess.run(
        ["./check-driver", mode, route],
        cwd=root,
        env=env,
        capture_output=True,
        timeout=30,
    )
    log = (p.stdout + p.stderr).decode(errors="replace")
    name_log = f"{len(results):03}-{name}-{route}.txt"
    (out / name_log).write_text(log)
    match = re.search(r"multiDrawIndirect=(\d+) batch_record_ns=([\d.]+)", log)
    results.append(
        dict(
            driver=name,
            route=route,
            mode=mode,
            preload=hold,
            validation=validation,
            exit=p.returncode,
            pixels_ok="PI_DRIVER_PIXELS_PASS" in log,
            validation_clean=not re.search("VUID-|Validation Error|ERROR:", log),
            multiDrawIndirect=int(match[1]) if match else None,
            batch_ns=float(match[2]) if match else None,
            log=name_log,
        )
    )


def record_sensors():
    return dict(
        thermal=float(
            subprocess.check_output(["vcgencmd", "measure_temp"], text=True)
            .split("=")[1]
            .split("'")[0]
        ),
        throttle=int(
            subprocess.check_output(["vcgencmd", "get_throttled"], text=True).split(
                "="
            )[1],
            16,
        ),
    )


with open("/tmp/pi1.lock", "a") as lock:
    fcntl.flock(lock, fcntl.LOCK_EX)
    start = record_sensors()
    for n in ("system", "baseline", "multidraw"):
        run(n, "ext", False, False)
    for n, r in jobs:
        sensor = record_sensors()
        assert sensor["thermal"] < 78 and not sensor["throttle"] & 15
        run(n, r, True, True)
    for n in ("baseline", "multidraw", "multidraw", "baseline"):
        for r in ("instanced", "indirect", "indirect-indexed", "ext-indexed"):
            run(n, r, True, False, "batch")
    end = record_sensors()
(out / "result.json").write_text(
    json.dumps(dict(start=start, end=end, results=results), indent=2) + "\n"
)
for r in results:
    if r["exit"] or not r["pixels_ok"] or not r["validation_clean"]:
        print(
            r["driver"],
            r["route"],
            r["preload"],
            r["exit"],
            r["validation_clean"],
            r["log"],
        )
print(out.name, "completed", len(results), flush=True)

for row in results:
    original_unload = (
        not fixed and row["driver"] in ("baseline", "multidraw") and not row["preload"]
    )
    expected_exit = -11 if original_unload else 0
    if (
        row["exit"] != expected_exit
        or not row["pixels_ok"]
        or not row["validation_clean"]
    ):
        raise SystemExit(1)
