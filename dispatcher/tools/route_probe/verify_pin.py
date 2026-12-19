"""Check a pinned M5 capture from inside its output directory."""
import hashlib
import json
import re
from pathlib import Path


def check(ok, detail):
    if not ok:
        raise ValueError(detail)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def verify():
    pins = Path(__file__).with_name("pin.sha256").read_text().splitlines()
    recorded = Path("identity.txt").read_text().splitlines()
    check([line.split("  ")[1] for line in recorded[:2]] == ["static", "loader"], "binary list")
    files = {path: digest for digest, path in
             (line.split("  ", 1) for line in recorded[:2] + pins)}
    for path, digest in files.items():
        check(sha(path) == digest, path)
    driver, = [p for p in files if p.endswith("libvulkan_kosmickrisp.dylib")]
    sdk, = [str(Path(p).resolve()) for p in files if p.endswith("libvulkan.1.dylib")]
    out = {}
    for name in ("static", "loader"):
        folder = Path(name + "-run")
        check((folder / "exit.txt").read_text().strip() == name + " 0", name)
        log = (folder / "run.log").read_text()
        check(not re.search(r"^(?:SCRIPT )?ERROR:", log, re.M), "runtime error")
        line, = re.findall(r"^COMMAND_ROUTE (.+)$", log, re.M)
        row = json.loads(line)
        check(row["engine"] == "635e230bc811246510ef2de5369dfeda777a3a52"
              and row["backend"] == row["requested"] == "vulkan"
              and row["device"] == "Apple M5 Max" and row["fallback"] is False
              and row["job"] == "upscale" and row["marker_readback"] is True
              and row["mode"] == "fsr2" and row["method"] == "forward_plus", row)
        selected = re.findall(r'^\[Vulkan Loader\] DRIVER: +Using "([^"]+)" with driver: "([^"]+)"$', log, re.M)
        loaded = re.findall(r"^dyld\[\d+\]: <[^>]+> (.*libvulkan.*dylib)$", log, re.M)
        if name == "loader":
            check(selected == [(row["device"], driver)] and sorted(loaded) == sorted([sdk, driver])
                  and "MoltenVK version" not in log, "wrong or missing Mesa route")
        else:
            check(not selected and not loaded and "MoltenVK version 1.4.2" in log, "static control")
        image = folder / "frame.png"
        check(image.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"), "missing PNG")
        out[name] = dict(probe=row, binary_sha256=files[name], selected=selected, loaded=loaded,
                         driver_sha256=files[driver] if selected else None,
                         png_sha256=sha(image), log_sha256=sha(folder / "run.log"),
                         warnings=re.findall(r"^WARNING: .+$", log, re.M))
    return out


if __name__ == "__main__":
    print(json.dumps(verify(), indent=2))
