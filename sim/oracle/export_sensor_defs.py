#!/usr/bin/env python3
"""Writes sim/data.nosync/sensor_defs.json: what each unit definition says
about sensing and cloaking, as Recoil resolved it.

No engine run: the values are read from sim/data.nosync/lua/lua_unitdefs.json
(UnitDefs as Recoil's Lua sees them; sim/lua/oracle/run_lua_oracle.py defs),
and the mod rules from the modrules.lua text kept in combat_defs.json. The
native sim reads the file with Sim::LoadSensorDefsJsonText; the runner takes
its path from the scenario's "sensorDefs" key.

  export_sensor_defs.py [--data sim/data.nosync]
"""
import argparse
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

FIELDS = [
    # (name in the file, UnitDefs field)
    ("losRadius", "losRadius"), ("airLosRadius", "airLosRadius"), ("radarRadius", "radarRadius"),
    ("sonarRadius", "sonarRadius"), ("jammerRadius", "jammerRadius"), ("sonarJamRadius", "sonarJamRadius"),
    ("seismicRadius", "seismicRadius"), ("seismicSignature", "seismicSignature"), ("losHeight", "losHeight"),
    ("radarHeight", "radarEmitHeight"), ("stealth", "stealth"), ("sonarStealth", "sonarStealth"),
    ("targfac", "targfac"), ("leavesGhost", "leavesGhost"), ("canCloak", "canCloak"),
    ("startCloaked", "startCloaked"), ("decloakSpherical", "decloakSpherical"), ("decloakOnFire", "decloakOnFire"),
    ("decloakDistance", "decloakDistance"), ("cloakCost", "cloakCost"), ("cloakCostMoving", "cloakCostMoving"),
]


def mod_rules(data):
    """The "sensors" block of modrules.lua; the engine's defaults where the game says nothing."""
    rules = {"losMipLevel": 1, "airMipLevel": 1, "radarMipLevel": 2, "requireSonarUnderWater": True,
             "alwaysVisibleOverridesCloaked": False, "decloakRequiresLineOfSight": False, "separateJammers": True}
    path = os.path.join(data, "combat_defs.json")
    if not os.path.exists(path):
        return rules
    text = json.load(open(path)).get("modrulesSource", "")
    block = re.search(r"sensors\s*=\s*\{(.*?)\n\t\},", text, re.S)
    if not block:
        return rules
    for key in rules:
        m = re.search(r"\b%s\s*=\s*(true|false|\d+)" % key, block.group(1))
        if m:
            rules[key] = {"true": True, "false": False}.get(m.group(1), None)
            if rules[key] is None:
                rules[key] = int(m.group(1))
    return rules


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--data", default=os.environ.get("BARSIM_DATA_OUT") or os.path.join(ROOT, "sim/data.nosync"))
    args = parser.parse_args()
    src = os.path.join(args.data, "lua/lua_unitdefs.json")
    if not os.path.exists(src):
        raise SystemExit(f"missing {src} (run sim/lua/oracle/run_lua_oracle.py defs)")
    units = []
    for ud in json.load(open(src)):
        entry = {"id": ud["id"], "name": ud["name"]}
        for name, field in FIELDS:
            if field not in ud:
                raise SystemExit(f"{ud['name']}: no field {field}")
            entry[name] = ud[field]
        units.append(entry)
    out = {"schema": "barsim.sensordefs.v1", "source": "lua_unitdefs.json", "modRules": mod_rules(args.data), "units": units}
    dest = os.path.join(args.data, "sensor_defs.json")
    with open(dest, "w") as f:
        json.dump(out, f, indent=0)
    n = lambda key: sum(1 for u in units if u[key])
    print(f"{len(units)} unit defs -> {os.path.relpath(dest, ROOT)}: {n('radarRadius')} radars, {n('sonarRadius')} sonars, "
          f"{n('jammerRadius')} jammers, {n('seismicRadius')} seismic detectors, {n('stealth')} stealth, {n('canCloak')} cloakable, "
          f"{n('targfac')} targeting facilities; mod rules {out['modRules']}")


if __name__ == "__main__":
    main()
