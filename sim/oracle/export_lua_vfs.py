#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""Unpacks the text side of the BAR package, the engine's base content and a
map archive for the native sim's Lua host (sim/lua).

  export_lua_vfs.py [--sdp HASH | --sdd DIR] [--data DIR] [--map NAME] [--out DIR]

(--sdd: a game folder, a BAR git checkout, instead of the rapid pool; --data: the engine
data folder whose base/ and maps/ are read. UPSTREAM-SYNC.)

Recoil's Lua reads its files through the VFS: the game archive ("M"), the map
archive ("m") and the base content ("b"). The native host reads plain
directories instead, written here under sim/data.nosync/vfs/ (never in Git):

  game/<lower-case path>   every text file of the BAR package (.lua, .json,
                           .txt, .csv, .md, .glsl and friends are skipped by
                           size, see TEXT_EXT)
  base/<lower-case path>   springcontent.sdz and maphelper.sdz (.lua, .txt)
  map/<lower-case path>    the map archive's .lua and .txt files
  <root>/.vfs_index        every path of the archive, one per line with its
                           size, text or not: VFS.FileExists and VFS.DirList
                           answer for files that were not unpacked too
                           (models, sounds, compiled scripts)

No engine run. Standard library plus bsdtar (part of macOS) for the 7z map.
"""
import argparse
from functools import partial
import os
import shutil
import subprocess
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import export_scripts  # noqa: E402  (the rapid pool reader)
import safe_output  # noqa: E402

DATA_DIR = export_scripts.DATA_DIR
DATA_OUT = export_scripts.DATA_OUT
TEXT_EXT = (".lua", ".json", ".txt", ".csv", ".tdf", ".fbi", ".bos", ".h", ".md")


def write_file(root, name, data):
    path = os.path.join(root, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as fh:
        fh.write(data)


def write_index(root, entries):
    with open(os.path.join(root, ".vfs_index"), "w", encoding="utf-8") as fh:
        for name, size in sorted(entries):
            fh.write("%d\t%s\n" % (size, name))


def export_game(sdp, out, sdd=""):
    if sdd:
        name, files = export_scripts.sdd_package(sdd)
        read = export_scripts.read_disk
    else:
        name, files = export_scripts.pick_package(sdp, DATA_DIR)
        read = partial(export_scripts.pool_read, data_dir=DATA_DIR)
    root = os.path.join(out, "game")
    safe_output.clear(root, ignore_errors=True)        # (never through a link: VFS-WIPE)
    count = 0
    for path, (md5, size) in files.items():
        if path.endswith(TEXT_EXT):
            write_file(root, path, read(md5))
            count += 1
    os.makedirs(root, exist_ok=True)
    write_index(root, [(p, s) for p, (_m, s) in files.items()])
    return name, count, len(files)


def export_base(out):
    root = os.path.join(out, "base")
    safe_output.clear(root, ignore_errors=True)        # (never through a link: VFS-WIPE)
    os.makedirs(root, exist_ok=True)
    entries = []
    count = 0
    # (the order of the engine's base archives; a later one does not replace a file)
    for archive in ("springcontent.sdz", "maphelper.sdz"):
        with zipfile.ZipFile(os.path.join(DATA_DIR, "base", archive)) as zf:  # (DATA_DIR: --data)
            for info in zf.infolist():
                if info.is_dir():
                    continue
                low = info.filename.lower()
                if any(low == e[0] for e in entries):
                    continue
                entries.append((low, info.file_size))
                if low.endswith(TEXT_EXT):
                    write_file(root, low, zf.read(info))
                    count += 1
    write_index(root, entries)
    return count, len(entries)


def export_map(map_name, out):
    root = os.path.join(out, "map")
    safe_output.clear(root, ignore_errors=True)        # (never through a link: VFS-WIPE)
    os.makedirs(root, exist_ok=True)
    archive = os.path.join(DATA_DIR, "maps", map_name)
    if not os.path.exists(archive):
        raise SystemExit("map archive not found: " + archive)
    listing = subprocess.run(["bsdtar", "-tvf", archive], check=True, capture_output=True, text=True).stdout
    entries = []
    wanted = []
    for line in listing.splitlines():
        parts = line.split(None, 8)
        if len(parts) < 9 or parts[0].startswith("d"):
            continue
        name = parts[8]
        entries.append((name.lower(), int(parts[4])))
        if name.lower().endswith(TEXT_EXT):
            wanted.append(name)
    tmp = os.path.join(root, ".unpack")
    os.makedirs(tmp, exist_ok=True)
    subprocess.run(["bsdtar", "-xf", archive, "-C", tmp] + wanted, check=True)
    for name in wanted:
        with open(os.path.join(tmp, name), "rb") as fh:
            write_file(root, name.lower(), fh.read())
    shutil.rmtree(tmp)
    write_index(root, entries)
    return len(wanted), len(entries)


def main():
    global DATA_DIR
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--sdp", default="", help="package hash (prefix) under packages/; default: found automatically")
    parser.add_argument("--map", default="angel_crossing_1.4.sd7", help="map archive under maps/")
    parser.add_argument("--sdd", default=os.environ.get("BARSIM_GAME_SDD") or "", help="a game folder (BAR checkout) to read instead of the rapid pool (default: BARSIM_GAME_SDD)")
    parser.add_argument("--data", default=DATA_DIR, help="engine data folder (its base/ and maps/)")
    parser.add_argument("--out", default=os.path.join(os.environ.get("BARSIM_DATA_OUT") or DATA_OUT, "vfs"))
    args = parser.parse_args()
    DATA_DIR = args.data
    if not os.path.isdir(DATA_DIR):
        raise SystemExit("BAR package not found: " + DATA_DIR)
    name, n, total = export_game(args.sdp, args.out, args.sdd)
    print("game %s: %d text files of %d" % (name, n, total))
    n, total = export_base(args.out)
    print("base: %d text files of %d" % (n, total))
    n, total = export_map(args.map, args.out)
    print("map %s: %d text files of %d" % (args.map, n, total))
    print("BARSIM_LUA_VFS_EXPORT_OK " + args.out)


if __name__ == "__main__":
    main()
