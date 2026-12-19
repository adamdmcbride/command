"""Validate the three experimental M5 captures. This checks routing only."""
import hashlib
import json
from pathlib import Path
import re
import sys

ENGINE = "5befe80ec7eedd1a3939b1247ce67b783713f32b"
BINARY = "5fa1c3532ddd3b42650158e5c18ce331d9b1fc5450bbb01ecab8619777a95dd8"
DRIVER = "1a8d0a575c72a3181da15542b963ce797bb16b426cfbba102ede73033d8e4591"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def verify(folder):
    hashes = {Path(path): digest for digest, path in
              (line.split("  ", 1) for line in (folder / "identity.txt").read_text().splitlines())}
    binary, = [path for path in hashes if path.name == "godot-layer"]
    require(hashes[binary] == BINARY == hashlib.sha256(binary.read_bytes()).hexdigest(),
            "unexpected experimental binary")
    driver, = [path for path in hashes if path.name == "libvulkan_kosmickrisp.dylib"]
    require(hashes[driver] == DRIVER == hashlib.sha256(driver.read_bytes()).hexdigest(),
            "unexpected KosmicKrisp build")
    results = {}
    for name in ("native", "refuse", "fsr2"):
        log = (folder / name / "run.log").read_text()
        line, = re.findall(r"^COMMAND_ROUTE (.+)$", log, re.M)
        row = json.loads(line)
        selected, = re.findall(r'^\[Vulkan Loader\] DRIVER: +Using "([^"]+)" with driver: "([^"]+)"$', log, re.M)
        require(selected == (row["device"], str(driver)), "wrong selected ICD")
        require(re.search(r"^dyld\[\d+\]: <[^>]+> " + re.escape(str(driver)) + "$", log, re.M),
                "missing loaded library")
        require(row["engine"] == ENGINE and row["backend"] == "vulkan"
                and row["fallback"] is False and row["marker_readback"] is True
                and row["mode"] == ("fsr2" if name == "fsr2" else "native"), name)
        job = row["native_jobs"].get("metalfx_temporal")
        if name == "fsr2":
            require(job is None, "unexpected handoff in FSR2 control")
        else:
            accepted = name == "native"
            require(job["handoff"] is True and job["taken"] is accepted and
                    (job["taken_frames"], job["refused_frames"]) ==
                    ((12, 0) if accepted else (0, 12)), name)
            if not accepted:
                require("COMMAND_MFX_REFUSE" in job["why_not"], "uncontrolled refusal")
        picture = (folder / name / "frame.png").read_bytes()
        require(picture.startswith(b"\x89PNG\r\n\x1a\n"), "missing PNG")
        results[name] = dict(probe=row, engine_sha256=BINARY, selected_icd=str(driver), layer_sha256=DRIVER,
                             png_sha256=hashlib.sha256(picture).hexdigest(),
                             errors=re.findall(r"^(?:SCRIPT )?ERROR: .+$", log, re.M),
                             warnings=len(re.findall("^WARNING:", log, re.M)))
    require(results["native"]["png_sha256"] != results["fsr2"]["png_sha256"],
            "native control indistinguishable")
    require(results["refuse"]["png_sha256"] == results["fsr2"]["png_sha256"],
            "refusal image differs from explicit FSR2")
    return results


if __name__ == "__main__":
    print(json.dumps(verify(Path(sys.argv[1])), indent=2))
