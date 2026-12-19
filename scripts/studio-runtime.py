#!/usr/bin/env python3
"""Return the exact local Command Engine Studio binary selected during qualification."""
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
UPSTREAM = "6b1d9928daae3867beddb1110a99468b4b09cf34"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            sha.update(block)
    return sha.hexdigest()


def unique_fields(pairs):
    fields = dict(pairs)
    require(len(fields) == len(pairs), "duplicate receipt field")
    return fields


def check_graphics(data, exe):
    """Use the owner receipt as authority, never the neighboring manifest alone."""
    def checked(path):
        before = path.lstat()
        if not stat.S_ISREG(before.st_mode) or getattr(before, "st_flags", 0) & (0x40000000 | getattr(stat, "UF_OFFLINE", 0)):
            raise ValueError("unsafe graphics file")
        sha = digest(path)
        after = path.lstat()
        if (before.st_dev, before.st_ino, before.st_size, before.st_ctime_ns) != (
                after.st_dev, after.st_ino, after.st_size, after.st_ctime_ns):
            raise ValueError("graphics file changed")
        return sha

    graph = Path(__file__).resolve().parents[1] / "godot/foundation/render_graph_v1.gd"
    graph_sha = checked(graph)
    if data.get("graph_sha256", graph_sha) != graph_sha:
        raise ValueError("different render graph")
    package = data.get("mac_package", {})
    if not isinstance(package, dict):
        raise ValueError("invalid Mac approval")
    files = package.get("files", data.get("mac_files"))
    if (sys.platform != "darwin" and exe.parent.name != "MacOS"
            and "mac_package" not in data and "mac_files" not in data):
        # Loose non-Mac POSIX approvals have no bundled Mac graphics descriptor.
        if data.get("graph_sha256") != graph_sha:
            raise ValueError("missing render graph approval")
        return

    name = "Command Engine Studio"
    if (exe.parent.name != "MacOS" or exe.parent.parent.name != "Contents"
            or exe.name not in (name, name + ".portable", name + ".m5")):
        raise ValueError("expected Studio Mac bundle")
    root = exe.parent.parent
    if (not isinstance(files, dict) or data.get("mac_files", files) != files
            or files.get("MacOS/" + exe.name) != data["sha256"]
            or {x.name for x in root.parent.iterdir()} != {"Contents"}):
        raise ValueError("missing or conflicting Studio inventory")

    actual = {}

    def visit(folder):
        for child in folder.iterdir():
            if stat.S_ISDIR(child.lstat().st_mode):
                visit(child)
            else:
                key = child.relative_to(root).as_posix()
                if key not in files:
                    raise ValueError("unexpected Studio payload")
                actual[key] = checked(child)

    visit(root)
    if actual != files:
        raise ValueError("Studio inventory mismatch")

    def document(key):
        raw = (root / key).read_bytes()
        if hashlib.sha256(raw).hexdigest() != files.get(key):
            raise ValueError("unapproved graphics metadata")
        return raw

    meta = json.loads(document("Resources/command-graphics.json"), object_pairs_hook=unique_fields)
    if (not isinstance(meta, dict) or meta.get("schema") != "command.graphics.mac.1"
            or meta.get("graph") != graph_sha):
        raise ValueError("different Studio render graph")
    icd = "Resources/vulkan/icd.d/kosmic.json"
    driver = "Frameworks/libvulkan_kosmickrisp.dylib"
    for key, rel in (("manifest", icd), ("driver", driver), ("layer", "Frameworks/libvulkan.1.dylib"),
                     ("notices", "Resources/command-graphics-notices.txt")):
        if rel not in files or meta.get(key) != files[rel]:
            raise ValueError("incorrect Studio graphics " + key)
    config = json.loads(document(icd), object_pairs_hook=unique_fields)
    if (not isinstance(config, dict) or not isinstance(config.get("ICD"), dict)
            or config["ICD"].get("library_path") != "../../../" + driver):
        raise ValueError("unexpected Mesa ICD")
    rows = document("Resources/" + name + ".profiles").decode("utf-8").splitlines()
    if len(rows) != 2:
        raise ValueError("unexpected Studio profiles")
    for profile in ("portable", "m5"):
        rel = "MacOS/" + name + "." + profile
        if rel not in files or rows.count(profile + " " + files[rel]) != 1:
            raise ValueError("invalid Studio profile")


def resolve(receipt):
    require(os.name != "nt", "no approved Windows Studio receipt")
    require(receipt.exists(), "missing verified active.json")
    for item, kind in ((receipt.parent, stat.S_ISDIR), (receipt, stat.S_ISREG)):
        meta = item.lstat()
        require(kind(meta.st_mode) and meta.st_uid == os.getuid() and not (meta.st_mode & 0o022),
                "unsafe receipt permissions")
    info = json.loads(receipt.read_text(encoding="utf-8"), object_pairs_hook=unique_fields)
    require(isinstance(info, dict), "bad receipt")
    fork = (ROOT / "tools/command-godot/GodotRevision").read_text().strip()
    require(info.get("upstream") == UPSTREAM and info.get("fork") == fork, "wrong source")
    require(info.get("mesa_vulkan") is True, "missing Mesa/Vulkan qualification")
    tree = info.get("studio_tree", "")
    require(isinstance(tree, str) and re.fullmatch("[0-9a-f]{40}", tree), "invalid Studio tree")
    current = subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "HEAD:studio"],
                                      text=True, stderr=subprocess.DEVNULL).strip()
    require(current == tree, "different Studio source tree")
    version = info.get("version", "")
    require(isinstance(version, str) and re.fullmatch(r"4\.8\.stable\.custom_build\.[0-9a-f]{9,40}", version)
            and fork.startswith(version.rsplit(".", 1)[-1]), "wrong engine version")
    path = Path(info["executable"])
    require(path.is_absolute() and path.is_file() and os.access(path, os.X_OK)
            and "\n" not in str(path) and path.resolve() == path, "invalid Studio executable")
    for key in ("GODOT_BIN", "COMMAND_GODOT_BINARY", "GODOT", "GAME_BIN"):
        override = os.environ.get(key)
        require(not override or override == str(path), "unapproved " + key)
    for key in ("BAR_GODOT", "COMMAND_GODOT"):
        require(os.environ.get(key, "") in ("", "4.8", "4.8-stable"), "obsolete " + key)
    require(digest(path) == info.get("sha256"), "Studio executable hash mismatch")
    check_graphics(info, path)
    actual = subprocess.check_output([str(path), "--version"], text=True, timeout=15).strip()
    require(actual == version, "version probe mismatch")
    return path


if __name__ == "__main__":
    try:
        print(resolve(Path.home() / ".local/share/command/studio48/active.json"))
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError) as exc:
        sys.exit(f"Command Engine Studio 4.8 stable required ({exc}). Select a qualified Studio build.")
