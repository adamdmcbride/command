"""Compare two user-local V3DV ICDs on one Pi, saving every vkoverhead result."""

import fcntl
import hashlib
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
    raise SystemExit("usage: bench-on-pi.py [--crt]")
result = root / time.strftime(("crt-draw-" if fixed else "draw-") + "%Y%m%d-%H%M%S")
result.mkdir()
binary = root / "vkoverhead/build/vkoverhead"
tests = ["draw", "draw_multi", "draw_vertex", "draw_multi_vertex"]


def firmware(*args):
    return subprocess.check_output(["vcgencmd", *args], text=True).strip().split("=")[1]


def sensors():
    return dict(
        temp=float(firmware("measure_temp").split("'")[0]),
        throttle=int(firmware("get_throttled"), 16),
        cpu_hz=int(firmware("measure_clock", "arm")),
        gpu_hz=int(firmware("measure_clock", "v3d")),
    )


def ready(state):
    return state["temp"] < 78.0 and not state["throttle"] & 0xF


def prepare(name):
    name += "-crt" if fixed else ""
    library = root / f"{name}.so"
    digest = hashlib.file_digest(library.open("rb"), "sha256").hexdigest()
    assert digest == (root / f"{name}.sha256").read_text().split()[0]
    icd = json.loads(
        (
            Path.home()
            / "command-build/mesa-main2/share/vulkan/icd.d/broadcom_icd.cortex-a76.json"
        ).read_text()
    )
    icd["ICD"]["library_path"] = str(library)
    target = root / f"{name}.json"
    target.write_text(json.dumps(icd, indent=2) + "\n")
    return digest


ids = {v: prepare(v) for v in ["baseline", "multidraw"]}
rows = []
for turn, variant in enumerate(["baseline", "multidraw", "multidraw", "baseline"]):
    filename = variant + "-crt" if fixed else variant
    env = dict(
        os.environ,
        VK_DRIVER_FILES=str(root / f"{filename}.json"),
        XDG_RUNTIME_DIR=f"/run/user/{os.getuid()}",
    )
    with open("/tmp/pi1.lock", "a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        for test, label in enumerate(tests):
            before = sensors()
            if not ready(before):
                raise RuntimeError(f"Pi thermal guard {before}")
            start = time.monotonic()
            output = subprocess.run(
                [binary, "-nocolor", "-duration", "1", "-test", str(test)],
                env=env,
                capture_output=True,
                text=True,
                timeout=15,
            )
            after = sensors()
            log = output.stdout + output.stderr
            (result / f"{turn}-{label}.txt").write_text(log)
            if output.returncode or not ready(after) or "V3D 7.1" not in log:
                raise RuntimeError(
                    f"{variant} {label} invalid run: {output.returncode} {after}"
                )
            match = re.search(
                r"\|\s*" + str(test) + r"\s*\|\s*" + label + r"\s*\|\s*([0-9]+)\s*\|",
                log,
            )
            if not match:
                raise ValueError(log[-480:])
            rows.append(
                dict(
                    turn=turn,
                    variant=variant,
                    test=label,
                    thousand_ops_s=int(match[1]),
                    before=before,
                    after=after,
                    seconds=time.monotonic() - start,
                )
            )
        (result / "partial.json").write_text(json.dumps(rows, indent=2) + "\n")
    time.sleep(1)
summary = {}
for label in tests:
    scores = {
        v: [
            r["thousand_ops_s"]
            for r in rows
            if r["test"] == label and r["variant"] == v
        ]
        for v in ids
    }
    summary[label] = dict(
        **scores,
        ratio=statistics.mean(scores["multidraw"])
        / statistics.mean(scores["baseline"]),
    )
(result / "result.json").write_text(
    json.dumps(
        dict(
            driver_sha256=ids,
            benchmark="c61ea2a1a4e7012f7b7320be96a7859bc881a597",
            results=rows,
            summary=summary,
        ),
        indent=2,
    )
    + "\n"
)
print(result.name, json.dumps(summary), flush=True)
