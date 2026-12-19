"""Run the readback test against each private ICD under one short Pi reservation."""

import fcntl
import hashlib
import json
import os
import subprocess
import time
from pathlib import Path

root = Path(__file__).resolve().parent
os.chdir(root)
names = [
    "baseline",
    "multidraw",
    "recorded-handles",
    "descriptor-stages",
    "signal-once",
]
template = json.loads(
    (
        Path.home()
        / "command-build/mesa-main2/share/vulkan/icd.d/broadcom_icd.cortex-a76.json"
    ).read_text()
)
receipts = []
for name in names:
    so = root / f"{name}.so"
    with so.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    assert digest == (root / f"{name}.sha256").read_text().split()[0]
    template["ICD"]["library_path"] = str(so)
    (root / f"{name}.json").write_text(json.dumps(template, indent=2) + "\n")
with open("/tmp/pi1.lock", "a") as lock:
    fcntl.flock(lock, fcntl.LOCK_EX)
    for name in names:
        st = subprocess.check_output(["vcgencmd", "get_throttled"], text=True).strip()
        temp = subprocess.check_output(["vcgencmd", "measure_temp"], text=True).strip()
        assert (
            not int(st.split("=")[1], 16) & 15
            and float(temp.split("=")[1].split("'")[0]) < 78
        )
        env = dict(
            os.environ,
            VK_DRIVER_FILES=str(root / f"{name}.json"),
            XDG_RUNTIME_DIR=f"/run/user/{os.getuid()}",
        )
        p = subprocess.run(
            ["./check-driver"], env=env, capture_output=True, text=True, timeout=15
        )
        receipts.append(
            dict(
                driver=name,
                sha256=(root / f"{name}.sha256").read_text().split()[0],
                returncode=p.returncode,
                output=(p.stdout + p.stderr).strip(),
                temperature=temp,
                throttle=st,
            )
        )
target = root / time.strftime("pixels-%Y%m%d-%H%M%S.json")
target.write_text(json.dumps(receipts, indent=2) + "\n")
for r in receipts:
    print(r["driver"], r["returncode"], r["output"])
print(target.name)
raise SystemExit(
    int(
        any(
            r["returncode"] != 0 or "PI_DRIVER_PIXELS_PASS" not in r["output"]
            for r in receipts
        )
    )
)
