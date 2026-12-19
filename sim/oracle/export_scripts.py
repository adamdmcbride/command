#!/usr/bin/env python3
"""Exports BAR's COB unit scripts and model piece trees for the native sim.

  export_scripts.py [--sdp HASH | --sdd DIR] [--out DIR] [--data DIR] [--game DIR]...

Reads the BAR package straight from the rapid pool inside the Mac app
(packages/<hash>.sdp is the file index, pool/ holds the gzipped files) and
writes, under sim/data.nosync/ (never in Git):

  scripts/<lower-case path>.cob   every compiled COB script, byte for byte
  model_pieces.json               barsim.model_pieces.v1: for every .s3o model
                                  its pieces in the order Recoil numbers them
                                  (LocalModel::CreateLocalModelPieces: depth
                                  first, children in file order), each with
                                  its parent index, its offset from the parent
                                  and the first two vertices (what emit
                                  position and direction are derived from)
  scripts_index.json              which script and model each unit def uses,
                                  when defs.json carries scriptName, and
                                  which Lua script BAR's unit_script gadget
                                  runs for it ("luaScript"; "luaShadowsCob"
                                  when the definition names a .cob file that
                                  the sim would otherwise run)

A game folder that depends on BAR (--game, an .sdd) adds its own scripts/*.cob and
objects3d/*.s3o, as Recoil would find them over BAR's.
--sdd reads a game folder instead (a BAR git checkout, UPSTREAM-SYNC: scripts/upstream-sync.sh
bar-checkout); --data is the engine data folder the map is read from.

No engine run is needed. Standard library only.
"""
import argparse
from functools import partial
import gzip
import json
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DATA_DIR = os.path.join(ROOT, "dist/Beyond All Reason Mac.app/Contents/Resources/data")
DATA_OUT = os.environ.get("BARSIM_DATA_OUT") or os.path.join(ROOT, "sim/data.nosync")


def read_sdp(path):
    """Returns {lower-case name: (md5 hex, size)} for one package index."""
    data = gzip.open(path, "rb").read()
    files = {}
    pos = 0
    while pos < len(data):
        n = data[pos]
        name = data[pos + 1:pos + 1 + n].decode("utf-8", "replace")
        pos += 1 + n
        md5 = data[pos:pos + 16].hex()
        size = struct.unpack(">I", data[pos + 20:pos + 24])[0]
        pos += 24
        files[name.lower()] = (md5, size)
    return files


def pool_read(md5, data_dir=DATA_DIR):
    return gzip.open(os.path.join(data_dir, "pool", md5[:2], md5[2:] + ".gz"), "rb").read()


def pick_package(wanted, data_dir=DATA_DIR):
    packages = os.path.join(data_dir, "packages")
    candidates = []
    for name in sorted(os.listdir(packages)):
        if not name.endswith(".sdp"):
            continue
        if wanted and not name.startswith(wanted):
            continue
        files = read_sdp(os.path.join(packages, name))
        if "scripts/units/armck.cob" in files and "modinfo.lua" in files:
            candidates.append((name, files))
    if not candidates:
        raise SystemExit("no BAR package with unit scripts found under " + packages)
    if len(candidates) > 1:
        # prefer the one the exported definitions came from
        try:
            game = json.load(open(os.path.join(DATA_OUT, "defs.json")))["game"]
        except (OSError, ValueError, KeyError):
            game = ""
        for name, files in candidates:
            modinfo = pool_read(files["modinfo.lua"][0], data_dir).decode("utf-8", "replace")
            version = game.split(" ")[-1] if game else ""
            if version and version in modinfo:
                return name, files
        raise SystemExit("several BAR packages found, pass --sdp: " + ", ".join(n for n, _ in candidates))
    return candidates[0]


def sdd_package(folder):
    """A game folder (a BAR git checkout): (its name, {lower-case path: (its path on disk,
    size)}), the shape pick_package answers with; read the files with read_disk."""
    files = {}
    for base, dirs, names in os.walk(folder):
        dirs[:] = [d for d in dirs if d != ".git"]
        for n in names:
            full = os.path.join(base, n)
            files[os.path.relpath(full, folder).replace(os.sep, "/").lower()] = (full, os.path.getsize(full))
    return "sdd:" + os.path.basename(os.path.normpath(folder)), files


def read_disk(path):
    with open(path, "rb") as f:
        return f.read()


def cstring(buf, ofs):
    end = buf.index(b"\0", ofs)
    return buf[ofs:end].decode("latin-1")


