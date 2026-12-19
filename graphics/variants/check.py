"""Compile and replay the same private review asset in Studio and a Studio PCK."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import struct
import sys

here = Path(__file__).resolve().parent
engine, source, graph, output = map(lambda x: Path(x).resolve(), sys.argv[1:5])
project = output / "project"
(project / "foundation").mkdir(parents=True)
(project / ".godot").mkdir()
(project / ".godot/global_script_class_cache.cfg").write_text("list=Array[Dictionary]([])\n")
(project / "project.godot").write_text("config_version=5\n")
home = output / "home"
home.mkdir()
env = dict(os.environ, HOME=str(home))
for path in (source / "features/ad0_fir/fir_tree_tall_6__tree_fir_tall_1.glb",
             source / "textures/ad0_fir_1_rgb_ad0_fir_2_alpha.ktx2", graph):
    if getattr(path.stat(), "st_flags", 0) & 0x40000000:
        raise ValueError(f"Nonresident input: {path}")


def run(name, args, executable=engine, **extra):
    log = output / (name + ".log")
    with log.open("w") as stream:
        result = subprocess.run([executable, *args], stdout=stream, stderr=subprocess.STDOUT,
                                env=dict(env, **extra), input=b"", timeout=120 if "--windowed" in args else 30, cwd=output)
    text = log.read_text()
    if result.returncode or "ERROR:" in text:
        raise RuntimeError(f"See {log}")
    return text


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024*1024), b""):
            digest.update(block)
    return digest.hexdigest()


run("compile", ["--headless", "--path", project, "--script", here / "compile_fir.gd", "--", source])
# Encode the raw GSTF v1 layout also written by Command texture_stream_v1.
pixels = (project / "fir.rgba8").read_bytes()
header = struct.pack("<4s6I", b"GSTF", 1, 256, 128, len(pixels), 5, 8)
offset = 0
for level in range(9):
    length = max(1, 256 >> level) * max(1, 128 >> level) * 4
    header += struct.pack("<II", offset, length)
    offset += length
(project / "fir.stex").write_bytes(header + bytes(16) + pixels)
shutil.copy(graph, project / "foundation/render_graph_v1.gd")
for name in ("material_input.gd", "texture_limits.gd", "settled_frame.gd", "verify.gd"):
    shutil.copy(here / name, project / name)
if "--game" in sys.argv:
    game = Path(sys.argv[sys.argv.index("--game") + 1]).resolve()
    todo = ["foundation/memory_keep_v1.json", "bridge/client/command_engine_world_assets_v1.gd"]
    while todo:
        name = todo.pop()
        if (project / name).exists():
            continue
        if ".." in name or name.startswith("/") or getattr((game / name).stat(), "st_flags", 0) & 0x40000000:
            raise ValueError(name)
        (project / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(game / name, project / name)
        todo.extend(re.findall(r'(?:preload\(|#include )"res://([^"]+)"', (project / name).read_text()))
pack = output / "fir.pck"
job = output / "pack.json"
files = [["res://" + str(p.relative_to(project)), str(p)] for p in sorted(project.rglob("*")) if p.is_file()]
job.write_text(json.dumps(dict(pack=str(pack), files=files)))
driver = here.parents[1] / "src/tools/driver.gd"
with (output / "pack.log").open("w") as log:
    with subprocess.Popen([engine, "--headless", "--path", project, "--script", driver],
                          env=dict(env, COMMAND_JOB=str(job)), stdin=subprocess.PIPE,
                          stdout=log, stderr=subprocess.STDOUT) as child:
        try:
            if child.wait(timeout=30):
                raise RuntimeError("pack failed")
        except subprocess.TimeoutExpired:
            child.kill()
            raise
if "ERROR:" in (output / "pack.log").read_text():
    raise RuntimeError("See pack.log")
options = sys.argv[5:]
if "--metal" in options and "--vulkan" in options:
    raise ValueError("choose one graphics driver")
driver_name = "vulkan" if "--vulkan" in options else "metal" if "--metal" in options else ""
visual = bool(driver_name)
renderer = "mobile" if "--mobile" in options else "forward_plus"
runtime = Path(options[options.index("--runtime") + 1]).resolve() if "--runtime" in options else engine
view = int(options[options.index("--view") + 1]) if "--view" in options else 0
if view not in range(4) or (not visual and (view or "--runtime" in options or "--mobile" in options)):
    raise ValueError("visual mode requires --metal or --vulkan and a view from 0 to 3")
flags = ["--windowed", "--rendering-driver", driver_name, "--rendering-method", renderer,
         "--resolution", "1920x1080", "--fixed-fps", "60", "--audio-driver", "Dummy"] if visual else ["--headless"]
proof = {"pack": sha(pack), "files": {name: sha(Path(path)) for name, path in files},
         "engine": sha(engine), "runtime": sha(runtime) if runtime != engine else None, "view": view}
for mode, args in (("preview", ["--path", project]), ("export", ["--main-pack", pack])):
    text = run(mode, flags + args + ["--script", "res://verify.gd"],
               executable=runtime, FIR_OUTPUT=str(output / mode), FIR_VIEW=str(view))
    if visual:
        device = [json.loads(line[7:]) for line in text.splitlines() if line.startswith("DEVICE ")]
        if len(device) != 1 or device[0]["driver"] != driver_name or device[0]["renderer"] != renderer:
            raise RuntimeError(f"requested {driver_name} {renderer}, got {device}")
        if not device[0]["adapter"] or proof.setdefault("device", device[0]) != device[0]:
            raise RuntimeError("different or missing graphics adapter")
        if "DEVICE_PASS 174764" not in text:
            raise RuntimeError("raw texture readback missing")
    rows = [json.loads(s[7:]) for s in text.splitlines() if s.startswith("RESULT ")]
    if "--game" in sys.argv and text.count("GAME ") != 5:
        raise RuntimeError("game binding missing")
    if "LIMITS_PASS" not in text or (visual and "DEVICE_PASS" not in text) or "VERIFY_PASS" not in text or len(rows) != 6:
        raise RuntimeError(mode)
    if [row["case"] for row in rows] != ["near", "budget", "restore", "hash", "unsupported", "refuse"]:
        raise RuntimeError("unexpected replay")
    if [row["decision"]["fallback"] for row in rows[:5]] != [False, True, False, True, True]:
        raise RuntimeError("incorrect fallback receipt")
    if visual:
        timeline = {}
        for line in text.splitlines():
            if line.startswith("CAPTURE "):
                _, case, draw, pending, digest, size = line.split(maxsplit=5)
                samples = timeline.setdefault(case, [])
                if int(draw) != len(samples) or size != "(1920, 1080)" or not re.fullmatch("[0-9a-f]{64}", digest):
                    raise RuntimeError("bad capture receipt: " + line)
                samples.append((int(pending), digest))
        proof.setdefault("captures", {})[mode] = timeline
        for row in rows[:-1]:
            samples = timeline.get(row["case"], [])
            if not 4 <= len(samples) <= 80 or samples[-3:] != [(0, samples[-1][1])] * 3:
                raise RuntimeError(f"{mode} {row['case']} never settled")
            row["frame"] = sha(output / (mode + "-" + row["case"] + ".png"))
    proof[mode] = rows
if visual:
    first = [case for case, samples in proof["captures"]["preview"].items()
             if samples[0][1] != proof["captures"]["export"][case][0][1]]
    proof["first_frame_differences"] = first
    print("First-frame differences", first)
(output / "receipt.json").write_text(json.dumps(proof, indent=2))
if proof["preview"] != proof["export"]:
    raise RuntimeError("preview/export mismatch")
if visual:
    a, b, c, d, e = [r["frame"] for r in rows[:-1]]
    if a == b or a != c or b != d or d != e:
        raise RuntimeError("frame stability or variant change failed")
print("PASS", proof["pack"], proof["files"]["res://foundation/render_graph_v1.gd"])
