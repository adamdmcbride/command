#!/usr/bin/env python3
"""Export the graphics drivers and libraries we built into one public folder (R-0702).

They live in Command OS (its main branch, where the driver lanes are merged), in Command Engine
(the Mac and Windows Mesa forks, Pi driver tools) and in ~/Developer/haswell-graphics. This copies the publishable parts into OUT (the public studio
repository's drivers/ folder), read-only: no branch is changed. It leaves out what must not be
published: receipts and results (screenshots, host logs), ssh and network files, Valve's Steam
runtime material, old patch versions (pending/), agents' status notes. Machine paths become ~.
OUT/MANIFEST.json says which commit every part came from, so the copy can be re-made as the lanes move.

Use --replay PREVIOUS/MANIFEST.json to repeat a reviewed export without pulling in new experiments.
Without it the result is a candidate for review, including private work from each selected branch.

    python3 -I scripts/export_command_drivers.py OUT [--replay MANIFEST.json] [--os ~/Developer/Command-OS] [--haswell ~/Developer/haswell-graphics]
"""
import argparse, io, json, os, re, subprocess, sys, tarfile
from pathlib import Path

# (what, Command OS ref, folder in it, place in OUT)
PARTS = [
    ("Command Mesa for the Pi 5 (V3DV 0001-0008, Vulkan 1.4, push descriptors, cache fixes, render-only WSI)", "main", "components/mesa/command", "mesa/pi5-command"),
    ("Earlier Pi Vulkan 1.4 series", "main", "components/mesa/vk14", "mesa/pi5-vk14-early"),
    ("Pipeline cache fix", "main", "components/mesa/cachefix", "mesa/cachefix"),
    ("Native DRM driver choice on Mesa 27 (not Zink)", "main", "components/mesa/deckard-27", "mesa/deckard-27"),
    ("Mesa notices", "main", "components/mesa/notices", "mesa/notices"),
    ("Mesa tests", "main", "components/mesa/tests", "mesa/tests"),
    ("Ray queries for V3DV, NVK and Lavapipe; Vulkan compute layer", "main", "components/mesa/ray-query", "mesa/ray-query"),
    ("Shared NIR and SPIR-V patches", "main", "components/mesa/shared-nir", "mesa/shared-nir"),
    ("Shared Mesa core patches (64 samplers)", "main", "components/mesa/shared", "mesa/shared"),
    ("VideoCore VII (Pi 5 GPU) half-float extract", "main", "components/mesa/videocore-vii", "mesa/videocore-vii"),
    ("Mesa experiments (Iris ray queries, HasVK)", "main", "components/mesa/experiments", "mesa/experiments"),
    ("Pi 5 default Mesa installer", "main", "components/mesa/pi5-default", "mesa/pi5-default"),
    ("Pi 5 Mesa lanes: base, combined, Vulkan 1.4, performance, standards, OpenGL 4.6, Vulkan video, OpenCL, hardware, Khronos, FP16, the M5 pi-driver branch", "main", "components/mesa/pi5", "mesa/pi5"),
    ("Intel Haswell Mesa: OpenGL (crocus, rusticl), Vulkan (HasVK), performance, shared, iris16 trials", "main", "components/intel/mesa", "mesa/intel"),
    ("Intel MacBook upscale work (HasVK global loads, i915 panel-fitter filter)", "main", "components/intel/macbookpro11/upscale", "intel/macbookpro11-upscale"),
    ("Pi 5 kernel: V3D backports, syncobj timeline, the r26 board patch", "main", "components/pi5/kernel", "kernel/pi5"),
    ("V3D GPU virtual memory (kernel and Mesa)", "main", "components/pi5/v3d-gpuvm", "kernel/v3d-gpuvm"),
    ("Valve kernel display patches for the Pi 5 (vc4/HVS, clocks, async)", "main", "components/valve-kernel/patches", "kernel/valve-pi5/patches"),
    ("Valve kernel Pi 5 board files", "main", "components/valve-kernel/board", "kernel/valve-pi5/board"),
    ("External GPU on the Pi 5 (NVK WSI, TTM, selector)", "main", "components/pi5/egpu", "pi5/egpu"),
    ("Pi 5 display memory", "main", "components/pi5/display-memory", "pi5/display-memory"),
    ("Pi GPU selection", "main", "components/gaming/pi-gpu", "pi5/pi-gpu"),
    ("Gamescope patches (performance)", "main", "components/performance/graphics/gamescope", "gamescope"),
    ("Gamescope patches for the Pi 5 seat (scan-out, Wayland buffers, linear fallback)", "main", "components/gaming/pi5/gamescope", "gamescope/pi5"),
    ("KWin display scaler (zero-copy presentation, plane scaling, swapchain trims)", "main", "components/performance/display-scaler", "kwin/display-scaler"),
    ("FEX and Xwayland GLX compatibility patches", "main", "components/gaming/pi5/compat", "compat/pi5"),
]
# (what, Command Engine folder, place in OUT, git bundles allowed)
ENGINE_PARTS = [
    ("Mesa forks for Mac and Windows: KosmicKrisp command-layer and command-layer-rt (Metal hand-off, ray tracing), Dozen and glvk (under-1); git bundles on upstream Mesa", "patches/mesa", "mesa/mac-windows-forks", True),
    ("Pi V3DV driver experiments and tools", "tools/pi_driver", "mesa/pi5-v3dv-experiments", False),
    ("Direct presentation policy", "docs/render-plan/direct-present", "present/direct-present", False),
]

