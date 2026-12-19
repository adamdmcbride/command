#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""Exports BAR's definitions under mod options, beside the shared ones.

  export_variant.py legion experimentallegionfaction=1
  export_variant.py legion_expansion --game DIR/legion_expansion.sdd

A game folder that depends on BAR (--game, such as a faction of Command's own made by
tools/assetport/faction_units.py) is played instead of BAR itself: it is copied into
each run, the start script names it, and its scripts and models are exported too.

Definition ids depend on which definitions exist, so a mod option that adds
units (the Legion faction) gives every definition another id. Nothing under
sim/data.nosync/ that exists is touched: everything goes to
sim/data.nosync/variants/<name>/ (never in Git), in the same layout:

  defs.json feature_defs.json combat_defs.json   run_oracle.py export
  lua/                                           run_lua_oracle.py defs
  sensor_defs.json                               export_sensor_defs.py
  scripts/ scripts_index.json model_pieces.json  export_scripts.py
  vfs                                            a link to the shared one
  variant.json                                   the mod options

A scenario with "variant": "<name>" is recorded with those mod options and
replayed on these definitions (run_oracle.py trace). Recoil is run twice,
through run_oracle.py's session and lock.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "lua/oracle"))
import run_lua_oracle  # noqa: E402
import safe_output  # noqa: E402
import run_oracle  # noqa: E402


def start_script(session, options, game=""):
    text = open(run_oracle.STARTSCRIPT, encoding="utf-8").read()
    if game:
        text, count = re.subn(r"(?im)^(\s*gametype\s*=)[^;]*;", lambda m: m.group(1) + run_oracle.game_name(game) + ";", text, count=1)
        if count != 1:
            raise SystemExit("the start script has no gametype")
    lines = "".join(f"\t\t{key}={value};\n" for key, value in options.items())
    text, count = re.subn(r"(?i)(\[modoptions\]\s*\{\n)", lambda m: m.group(1) + lines, text, count=1)
    if count != 1:
        raise SystemExit("the start script has no [modoptions] section")
    path = os.path.join(session, "startscript.txt")
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
    return path


def game_overlay(shared, folder, out):
    """The game files as Recoil sees them with `folder` over BAR's (its dependent
    archive): `out` links every entry of BAR's (`shared`) the folder does not have, and
    holds the folder's own files (copied) where it has them; a folder both have is made
    again one level down. Names are matched without letter case, as Recoil's VFS does.
    A match on the variant reads its game files here (native_match_setup_v1.gd)."""
    safe_output.clear(out)                     # (a link alone; never through one: VFS-WIPE)
    os.makedirs(out)
    own = {n.lower(): n for n in os.listdir(folder)} if os.path.isdir(folder) else {}
    for name in sorted(os.listdir(shared)):
        mine = own.pop(name.lower(), None)
        source = os.path.join(shared, name)
        if mine is None:
            os.symlink(os.path.relpath(source, out), os.path.join(out, name))     # (relative: the data folder can move)
        elif os.path.isdir(source) and os.path.isdir(os.path.join(folder, mine)):
            game_overlay(source, os.path.join(folder, mine), os.path.join(out, name))
        else:
            shutil.copyfile(os.path.join(folder, mine), os.path.join(out, name))
    for name in sorted(own.values()):
        path = os.path.join(folder, name)
        (shutil.copytree if os.path.isdir(path) else shutil.copyfile)(path, os.path.join(out, name))


