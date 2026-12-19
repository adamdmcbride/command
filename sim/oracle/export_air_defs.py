#!/usr/bin/env python3
"""Adds an "air" object and "collidable" to every flying unit definition in
sim/data.nosync/defs.json, and the air mod rules to its "modRules".

No engine run: the air fields are read from sim/data.nosync/lua/lua_unitdefs.json
(UnitDefs as Recoil's Lua sees them; sim/lua/oracle/run_lua_oracle.py defs);
"blocking", which UnitDefs do not show, from BAR's unit files (the engine's
default is true); the mod rules from the modrules.lua text in defs.json.
Running it twice changes nothing more.

  export_air_defs.py [--data sim/data.nosync]
"""
import argparse
import collections
import glob
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FIELDS = ("canSubmerge", "collide", "hoverAttack", "airStrafe", "bankingAllowed", "useSmoothMesh", "canLoopbackAttack",
          "factoryHeadingTakeoff", "wantedHeight", "verticalSpeed", "dlHoverFactor", "wingDrag", "wingAngle", "frontToSpeed",
          "speedToFront", "myGravity", "crashDrag", "maxBank", "maxPitch", "turnRadius", "maxAileron", "maxElevator",
          "maxRudder", "transportCapacity", "transportSize", "transportMass", "loadingRadius", "transportUnloadMethod",
          "isFirePlatform", "holdSteady", "releaseHeld", "fallSpeed")
# the transport members of a ground or sea transport (its "transport" object)
TRANSPORT = ("transportCapacity", "transportSize", "transportMass", "loadingRadius", "transportUnloadMethod",
             "isFirePlatform", "releaseHeld", "fallSpeed")
# what decides whether a unit may be carried; of every definition
CARRIED = ("cantBeTransported", "transportByEnemy")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--data", default=os.path.join(ROOT, "sim/data.nosync"))
    args = parser.parse_args()
    lua = {u["name"]: u for u in json.load(open(os.path.join(args.data, "lua/lua_unitdefs.json")))}
    path = os.path.join(args.data, "defs.json")
    defs = json.load(open(path))
    raw = {}
    # BAR's unit files: the game's own (vfs/game/units, as exported for the sim), else the
    # code graph's copy of the BAR source
    for pattern in (os.path.join(args.data, "vfs/game/units/**/*.lua"), os.path.join(ROOT, ".graphify/sources/bar/*/units/**/*.lua")):
        for f in glob.glob(pattern, recursive=True):
            raw.setdefault(os.path.basename(f)[:-4].lower(), open(f).read())
    kinds = collections.Counter()
    for entry in defs["unitDefs"]:
        if entry["name"] in lua:
            entry.update({k: lua[entry["name"]][k] for k in CARRIED})
            # lane M (R-0277): written only where it is not the engine's
            # default, so BAR's definitions stay as they were
            ud = lua[entry["name"]]
            if ud.get("unitFallSpeed", 0) != 0:
                entry["unitFallSpeed"] = ud["unitFallSpeed"]
            if not entry.get("canFly") and ud.get("transportCapacity", 0) > 0:
                # a ground or sea transport (no BAR unit is one)
                entry["transport"] = {k: ud[k] for k in TRANSPORT}
                text = raw.get(entry["name"]) or ""
                for key, default in (("unloadSpread", 5.0), ("minTransportSize", 0), ("minTransportMass", 0.0)):
                    m = re.search(r"^\s*%s\s*=\s*([\d.]+)" % key, text, re.M | re.I)
                    entry["transport"][key] = float(m.group(1)) if m else default
        if not entry.get("canFly"):
            continue
        ud = lua[entry["name"]]
        entry["air"] = {k: ud[k] for k in FIELDS}
        text = raw.get(entry["name"])
        if text is None:
            # a copy of another file's unit (BAR's legcombabyunits.lua:
            # unitsTable['name'] = VFS.Include('....lua').other)
            for whole in raw.values():
                m = re.search(r"\['%s'\]\s*=\s*VFS\.Include\('([^']+)\.lua'\)" % re.escape(entry["name"]), whole)
                if m:
                    text = raw.get(os.path.basename(m.group(1)).lower())
                    break
        if text is None:
            # a unit of a game folder over BAR (export_variant.py --game: tools/assetport/
            # faction_units.py) starts from its counterpart's file and names it
            counterpart = str((ud.get("customParams") or {}).get("counterpart", "")).lower()
            text = raw.get(counterpart)
        if text is None:
            raise SystemExit(f"{entry['name']}: no unit file")
        # UnitDefs does not show unloadSpread (default 5) and the minimums (0)
        for key, default in (("unloadSpread", 5.0), ("minTransportSize", 0), ("minTransportMass", 0.0)):
            m = re.search(r"^\t\t%s\s*=\s*([\d.]+)" % key, text, re.M | re.I)
            if ud["transportCapacity"] > 0:
                entry["air"][key] = float(m.group(1)) if m else default
        m = re.search(r"^\t\tblocking\s*=\s*(\w+)", text, re.M)
        entry["collidable"] = (m is None) or m.group(1) == "true"
        hover = ud["isBuilder"] or ud["transportCapacity"] > 0 or ud["hoverAttack"]
        if hover != ud["isHoveringAirUnit"]:
            raise SystemExit(f"{entry['name']}: hover class disagrees with UnitDefs")
        kinds["hover builder" if hover and ud["isBuilder"] else "hover transport" if hover and ud["isTransport"] else
              "hover other" if hover else "strafe fighter" if ud["isFighterAirUnit"] else
              "strafe bomber" if ud["isBomberAirUnit"] else "strafe unarmed"] += 1
    source = defs.get("modrules", {}).get("source", "")
    rules = {"allowAirPlanesToLeaveMap": True, "allowAircraftToHitGround": True, "enableSmoothMesh": True}
    for key in rules:
        m = re.search(r"\b%s\s*=\s*(true|false)" % key, source)
        if m:
            rules[key] = m.group(1) == "true"
    rules["smoothMeshResDivider"], rules["smoothMeshSmoothRadius"] = 2, 40   # the engine's defaults; BAR sets neither
    for key in ("smoothMeshResDivider", "smoothMeshSmoothRadius"):
        m = re.search(r"^\s*%s\s*=\s*(\d+)" % key, source, re.M)
        if m:
            rules[key] = int(m.group(1))
    defs["modRules"].update(rules)
    tmp = path + ".air.tmp"
    with open(tmp, "w") as f:
        json.dump(defs, f, separators=(",", ":"))
    os.replace(tmp, path)
    print(f"{sum(kinds.values())} flying definitions: {dict(sorted(kinds.items()))}; mod rules {rules}")


if __name__ == "__main__":
    main()
