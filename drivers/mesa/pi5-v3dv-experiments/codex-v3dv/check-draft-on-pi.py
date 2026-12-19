"""Run a draft driver on real V3D, outside the system loader search path."""

import fcntl
import hashlib
import json
import os
import subprocess
import sys
import time
from pathlib import Path

root = Path(__file__).resolve().parent
name = sys.argv[1]
if name not in ("local-read", "resource-index"):
    raise SystemExit(2)
out = root / time.strftime(name + "-%Y%m%d-%H%M%S")
out.mkdir()
variant = name + "-crt"
with (root / f"{variant}.so").open("rb") as f:
    digest = hashlib.file_digest(f, "sha256").hexdigest()
assert digest == (root / f"{variant}.sha256").read_text().split()[0]
icd = json.loads((root / "baseline-crt.json").read_text())
icd["ICD"]["library_path"] = str(root / f"{variant}.so")
driver = root / f"{variant}.json"
driver.write_text(json.dumps(icd, indent=2) + "\n")
rows = []


def run(case, exe, cwd, target, validation, expected):
    env = dict(
        os.environ,
        VK_DRIVER_FILES=str(target),
        XDG_RUNTIME_DIR=f"/run/user/{os.getuid()}",
    )
    if validation:
        env.update(
            VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation",
            VK_LAYER_PATH=str(
                root / "validation/root/usr/share/vulkan/explicit_layer.d"
            ),
            LD_LIBRARY_PATH=str(root / "validation/root/usr/lib/aarch64-linux-gnu"),
            VK_LOADER_DEBUG="error",
        )
    temp = float(
        subprocess.check_output(["vcgencmd", "measure_temp"], text=True)
        .split("=")[1]
        .split("'")[0]
    )
    flags = int(
        subprocess.check_output(["vcgencmd", "get_throttled"], text=True).split("=")[1],
        16,
    )
    if temp >= 78 or flags & 15:
        raise RuntimeError("thermal guard")
    p = subprocess.run(exe, env=env, cwd=cwd, capture_output=True, timeout=30)
    log = (p.stdout + p.stderr).decode(errors="replace")
    (out / f"{case}.txt").write_text(log)
    hashes = {}
    if name == "local-read" and p.returncode == 0:
        for f in ["local.rgba", "sampled.rgba"]:
            with (cwd / f).open("rb") as fd:
                hashes[f] = hashlib.file_digest(fd, "sha256").hexdigest()
        if hashes["local.rgba"] != hashes["sampled.rgba"]:
            print("DYNAMIC_MISMATCH", case, hashes)
    rows.append(
        dict(
            case=case,
            target=target.name,
            exit=p.returncode,
            expected=expected,
            hashes=hashes,
            temp=temp,
            flags=flags,
            validation=validation,
            validation_clean="Validation Error" not in log
            and "VUID-" not in log
            and "ERROR:" not in log,
            output=log.strip().splitlines()[-2:],
        )
    )


with open("/tmp/pi1.lock", "a") as lock:
    fcntl.flock(lock, fcntl.LOCK_EX)
    if name == "resource-index":
        for source in ("uniform", "shared"):
            run(
                "baseline-" + source,
                ["./check-resource-index", source + ".spv"],
                root,
                root / "baseline-crt.json",
                True,
                77,
            )
            run(
                "draft-" + source,
                ["./check-resource-index", source + ".spv"],
                root,
                driver,
                True,
                0,
            )
    else:
        for width, height in [(64, 64), (1280, 720), (1920, 1080)]:
            rt = out / f"run-{width}"
            rt.mkdir()
            for shader in ["scene.vert", "scene.frag", "local.frag", "sampled.frag"]:
                (rt / (shader + ".spv")).symlink_to(
                    root / "local-read-test" / (shader + ".spv")
                )
            run(
                "draft-" + str(width),
                [
                    str(root / "local-read-test/tile-dynamic"),
                    str(width),
                    str(height),
                    "hdr16",
                    "1",
                    "1",
                ],
                rt,
                driver,
                True,
                0,
            )
(out / "result.json").write_text(
    json.dumps({"driver_sha256": digest, "rows": rows}, indent=2) + "\n"
)
for r in rows:
    print(
        r["case"],
        r["exit"],
        r["validation_clean"],
        r["hashes"],
        r["output"][-1:] if name == "resource-index" else "",
    )
print(out.name, flush=True)
raise SystemExit(
    int(
        any(
            r["exit"] != r["expected"]
            or not r["validation_clean"]
            or len(set(r["hashes"].values())) > 1
            for r in rows
        )
    )
)