def overlay_index(shared, folder, out):
    """The overlay's .vfs_index (export_lua_vfs.py: every path of the archive with its
    size, which is what the simulation's VFS knows of): BAR's paths with the folder's
    own over them, lower case."""
    sizes = {}
    with open(os.path.join(shared, ".vfs_index"), encoding="utf-8") as fh:
        for line in fh:
            size, _tab, path = line.rstrip("\n").partition("\t")
            if path:
                sizes[path.lower()] = size
    for root, _dirs, names in os.walk(folder):
        for name in names:
            full = os.path.join(root, name)
            sizes[os.path.relpath(full, folder).replace(os.sep, "/").lower()] = str(os.path.getsize(full))
    index = os.path.join(out, ".vfs_index")
    if os.path.lexists(index):
        os.unlink(index)
    with open(index, "w", encoding="utf-8") as fh:
        fh.writelines(f"{size}\t{path}\n" for path, size in sorted(sizes.items()))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("name")
    parser.add_argument("options", nargs="*", help="mod options, key=value")
    parser.add_argument("--game", default="", help="a game folder (.sdd) depending on BAR to play instead of BAR")
    parser.add_argument("--private", action="store_true", help='for private use only: variant.json says "use": "private" and no package takes it')
    parser.add_argument("--no-engine", action="store_true", help="only the steps after the two Recoil runs")
    parser.add_argument("--timeout", type=int, default=600)
    args = parser.parse_args()
    options = dict(o.split("=", 1) for o in args.options)
    if not options and not args.game:
        parser.error("give mod options, a --game, or both")
    if args.game:
        run_oracle.GAMES.append(os.path.abspath(args.game))
    dest = os.path.join(run_oracle.DATA_OUT, "variants", args.name)
    os.makedirs(os.path.join(dest, "lua"), exist_ok=True)

    if not args.no_engine:
        session = run_oracle.prepare_session("export")
        out = run_oracle.run_engine(session, args.timeout, start_script(session, options, args.game))
        for name in ("defs.json", "feature_defs.json", "combat_defs.json"):
            shutil.copyfile(os.path.join(out, name), os.path.join(dest, name))
        session = run_lua_oracle.session_for("luadefs")
        out = run_oracle.run_engine(session, args.timeout, start_script(session, options, args.game))
        for name in ("lua_unitdefs.json", "lua_featuredefs.json", "lua_weapondefs.json", "lua_constants.json"):
            shutil.copyfile(os.path.join(out, name), os.path.join(dest, "lua", name))

    link = os.path.join(dest, "vfs")
    if not os.path.lexists(link):
        os.symlink("../../vfs", link)
    if args.game:
        shared = os.path.join(run_oracle.DATA_OUT, "vfs", "game")
        game_overlay(shared, os.path.abspath(args.game), os.path.join(dest, "game"))
        overlay_index(shared, os.path.abspath(args.game), os.path.join(dest, "game"))
    for tool, where in (("export_air_defs.py", "--data"), ("export_sensor_defs.py", "--data"), ("export_scripts.py", "--out")):
        extra = ["--game", os.path.abspath(args.game)] if args.game and tool == "export_scripts.py" else []
        subprocess.run([sys.executable, os.path.join(HERE, tool), where, dest] + extra, check=True)
    with open(os.path.join(dest, "variant.json"), "w") as f:
        json.dump({"schema": "barsim.variant.v1", "name": args.name, "modOptions": options,
                   **({"game": run_oracle.game_name(args.game)} if args.game else {}),
                   **({"use": "private"} if args.private else {})}, f, indent=1)

    shared = {u["name"]: u for u in json.load(open(os.path.join(run_oracle.DATA_OUT, "defs.json")))["unitDefs"]}
    defs = {u["name"]: u for u in json.load(open(os.path.join(dest, "defs.json")))["unitDefs"]}
    added = sorted(set(defs) - set(shared))
    changed = [n for n in shared if n in defs and {k: v for k, v in defs[n].items() if k not in ("id", "buildOptions")} !=
               {k: v for k, v in shared[n].items() if k not in ("id", "buildOptions")}]
    print(f"variant {args.name}: {len(defs)} unit definitions ({len(added)} more than the shared {len(shared)}, {len(set(shared) - set(defs))} fewer, "
          f"{len(changed)} with other values) -> {os.path.relpath(dest, run_oracle.ROOT)}")
    print("BARSIM_VARIANT_EXPORT_OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
