#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""Oracle runs for the native Lua host (sim/lua), through run_oracle.py's
session set-up and engine lock (one engine at a time).

  run_lua_oracle.py defs       Lua-visible UnitDefs / FeatureDefs / WeaponDefs
                               and constant tables -> sim/data.nosync/lua/
  run_lua_oracle.py numerics   evaluates sim/lua/oracle/lua_numerics_snippets.py's
                               expressions in Recoil's own Lua VM
                               -> sim/tests/lua_numerics_command_engine.tsv
"""
import argparse
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, "sim/oracle"))
sys.path.insert(0, HERE)
import run_oracle  # noqa: E402

WIDGET = os.path.join(HERE, "barsim_lua_oracle.lua")


def session_for(mode):
    # the main oracle widget removes itself for a mode it does not know
    session = run_oracle.prepare_session("luahost", settings=(f"BarSimLuaOracleMode = {mode}",))
    # (a sandboxed game: in the session's mutator archive, as run_oracle.py does its widget)
    widgets = os.path.join(session, "games/barsim_oracle.sdd/LuaUI/Widgets") if run_oracle.SANDBOXED else os.path.join(session, "LuaUI/Widgets")
    shutil.copyfile(WIDGET, os.path.join(widgets, "barsim_lua_oracle.lua"))
    config_path = os.path.join(session, "LuaUI/Config/BYAR.lua")
    config = open(config_path, encoding="utf-8").read()
    config, count = re.subn(r"order\s*=\s*\{", 'order = {\n\t\t["BarSim Lua Oracle"] = 1,', config, count=1)
    if count != 1:
        raise SystemExit("could not patch the widget order table")
    with open(config_path, "w", encoding="utf-8") as f:
        f.write(config)
    return session


def cmd_defs(args):
    session = session_for("luadefs")
    out = run_oracle.run_engine(session, args.timeout)
    dest = os.path.join(run_oracle.DATA_OUT, "lua")
    os.makedirs(dest, exist_ok=True)
    for name in ("lua_unitdefs.json", "lua_featuredefs.json", "lua_weapondefs.json", "lua_constants.json"):
        shutil.copyfile(os.path.join(out, name), os.path.join(dest, name))
        print(f"{name}: {os.path.getsize(os.path.join(dest, name))} bytes")
    print("run: " + os.path.relpath(session, ROOT))
    return 0


def cmd_numerics(args):
    import lua_numerics_snippets
    snippets = lua_numerics_snippets.snippets()
    session = session_for("luaeval")
    with open(os.path.join(session, "barsim_lua_snippets.lua"), "w", encoding="utf-8") as f:
        f.write("return {\n" + "".join("\t[==[%s]==],\n" % s for s in snippets) + "}\n")
    out = run_oracle.run_engine(session, args.timeout)
    dest = os.path.join(ROOT, "sim/tests/lua_numerics_command_engine.tsv")
    shutil.copyfile(os.path.join(out, "lua_numerics.tsv"), dest)
    lines = open(dest, encoding="latin-1").read().splitlines()
    errors = sum(1 for line in lines if line.startswith("E\t"))
    print(f"{len(lines)} results ({errors} errors) -> {os.path.relpath(dest, ROOT)}")
    print("run: " + os.path.relpath(session, ROOT))
    return 0 if len(lines) == len(snippets) else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    for name in ("defs", "numerics"):
        p = sub.add_parser(name)
        p.add_argument("--timeout", type=int, default=300)
    args = parser.parse_args()
    return cmd_defs(args) if args.command == "defs" else cmd_numerics(args)


if __name__ == "__main__":
    sys.exit(main())