def f32(v):
    """Shortest text that reads back as the same float32."""
    return float("%.9g" % v)


def parse_s3o(buf):
    """Piece list in Recoil's LocalModel order. See S3OParser.cpp / s3o.h."""
    if buf[:12] != b"Spring unit\0":
        raise ValueError("not an s3o file")
    version, radius, height, midx, midy, midz, root, _coll, _tex1, _tex2 = struct.unpack_from("<i5f4i", buf, 12)
    pieces = []

    def load(ofs, parent):
        (name, numchildren, children, numverts, vertices, _vtype, _prim, tablesize, _table, _coll,
         x, y, z) = struct.unpack_from("<10i3f", buf, ofs)
        index = len(pieces)
        entry = {"name": cstring(buf, name), "parent": parent, "offset": [f32(x), f32(y), f32(z)],
                 "numVertices": numverts, "numIndices": tablesize}
        # S3DModelPiece::GetEmitPos / GetEmitDir use the first two vertices
        verts = []
        for i in range(min(numverts, 2)):
            vx, vy, vz = struct.unpack_from("<3f", buf, vertices + i * 32)
            verts.append([f32(vx), f32(vy), f32(vz)])
        entry["vertices"] = verts
        # S3DModelPiece::SetMinMaxExtends: the box around the piece's vertices
        # (what its default hit volume and the model's bounding box are made of)
        if numverts > 0:
            mins = [10000.0] * 3
            maxs = [-10000.0] * 3
            for i in range(numverts):
                v = struct.unpack_from("<3f", buf, vertices + i * 32)
                for k in range(3):
                    mins[k] = min(mins[k], v[k])
                    maxs[k] = max(maxs[k], v[k])
            entry["mins"] = [f32(c) for c in mins]
            entry["maxs"] = [f32(c) for c in maxs]
        pieces.append(entry)
        for i in range(numchildren):
            child = struct.unpack_from("<i", buf, children + i * 4)[0]
            load(child, index)

    load(root, -1)
    return {"radius": f32(radius), "height": f32(height), "mid": [f32(midx), f32(midy), f32(midz)], "pieces": pieces}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--sdp", default="", help="package hash (prefix) under packages/; default: found automatically")
    parser.add_argument("--sdd", default=os.environ.get("BARSIM_GAME_SDD") or "", help="a game folder (BAR checkout) to read instead of the rapid pool (default: BARSIM_GAME_SDD)")
    parser.add_argument("--data", default=DATA_DIR, help="engine data folder (maps, packages and pool)")
    parser.add_argument("--out", default=os.environ.get("BARSIM_DATA_OUT") or DATA_OUT)
    parser.add_argument("--map", default="angel_crossing_1.4.sd7",
                        help="map archive under maps/ whose models (trees, rocks) are added; '' for none")
    parser.add_argument("--game", action="append", default=[], help="a game folder (.sdd) whose scripts and models are added")
    args = parser.parse_args()

    if args.sdd:
        name, files = sdd_package(args.sdd)
        read = read_disk
    else:
        name, files = pick_package(args.sdp, args.data)
        read = partial(pool_read, data_dir=args.data)
    game_files = {}                     # lower-case path -> file in a --game folder
    for folder in args.game:
        for root, _dirs, names in os.walk(folder):
            for n in names:
                full = os.path.join(root, n)
                game_files[os.path.relpath(full, folder).replace(os.sep, "/").lower()] = full
    scripts_dir = os.path.join(args.out, "scripts")
    count_cob = 0
    for path, (md5, _size) in sorted(files.items()):
        if path.startswith("scripts/") and path.endswith(".cob"):
            dest = os.path.join(scripts_dir, path[len("scripts/"):])
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            with open(dest, "wb") as f:
                f.write(read(md5))
            count_cob += 1
    for path, full in sorted(game_files.items()):
        if path.startswith("scripts/") and path.endswith(".cob"):
            dest = os.path.join(scripts_dir, path[len("scripts/"):])
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            with open(full, "rb") as src, open(dest, "wb") as f:
                f.write(src.read())
            files[path] = ("", os.path.getsize(full))
            count_cob += 1

    models = {}
    failed = []
    for path, (md5, _size) in sorted(files.items()):
        if path.startswith("objects3d/") and path.endswith(".s3o"):
            try:
                models[path] = parse_s3o(read(md5))
            except (ValueError, struct.error, IndexError) as e:
                failed.append(f"{path}: {e}")
    for path, full in sorted(game_files.items()):
        if path.startswith("objects3d/") and path.endswith(".s3o"):
            try:
                with open(full, "rb") as fh:
                    models[path] = parse_s3o(fh.read())
            except (ValueError, struct.error, IndexError) as e:
                failed.append(f"{path}: {e}")
    # the map's own models (its features: a tree's midpoint is where its hit
    # sphere sits); 7z, read with bsdtar as export_lua_vfs.py does
    map_models = 0
    archive = os.path.join(args.data, "maps", args.map) if args.map else ""
    if archive and os.path.isfile(archive):
        import shutil
        import subprocess
        import tempfile
        listing = subprocess.run(["bsdtar", "-tf", archive], check=True, capture_output=True, text=True,
                                 stdin=subprocess.DEVNULL).stdout.splitlines()
        wanted = [n for n in listing if n.lower().startswith("objects3d/") and n.lower().endswith(".s3o")]
        if wanted:
            tmp = tempfile.mkdtemp(prefix="barsim-map-models")
            subprocess.run(["bsdtar", "-xf", archive, "-C", tmp] + wanted, check=True, stdin=subprocess.DEVNULL)
            for n in sorted(wanted):
                try:
                    with open(os.path.join(tmp, n), "rb") as fh:
                        models.setdefault(n.lower(), parse_s3o(fh.read()))
                    map_models += 1
                except (ValueError, struct.error, IndexError) as e:
                    failed.append(f"{n}: {e}")
            shutil.rmtree(tmp)
    with open(os.path.join(args.out, "model_pieces.json"), "w") as f:
        json.dump({"schema": "barsim.model_pieces.v1", "package": name, "models": models}, f, separators=(",", ":"))

    # which script and model each unit uses, for a quick look; the sim itself
    # reads scriptName / modelName from defs.json
    index = {}
    missing = []
    # BAR's luarules/gadgets/unit_script.lua, gadget:Initialize: every .lua
    # file below scripts/ is known by its full path and by its basename; a
    # unit definition gets the first that exists of scripts/<scriptName>, its
    # basename, and the same two with .cob replaced by .lua. (The engine's
    # scriptName already starts with "scripts/", so the full-path forms never
    # match and are left out here.)
    lua_by_basename = {}
    for path in sorted(files):
        if path.startswith("scripts/") and path.endswith(".lua"):
            lua_by_basename[os.path.basename(path)] = path
    try:
        defs = json.load(open(os.path.join(args.out, "defs.json")))
        for ud in defs.get("unitDefs", []):
            script = (ud.get("scriptName") or "").lower()
            model = ("objects3d/" + (ud.get("modelName") or "")).lower()
            index[ud["name"]] = {"script": script, "model": model}
            basename = os.path.basename(script)
            as_lua = basename[:-4] + ".lua" if basename.endswith(".cob") else basename
            lua = lua_by_basename.get(basename) or lua_by_basename.get(as_lua)
            if lua:
                index[ud["name"]]["luaScript"] = lua
                if script.endswith(".cob"):
                    index[ud["name"]]["luaShadowsCob"] = True
            if script.endswith(".cob") and script not in files:
                missing.append(script)
            if ud.get("modelName") and model not in models:
                missing.append(model)
    except (OSError, ValueError):
        pass
    with open(os.path.join(args.out, "scripts_index.json"), "w") as f:
        json.dump({"schema": "barsim.scripts_index.v1", "package": name, "units": index}, f, separators=(",", ":"))

    print(f"package: {name}")
    print(f"cob scripts: {count_cob} -> {os.path.relpath(scripts_dir, ROOT)}")
    print(f"models: {len(models)} ({sum(len(m['pieces']) for m in models.values())} pieces) -> "
          f"{os.path.relpath(os.path.join(args.out, 'model_pieces.json'), ROOT)}")
    with_script = sum(1 for v in index.values() if v["script"].endswith(".cob"))
    print(f"unit defs: {len(index)} ({with_script} with a COB script in defs.json)")
    shadowed = sorted(k for k, v in index.items() if v.get("luaShadowsCob"))
    print(f"lua scripts: {sum(1 for v in index.values() if 'luaScript' in v)} unit defs run one in BAR; "
          f"{len(shadowed)} of them name a .cob file: {', '.join(shadowed) or '-'}")
    if failed:
        print(f"models that could not be parsed: {len(failed)}; first: {failed[0]}")
    if missing:
        print(f"referenced by unit defs but not in the package: {len(missing)}; first: {missing[0]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