# never published: logs and pictures of runs, old versions, notes, keys, Valve's runtime
LEAVE = re.compile(r"(^|/)(logs|receipts|results[^/]*|pending|ssh|captures?|screens?|shots?|[^/]+-run\.root)(/|$)|(^|/)(STATUS|CODEX_|CLAUDE_)[^/]*$"
                   r"|\.(png|jpe?g|webp|log|bin|zst|xz|gz|tar|zip|dylib|so|exe|dll|bundle|pem|key|p12|cer|mobileprovision)$"
                   r"|(^|/)(probe-kit[^/]*|physical-progress\.json|source-check\.log|host-packages\.tsv|.*\.nmconnection|ssh\.service)$", re.I)
PRIVATE = [(re.compile(r"/Users/adam/"), "~/"), (re.compile(r"/home/adam[a-z]*/"), "~/"), (re.compile(r"/home/deck/"), "~/"), (re.compile(r"C:\\\\?Users\\\\?adamd\\\\?"), "%USERPROFILE%\\\\"),
           (re.compile(r"\b100\.\d{1,3}\.\d{1,3}\.\d{1,3}\b"), "<host>"), (re.compile(r"\badam[a-z]*@"), "user@")]
NO = re.compile(r"BEGIN [A-Z ]*PRIVATE KEY|gh[pousr]_[A-Za-z0-9]{20,}|sk-ant-|AKIA[0-9A-Z]{16}")


def git(repo, *args, raw=False):
    out = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, check=True)
    return out.stdout if raw else out.stdout.decode().strip()


def copy_tree(repo, ref, folder, to, kept, left, bundles=False):
    data = git(repo, "archive", "--format=tar", ref, *([folder] if folder else []), raw=True)
    with tarfile.open(fileobj=io.BytesIO(data)) as tar:
        for one in tar.getmembers():
            if not one.isfile():
                continue
            inside = one.name[len(folder):].lstrip("/") if folder else one.name
            if bundles and inside.endswith(".bundle"):
                path = to / inside
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(tar.extractfile(one).read())
                kept.append(str(path))
                continue
            if LEAVE.search(inside):
                left.append(f"{folder}/{inside}")
                continue
            body = tar.extractfile(one).read()
            try:
                text = body.decode()
            except UnicodeDecodeError:
                left.append(f"{folder}/{inside} (binary)")
                continue
            for pattern, put in PRIVATE:
                text = pattern.sub(put, text)
            if NO.search(text):
                left.append(f"{folder}/{inside} (looks like a key or token)")
                continue
            path = to / inside
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            if one.mode & 0o111:
                path.chmod(0o755)
            kept.append(str(path))


