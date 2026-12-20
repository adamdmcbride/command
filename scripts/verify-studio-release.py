#!/usr/bin/env python3
"""Check one committed source, then optionally test a signed Mac Studio re-export."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TREES = ("studio", "sim", "dispatcher", "tools/asset_studio", "godot/foundation", "godot-engine", "tools/command-godot", "drivers")
REQUIRED = (
    "studio/app/main.tscn", "studio/app/main.gd", "studio/app/icon.icns",
    "studio/src/tools/ask.rs", "studio/src/tools/local.rs", "studio/src/tools/graphics.rs",
    "studio/src/tools/target.rs", "studio/binding/command_steady.cpp",
    "studio/graphics/world/tests/far.gd", "studio/tests/web/far.mjs",
    "tools/asset_studio/apple/command_apple_ai.swift", "tools/asset_studio/hy3d/serve.patch",
    "studio/src/tools/media.rs", "studio/engine/mesa_kit.py", "studio/release/launcher/Cargo.toml",
    "godot/foundation/render_graph_v1.gd", "godot/foundation/shader_targets_v1.json",
    "tools/command-godot/GodotCommit", "tools/command-godot/checkout.rs",
    "scripts/studio-runtime.py", "scripts/godot-bin.sh", "tools/command-godot/GodotRevision",
)
GRAPHICS = ("Frameworks/libvulkan.1.dylib", "Frameworks/libvulkan_kosmickrisp.dylib",
            "Resources/vulkan/icd.d/kosmic.json", "Resources/command-graphics.json",
            "Resources/command-graphics-notices.txt")


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def git(*args):
    return subprocess.check_output(["git", "-C", ROOT, *args], text=True).strip()


def source():
    head = git("rev-parse", "HEAD")
    names = set(git("ls-tree", "-r", "--name-only", head, "--", *REQUIRED).splitlines())
    missing = [p for p in REQUIRED if p not in names or not (ROOT / p).is_file()]
    require(not missing, f"missing committed Studio components {missing}")
    dirty = git("status", "--porcelain", "--untracked-files=normal", "--", *TREES,
                "scripts/verify-studio-release.py", "scripts/godot-bin.sh", "scripts/studio-runtime.py")
    require(not dirty, f"uncommitted package inputs\n{dirty[:700]}")
    commit = "tools/command-godot/GodotCommit"
    pin = git("show", head + ":tools/command-godot/GodotRevision")
    require(git("hash-object", "-t", "commit", commit) == pin, "Godot commit differs from revision")
    require(git("show", head + ":" + commit).splitlines()[0] == "tree " + git("rev-parse", head + ":godot-engine"),
            "published Godot sources differ from pinned tree")
    return dict(central_source=head, trees={p: git("rev-parse", head + ":" + p) for p in TREES},
                external_fork_candidate=pin)


def check_pin(actual, pin):
    require(pin.get("branch") == "main", "expected the main Studio source")
    require(pin.get("studio_tree") == actual["trees"]["studio"], "conflicting Studio tree")
    for field in ("central_source", "external_fork_candidate", "trees"):
        require(actual[field] == pin.get(field), "different release input " + field)
    require(pin.get("allow_stock") is False and pin.get("allow_rc") is False and
            pin.get("official_version") == "4.8.stable", "unapproved engine policy")


def digest(file):
    require(file.is_file() and not file.is_symlink(), f"missing or linked {file}")
    with file.open("rb") as handle:
        sha = hashlib.sha256()
        for block in iter(lambda: handle.read(1 << 20), b""):
            sha.update(block)
        return sha.hexdigest()


def profiles(exe):
    require(exe.parent.parts[-2:] == ("Contents", "MacOS"), "expected Mac app")
    require(not os.path.lexists(str(exe) + ".profiles"), "profile data in code directory")
    pins = exe.parents[1] / "Resources" / (exe.name + ".profiles")
    present = {p for p in ("portable", "m3", "m5", "avx2") if os.path.lexists(str(exe) + "." + p)}
    if not present and not os.path.lexists(pins):
        return {}
    require(pins.is_file() and not pins.is_symlink(), "missing profile pins")
    pairs = [line.split() for line in pins.read_text().splitlines()]
    require(all(len(pair) == 2 for pair in pairs), "bad profile record")
    entries = dict(pairs)
    require(len(entries) == len(pairs) and set(entries) == present and pairs and pairs[0][0] == "portable",
            "profile set mismatch or portable fallback missing")
    for key, expected in entries.items():
        require(digest(Path(str(exe) + "." + key)) == expected, f"changed {key} runtime")
    return entries


def package(exe):
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", "--deep", exe.parents[2]], check=True)
    return dict(profiles=profiles(exe), mesa={p: digest(exe.parents[1] / p) for p in GRAPHICS})


def code_digest(exe):
    # Re-signing changes the signature on the main executable. Leave the approved file intact.
    with tempfile.TemporaryDirectory() as folder:
        copy = Path(folder) / "program"
        shutil.copyfile(exe, copy)
        subprocess.run(["/usr/bin/codesign", "--remove-signature", copy], check=True)
        return digest(copy)


def reexport(app):
    # Only called on the newly signed, local build made by studio/app/build.sh.
    selected = Path(subprocess.check_output([ROOT / "scripts/godot-bin.sh"], text=True).strip())
    baseline = package(selected)
    studio = app / "Contents/MacOS/Command Engine Studio"
    require(code_digest(studio) == code_digest(selected), "Studio launcher differs from selected build")
    require(package(studio) == baseline, "Studio dropped or changed graphics or CPU profiles")
    with tempfile.TemporaryDirectory() as folder:
        home = Path(folder).resolve()
        project = home / "Skirmish"
        project.mkdir()
        for name in ("main.gd", "main.tscn", "project.godot"):
            shutil.copyfile(ROOT / "studio/examples/skirmish" / name, project / name)
        settings = project / "project.godot"
        settings.write_text(settings.read_text().replace("viewport_width=960", "viewport_width=1280")
                            .replace("viewport_height=540", "viewport_height=720"))
        env = dict(os.environ, HOME=str(home))
        for key in ("COMMAND_ENGINE", "COMMAND_KITS", "COMMAND_PORTABLE", "GODOT_BIN", "COMMAND_GODOT_BINARY"):
            env.pop(key, None)
        report = subprocess.run([studio, "build", json.dumps({"project": str(project)})],
                                text=True, capture_output=True, cwd=home, env=env, timeout=360)
        require(report.returncode == 0, "signed re-export failed " + (report.stdout + report.stderr)[-1200:])
        require("smoke: unverified" not in report.stdout and "problems:" not in report.stdout,
                "re-export smoke did not pass")
        exported = project / "build/Skirmish.app/Contents/MacOS/Skirmish"
        require(package(exported) == baseline, "second export changed graphics or CPU profiles")
        require(code_digest(exported) == code_digest(studio), "second export changed the launcher")
        archive = project / "build/Skirmish.zip"
        relocated = home / "relocated"
        subprocess.run(["/usr/bin/ditto", "-x", "-k", archive, relocated], check=True, timeout=120)
        moved = relocated / "Skirmish.app/Contents/MacOS/Skirmish"
        require(package(moved) == baseline and digest(moved) == digest(exported), "relocation mismatch")
        require(digest(moved.parents[1] / "Resources/Skirmish.pck") ==
                digest(exported.parents[1] / "Resources/Skirmish.pck"), "relocated game pack changed")
        return dict(studio=digest(studio), reexport=digest(exported), **baseline)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", type=Path)
    parser.add_argument("--app", type=Path)
    args = parser.parse_args()
    actual = source()
    if args.manifest:
        check_pin(actual, json.loads(args.manifest.read_text()))
    if args.app:
        actual["mac_reexport"] = reexport(args.app.resolve(strict=True))
    require(git("rev-parse", "HEAD") == actual["central_source"], "source moved during check")
    print(json.dumps(actual, sort_keys=True))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        sys.exit(f"Studio verification failed ({error})")
