#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""Exports another map for the native sim and the Godot client.

  export_map.py "Comet Catcher Remake 1.8" [...]

What run_oracle.py export writes for the map of its start script, for a map
named here, without touching the shared definitions: everything goes to
sim/data.nosync/maps/<slug>/ (never in Git):

  heights.f32 types.u8 metal.f32 map.json   as run_oracle.py export
  feature_defs.json lua/                     the feature definitions and Lua
                                             definition tables with this map
                                             loaded (map features are part of
                                             them, so their ids are the map's)
  vfs/map                                    the map archive's text files
                                             (vfs/game and vfs/base link to the
                                             shared ones)
  diffuse.dxt1 diffuse.json                  the map's own ground picture at 4
                                             texels a square (the SMT tiles'
                                             second mip level, put together)
  minimap.dxt1                               the SMF's 1024 x 1024 minimap

Recoil is run through run_oracle.py's own session and lock (twice per map: the
map and definitions, and the Lua definition tables). Needs 7z or bsdtar.
"""
import argparse
import json
import os
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "lua/oracle"))
import export_lua_vfs  # noqa: E402
import run_lua_oracle  # noqa: E402
import run_oracle  # noqa: E402


def start_script(session, map_name):
    text = open(run_oracle.STARTSCRIPT_TWO_TEAMS, encoding="utf-8").read()
    changed = text.replace("mapname=Angel Crossing 1.4;", f"mapname={map_name};")
    if changed == text:
        raise SystemExit("the start script does not name the map that is replaced")
    path = os.path.join(session, "startscript.txt")
    with open(path, "w", encoding="utf-8") as f:
        f.write(changed)
    return path


def archive_of(map_name):
    stem = run_oracle.map_slug(map_name)
    maps = os.path.join(export_lua_vfs.DATA_DIR, "maps")
    for name in sorted(os.listdir(maps)):
        if name.endswith(".sd7") and run_oracle.map_slug(os.path.splitext(name)[0]) == stem:
            return os.path.join(maps, name)
    raise SystemExit(f"no map archive for {map_name} under {maps}")


def archive_file(archive, name):
    return subprocess.run(["bsdtar", "-xOf", archive, name], check=True, capture_output=True).stdout


def ground_picture(archive, map_dir):
    """SMT tiles are 32 x 32 DXT1 with four mip levels (680 bytes). Their second
    level (16 x 16, 4 x 4 blocks) is put together block by block: no decoding."""
    names = subprocess.run(["bsdtar", "-tf", archive], check=True, capture_output=True, text=True).stdout.splitlines()
    smf_name = next(n for n in names if n.lower().endswith(".smf"))
    smf = archive_file(archive, smf_name)
    header = struct.unpack("<16s7i2f7i", smf[:80])
    mapx, mapy, tile_size, tiles_ptr, mini_ptr = header[3], header[4], header[7], header[12], header[13]
    if tile_size != 32:
        raise SystemExit("unexpected SMT tile size")
    with open(os.path.join(map_dir, "minimap.dxt1"), "wb") as f:
        f.write(smf[mini_ptr:mini_ptr + 1024 * 1024 // 2])
    num_files, _num_tiles = struct.unpack("<2i", smf[tiles_ptr:tiles_ptr + 8])
    at = tiles_ptr + 8
    tiles = []
    smt_names = [n for n in names if n.lower().endswith(".smt")]
    for _ in range(num_files):
        count, = struct.unpack("<i", smf[at:at + 4])
        end = smf.index(b"\0", at + 4)
        wanted = smf[at + 4:end].decode("latin-1").replace("\\", "/").split("/")[-1].lower()
        at = end + 1
        smt = archive_file(archive, next((n for n in smt_names if n.split("/")[-1].lower() == wanted), smt_names[0]))
        for tile in range(count):
            start = 32 + tile * 680 + 512          # past the 32 x 32 level (64 blocks)
            tiles.append(smt[start:start + 128])       # 16 x 16: 16 blocks
    across, down = mapx // 4, mapy // 4
    index = struct.unpack(f"<{across * down}i", smf[at:at + across * down * 4])
    out = bytearray()
    for row in range(down):
        line = [tiles[index[row * across + column]] for column in range(across)]
        for block_row in range(4):
            for tile in line:
                out += tile[block_row * 32:block_row * 32 + 32]
    with open(os.path.join(map_dir, "diffuse.dxt1"), "wb") as f:
        f.write(out)
    with open(os.path.join(map_dir, "diffuse.json"), "w") as f:
        json.dump({"width": across * 16, "height": down * 16, "format": "dxt1", "bytes": len(out)}, f)
    return across * 16, down * 16


def export_map(map_name, timeout):
    archive = archive_of(map_name)
    map_dir = os.path.join(run_oracle.DATA_OUT, "maps", run_oracle.map_slug(map_name))
    os.makedirs(map_dir, exist_ok=True)

    session = run_oracle.prepare_session("export")
    out = run_oracle.run_engine(session, timeout, start_script(session, map_name))
    info = json.load(open(os.path.join(out, "map.json")))
    if run_oracle.map_slug(info["mapName"]) != run_oracle.map_slug(map_name):
        raise SystemExit(f"the engine loaded {info['mapName']}, not {map_name}")
    for name in ("heights.f32", "types.u8", "metal.f32", "feature_defs.json"):
        shutil.copyfile(os.path.join(out, name), os.path.join(map_dir, name))
    info["gravity"] = run_oracle.map_gravity(info["gravity"])
    max_metal = run_oracle.map_max_metal(info["mapName"])
    if max_metal is not None:
        info["maxMetal"] = max_metal
    run_oracle.add_map_hardness(info)
    ordered = run_oracle.feature_creation_order(info["mapName"], info["features"])
    info["featureOrder"] = "map_creation_order" if ordered is not None else "by_id"
    if ordered is not None:
        info["features"] = ordered
    with open(os.path.join(map_dir, "map.json"), "w") as f:
        json.dump(info, f)
    same_units = open(os.path.join(out, "defs.json"), "rb").read() and [
        (u["id"], u["name"]) for u in json.load(open(os.path.join(out, "defs.json")))["unitDefs"]
    ] == [(u["id"], u["name"]) for u in json.load(open(os.path.join(run_oracle.DATA_OUT, "defs.json")))["unitDefs"]]

    session = run_lua_oracle.session_for("luadefs")
    out = run_oracle.run_engine(session, timeout, start_script(session, map_name))
    lua_dir = os.path.join(map_dir, "lua")
    os.makedirs(lua_dir, exist_ok=True)
    for name in ("lua_unitdefs.json", "lua_featuredefs.json", "lua_weapondefs.json", "lua_constants.json"):
        shutil.copyfile(os.path.join(out, name), os.path.join(lua_dir, name))

    vfs = os.path.join(map_dir, "vfs")
    os.makedirs(vfs, exist_ok=True)
    for name in ("game", "base"):
        link = os.path.join(vfs, name)
        if not os.path.lexists(link):
            os.symlink(os.path.join("../../../vfs", name), link)
    unpacked, total = export_lua_vfs.export_map(os.path.basename(archive), vfs)
    picture = ground_picture(archive, map_dir)
    expected = (info["mapx"] + 1) * (info["mapy"] + 1) * 4
    actual = os.path.getsize(os.path.join(map_dir, "heights.f32"))
    print(f"map: {info['mapName']} {info['mapx']}x{info['mapy']} squares, {len(info['features'])} features ({info['featureOrder']}), "
          f"heights {actual} bytes (expected {expected}), metal squares {info.get('metalSquares')}, unit definitions as shared={same_units}, "
          f"map files {unpacked} of {total}, ground {picture[0]}x{picture[1]} -> {os.path.relpath(map_dir, run_oracle.ROOT)}")
    return actual == expected and same_units


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("maps", nargs="+")
    parser.add_argument("--timeout", type=int, default=300)
    args = parser.parse_args()
    ok = all([export_map(name, args.timeout) for name in args.maps])
    print("BARSIM_MAP_EXPORT_" + ("OK" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