def main():
    ask = argparse.ArgumentParser()
    ask.add_argument("out")
    ask.add_argument("--os", default=str(Path.home() / "Developer/Command-OS"))
    ask.add_argument("--haswell", default=str(Path.home() / "Developer/haswell-graphics"))
    ask.add_argument("--engine", default=str(Path(__file__).resolve().parent.parent))
    ask.add_argument("--replay", type=Path, help="use the exact commits from a previous export")
    a = ask.parse_args()
    out, repo = Path(a.out), Path(a.os)
    if out.exists() and any(out.iterdir()):
        ask.error("export to a new or empty directory to avoid keeping stale files")
    engine, haswell = Path(a.engine), Path(a.haswell)
    # Paths and repository choices come only from the export list above.
    parts = [({"what": what, "branch": ref, "from": folder, "to": place}, repo, False)
             for what, ref, folder, place in PARTS]
    parts.extend(({"what": what, "repo": "Command Engine", "from": folder, "to": place}, engine, bundles)
                 for what, folder, place, bundles in ENGINE_PARTS)
    manifest = {"schema": "command.drivers.v1", "from": "Command OS", "parts": [], "left_out": []}
    pins = {}
    if a.replay:
        previous = json.loads(a.replay.read_text())
        if previous.get("schema") != manifest["schema"]:
            ask.error("unexpected export schema")
        pins = {p["to"]: p for p in previous["parts"]}
        if len(pins) != len(previous["parts"]):
            ask.error("duplicate export destination")
    include_haswell = "haswell-graphics" in pins if a.replay else (haswell / ".git").exists()
    if include_haswell:
        parts.append(({"what": "haswell-graphics: C++17 SPIR-V compatibility for Haswell GPUs (our own, BSD-2)",
                       "repo": "haswell-graphics", "to": "haswell-graphics"}, haswell, False))
    if a.replay and set(pins) != {part["to"] for part, _, _ in parts}:
        ask.error("export destinations differ from this version of the exporter")

    # Resolve each moving ref once before copying. A replay may intentionally
    # use different revisions of the same branch for different destinations.
    revisions = {}
    for part, source, _ in parts:
        place = part["to"]
        ref = part.get("branch", "HEAD")
        if a.replay:
            pin = pins[place]
            if any(part.get(key) != pin.get(key) for key in ("from", "repo", "branch")):
                ask.error(f"source mismatch for {place}")
            ref = pin["commit"]
            if not re.fullmatch(r"[0-9a-f]{40}", ref):
                ask.error(f"expected a full Git commit for {place}")
        if (source, ref) not in revisions:
            revisions[source, ref] = git(source, "rev-parse", "--verify", ref + "^{commit}")
        part["commit"] = revisions[source, ref]
        if a.replay and part["commit"] != ref:
            ask.error(f"revision is not a commit for {place}")

    out.mkdir(parents=True, exist_ok=True)
    for part, source, bundles in parts:
        place, commit = part["to"], part["commit"]
        kept, left = [], []
        copy_tree(source, commit, part.get("from", ""), out / place, kept, left, bundles)
        if a.replay and len(kept) != pins[place]["files"]:
            ask.error(f"export count changed for {place}")
        part["files"] = len(kept)
        manifest["parts"].append(part)
        manifest["left_out"] += [f"{place}/{x}" for x in left] if place == "haswell-graphics" else left
        print(f"{place}: {len(kept)} files from {commit[:9]}")
    if a.replay:
        # Earlier exports appended some groups in separate runs. Preserve their
        # JSON ordering only after independently rebuilding all the entries.
        if sorted(manifest["left_out"]) != sorted(previous["left_out"]):
            ask.error("excluded files changed")
        manifest["left_out"] = previous["left_out"]
        if manifest != previous:
            ask.error("replayed manifest differs from the reviewed export")
        manifest = previous
    (out / "MANIFEST.json").write_text(json.dumps(manifest, indent=1) + "\n")
    print(f"left out: {len(manifest['left_out'])} files (MANIFEST.json lists them)")


if __name__ == "__main__":
    sys.exit(main())
