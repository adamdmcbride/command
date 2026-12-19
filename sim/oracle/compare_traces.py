#!/usr/bin/env python3
"""Compares a native simulation trace with a Recoil oracle trace.

  compare_traces.py <native.jsonl> <oracle.jsonl> [--shift N] [--threshold 8] [--json]
                    [--require-rng | --require-rng-from FRAME]

Both files use schema barsim.trace.v1 (one JSON object per line: a header,
then {"f": frame, "u": [[id, defId, team, x, y, z, vx, vy, vz, heading,
health, buildProgress], ...]}). A frame on which features changed also has
"fe": [[id, "gone"], [id, "state", blocking, collidable], [id, "new", def, x,
y, z, blocking, collidable]]; the oracle header lists the features at frame 0.
A frame on which a unit's route changed has "up": [[unit, [[x, y, z], ...]],
...] (the waypoints of the path it follows; empty = no path). Route changes
are paired up per unit in order and reported: frame in both runs, number of
waypoints, largest waypoint difference.

The two do not share a clock: an order issued from a widget reaches Recoil's
simulation a frame or more later, and the widget samples state at the start of
a frame. So the traces are aligned first. Without --shift, each unit is
aligned on the first frame it moves, and the shift most units agree on is
used for all. A positive shift means the oracle is that many frames behind.

Economy traces also carry, per frame, "t" (team rows: [team, then for metal
and for energy: current, storage, pull, income, expense, share level, sent,
received, excess]), "ue" (unit rows: [unit, activated, metalMake, metalUse,
energyMake, energyUse, metalExtract, metalStorage, energyStorage]) and "w"
(wind strength). They are compared value by value on the aligned frames: the
largest difference per field and the first frame on which anything differs.
The per-unit make/use numbers cover a unit's last two slow updates, which the
native run has not seen at its start, so they are compared from native frame
45 on. Values are compared as the 32-bit floats they are in both engines (the
two traces print them with different numbers of digits; Recoil's Lua prints
nine decimals at most, so for values below 1 a difference of up to 5e-10 is the
printing and counts as none). A trace without unit motion is aligned with shift 1: the oracle widget
reads frame N's state at the start of frame N+1.

Construction traces carry "uc" (units created on a frame: [id, defId, team,
x, y, z, facing]), "ud" (ids removed), "nb" (a row per unit created during the
run: [creation order, id, health, buildProgress * 2^20, beingBuilt, x, y, z]), "bs"
(builders: [unit, id of the unit being built or -1, current order id, queued
orders]), "fr" (features being reclaimed: [id, reclaimLeft * 2^20, metal, energy])
and "hm" (corner heights of watched rectangles, on change). Creations and
removals are paired in order and compared by frame, id, definition, team,
position and facing; the rows are compared value by value like the economy
rows; heights frame by frame (largest difference, first differing frame, and
the difference on the last frame).

Factory traces carry, besides the construction rows: "u" and "up" rows for
every created unit with a move class under the index 1000 + creation order
(so those units are compared like scenario units: position, heading, speed,
rest frame, routes), "fs" (factories: [unit, id of the unit it builds or -1,
repeat, number of rally orders, [queued order ids]]), "po" (created mobile
units: [unit, queued orders, current order id]) and "fo" (the orders a unit
holds when it leaves its factory: [unit, [[order id, options, params...],
...]]). Factory rows are compared whole (equal or not); the orders given are
paired in order and compared by frame, unit, order ids and positions.

Traces of a match start ("matchStart" in the native scenario) carry in their
header "featureSettle": [[feature id, frames on which its height changed,
height when created, height at rest], ...]; the two are compared per feature.

This tool reports; it does not judge. Exit code is 0 whenever it ran.
"""
import argparse
import json
import math
import os
import struct
import sys
from collections import Counter

MOVE_EPS = 1e-3
# Frames from this one on are left out of every comparison: the native run
# created a unit it does not simulate there (an "unsupported" entry in its
# trace: an aircraft), and what follows cannot match Recoil. None = no limit.
FRAME_LIMIT = None


def beyond_limit(obj):
    return FRAME_LIMIT is not None and obj.get("f", -1) >= FRAME_LIMIT


def first_unsupported(native_path, oracle_path):
    """(native frame, description) of the first unit the native sim does not
    simulate: an "unsupported" row of the native trace, or the first unit
    Recoil creates whose definition the native header lists in
    "unsupportedDefs" (a native factory never starts such a unit). None when
    there is none."""
    found = None
    unsupported_defs = set()
    with open(native_path) as f:
        for line in f:
            if '"unsupportedDefs"' in line and '"f"' not in line[:8]:
                unsupported_defs = set(json.loads(line).get("unsupportedDefs", []))
            if '"unsupported"' not in line:
                continue
            obj = json.loads(line)
            if obj.get("unsupported"):
                found = (obj["f"], ", ".join(str(u[1]) for u in obj["unsupported"]))
                break
    if unsupported_defs:
        with open(oracle_path) as f:
            for line in f:
                if '"uc"' not in line:
                    continue
                obj = json.loads(line)
                hits = [ev for ev in obj.get("uc", []) if ev[1] in unsupported_defs]
                if hits:
                    # (the oracle's row is one frame after the frame of creation)
                    frame = max(0, obj["f"] - 1)
                    if found is None or frame < found[0]:
                        found = (frame, ", ".join(f"unit {ev[0]} of definition {ev[1]}" for ev in hits) + " (created in Recoil)")
                    break
    return found
PRINT_EPS = 5.0e-10           # half of the ninth decimal, see compare_rows
HEIGHT_SNAPSHOT_WINDOW = 30   # frames back a height state of the oracle is looked for in the native run


def load(path):
    header = None
    frames = {}
    events = {}
    routes = {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            obj = json.loads(line)
            if "f" not in obj:
                header = obj
                continue
            if beyond_limit(obj):
                continue
            frames[obj["f"]] = {row[0]: row for row in obj["u"]}
            if obj.get("fe"):
                events[obj["f"]] = events.get(obj["f"], []) + obj["fe"]
            # "fes" (native traces): what the gadgets' GameFrame at the start
            # of this frame did to features; the oracle widget saw it with
            # the frame before
            if obj.get("fes"):
                events[obj["f"] - 1] = events.get(obj["f"] - 1, []) + obj["fes"]
            for unit, points in obj.get("up", []):
                routes.setdefault(unit, []).append((obj["f"], points))
    return header or {}, frames, events, routes


TEAM_FIELDS = ["metal", "metalStorage", "metalPull", "metalIncome", "metalExpense", "metalShare", "metalSent",
               "metalReceived", "metalExcess", "energy", "energyStorage", "energyPull", "energyIncome",
               "energyExpense", "energyShare", "energySent", "energyReceived", "energyExcess"]
UNIT_ECO_FIELDS = ["activated", "metalMake", "metalUse", "energyMake", "energyUse", "metalExtract",
                   "metalStorage", "energyStorage"]
UNIT_ECO_WARMUP = 45          # native frames before a unit's make/use display values are comparable
UNIT_ECO_WARMUP_FIELDS = {"metalMake", "metalUse", "energyMake", "energyUse"}


def f32(value):
    """The 32-bit float nearest to a printed value."""
    return struct.unpack("<f", struct.pack("<f", value))[0]


def load_economy(path):
    """Per frame: {team: row}, {unit: row}, wind strength (rows without their leading id)."""
    teams, units, wind = {}, {}, {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            obj = json.loads(line)
            if "f" not in obj:
                continue
            if beyond_limit(obj):
                continue
            if "t" in obj:
                teams[obj["f"]] = {row[0]: row[1:] for row in obj["t"]}
            if "ue" in obj:
                units[obj["f"]] = {row[0]: row[1:] for row in obj["ue"]}
            if "w" in obj:
                wind[obj["f"]] = obj["w"]
    return teams, units, wind


NANOFRAME_FIELDS = ["id", "health", "buildProgress*2^20", "beingBuilt", "x", "y", "z"]
BUILDER_FIELDS = ["building", "order", "queued"]
RECLAIM_FIELDS = ["reclaimLeft*2^20", "metal", "energy"]
PRODUCED_FIELDS = ["queued", "order"]


def load_construction(path):
    """Creation and removal events in order, per-frame rows, and the watched
    heights as they stand on every frame."""
    created, removed = [], []
    team_died, game_over = [], []
    nano, builders, reclaim, heights = {}, {}, {}, {}
    factories, produced, given = {}, {}, []
    queues = {}
    current = {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            obj = json.loads(line)
            if "f" not in obj:
                continue
            if beyond_limit(obj):
                continue
            frame = obj["f"]
            for ev in obj.get("uc", []):
                created.append((frame, ev))
            # ("ud0", "td0", "go0": the native run's events from a gadget's
            # GameFrame, which the oracle's widget sees a row earlier)
            for uid in obj.get("ud0", []):
                removed.append((frame - 1, uid))
            for uid in obj.get("ud", []):
                removed.append((frame, uid))
            for team in obj.get("td0", []):
                team_died.append((frame - 1, team))
            for team in obj.get("td", []):
                team_died.append((frame, team))
            if "go0" in obj:
                game_over.append((frame - 1, list(obj["go0"])))
            if "go" in obj:
                game_over.append((frame, list(obj["go"])))
            if "nb" in obj:
                nano[frame] = {row[0]: row[1:] for row in obj["nb"]}
            if "bs" in obj:
                builders[frame] = {row[0]: row[1:] for row in obj["bs"]}
            if "nb" in obj:
                reclaim[frame] = {row[0]: row[1:] for row in obj.get("fr", [])}
            for watch, values in obj.get("hm", []):
                current[watch] = values
            if current:
                heights[frame] = dict(current)
            if "fs" in obj:
                factories[frame] = {row[0]: row[1:] for row in obj["fs"]}
            if "po" in obj:
                produced[frame] = {row[0]: row[1:] for row in obj["po"]}
            for ev in obj.get("fo", []):
                given.append((frame, ev))
            if "cq" in obj:
                # [move state, repeat, [order ids], [front order parameters]];
                # the parameters are positions or ids: rounded to 0.05
                # (a move state of -1: the widget could not read the unit's states,
                # which it can only for its own side)
                queues[frame] = {row[0]: [row[1], row[2], row[3], [round(v * 20) / 20 for v in row[4]]] for row in obj["cq"] if row[1] != -1}
    return {"created": created, "removed": removed, "nano": nano, "builders": builders, "reclaim": reclaim, "heights": heights,
            "factories": factories, "produced": produced, "given": given, "queues": queues,
            "team_died": team_died, "game_over": game_over}


def compare_whole_rows(native, oracle, shift):
    """Compares {frame: {key: row}} where a row is equal or not as a whole
    (factory rows: they hold a list)."""
    out = {}
    keys = sorted(set().union(*[set(v) for v in native.values()]) | set().union(*[set(v) for v in oracle.values()])) if native and oracle else []
    for key in keys:
        compared = differing = 0
        first_diff = only_native = only_oracle = None
        example = None
        for f in sorted(native):
            if (f + shift) not in oracle:
                continue
            n = native[f].get(key)
            o = oracle[f + shift].get(key)
            if n is None and o is None:
                continue
            if n is None or o is None:
                if n is None and only_oracle is None:
                    only_oracle = f
                if o is None and only_native is None:
                    only_native = f
                continue
            compared += 1
            if n != o:
                differing += 1
                if first_diff is None:
                    first_diff, example = f, {"native": n, "oracle": o}
        out[key] = {"frames_compared": compared, "frames_differing": differing, "first_differing_frame": first_diff,
                    "only_in_native_from": only_native, "only_in_oracle_from": only_oracle, "worst": {}, "first_difference": example}
    return out


def compare_given(native, oracle, shift):
    """The orders units left their factories with, paired in order."""
    rows = []
    for i in range(max(len(native), len(oracle))):
        n = native[i] if i < len(native) else None
        o = oracle[i] if i < len(oracle) else None
        row = {"index": i, "frame_native": n[0] if n else None, "frame_oracle": (o[0] - shift) if o else None,
               "unit_native": n[1][0] if n else None, "unit_oracle": o[1][0] if o else None,
               "orders_native": [c[0] for c in n[1][1]] if n else None, "orders_oracle": [c[0] for c in o[1][1]] if o else None,
               "max_param_diff": None}
        if n and o and row["orders_native"] == row["orders_oracle"]:
            diffs = [abs(f32(a) - f32(b)) for cn, co in zip(n[1][1], o[1][1]) if len(cn) == len(co) for a, b in zip(cn[2:], co[2:])]
            row["max_param_diff"] = max(diffs, default=0.0)
            row["options_same"] = all(cn[1] == co[1] for cn, co in zip(n[1][1], o[1][1]))
        row["same"] = bool(n and o and row["frame_native"] == row["frame_oracle"] and row["unit_native"] == row["unit_oracle"]
                           and row["max_param_diff"] is not None and row["max_param_diff"] <= 1e-3)
        rows.append(row)
    return rows


def compare_events(native, oracle, shift, is_creation):
    rows = []
    for i in range(max(len(native), len(oracle))):
        n = native[i] if i < len(native) else None
        o = oracle[i] if i < len(oracle) else None
        row = {"index": i, "frame_native": n[0] if n else None, "frame_oracle": (o[0] - shift) if o else None}
        if is_creation:
            row.update({"id_native": n[1][0] if n else None, "id_oracle": o[1][0] if o else None,
                        "def_native": n[1][1] if n else None, "def_oracle": o[1][1] if o else None})
            if n and o:
                row["same"] = (row["frame_native"] == row["frame_oracle"] and n[1][0] == o[1][0] and n[1][1] == o[1][1]
                               and n[1][2] == o[1][2] and n[1][6] == o[1][6])
                row["pos_diff"] = math.dist(n[1][3:6], o[1][3:6])
            else:
                row["same"], row["pos_diff"] = False, None
        else:
            row.update({"id_native": n[1] if n else None, "id_oracle": o[1] if o else None})
            row["same"] = bool(n and o and row["frame_native"] == row["frame_oracle"] and n[1] == o[1])
        rows.append(row)
    return rows


def compare_heights(native, oracle, shift):
    out = {}
    watches = sorted(set().union(*[set(v) for v in native.values()]) & set().union(*[set(v) for v in oracle.values()])) if native and oracle else []
    for watch in watches:
        worst, worst_frame, first_diff, compared, last = 0.0, None, None, 0, None
        for f in sorted(native):
            n = native[f].get(watch)
            o = oracle.get(f + shift, {}).get(watch)
            if n is None or o is None or len(n) != len(o):
                continue
            compared += 1
            d = max(abs(f32(a) - f32(b)) for a, b in zip(n, o))
            last = d
            if d > 0.0 and first_diff is None:
                first_diff = f
            if d > worst:
                worst, worst_frame = d, f
        changed_native = len({tuple(native[f][watch]) for f in native if watch in native[f]})
        changed_oracle = len({tuple(oracle[f][watch]) for f in oracle if watch in oracle[f]})
        # The oracle is a widget and reads the engine's unsynced copy of the
        # heightmap, which is refreshed from the simulation's only when the
        # engine recalculates an area (a builder's slow update while it
        # levels) and a little later. So each new state the oracle shows is
        # also looked for among the native heights of the frames before it.
        snapshots = []
        previous = None
        for fo in sorted(oracle):
            o = oracle[fo].get(watch)
            if o is None or o == previous:
                continue
            first_state = previous is None
            previous = o
            if first_state:
                continue
            best = None
            for f in range(fo - shift - HEIGHT_SNAPSHOT_WINDOW, fo - shift + 1):
                n = native.get(f, {}).get(watch)
                if n is None or len(n) != len(o):
                    continue
                d = max(abs(f32(a) - f32(b)) for a, b in zip(n, o))
                if best is None or d < best[0]:
                    best = (d, f)
            snapshots.append({"frame_oracle": fo - shift, "best_diff": best[0] if best else None, "native_frame": best[1] if best else None})
        out[watch] = {"frames_compared": compared, "worst_diff": worst, "worst_frame": worst_frame, "first_differing_frame": first_diff,
                      "last_frame_diff": last, "distinct_states_native": changed_native, "distinct_states_oracle": changed_oracle,
                      "oracle_snapshots": snapshots}
    return out


COMBAT_UNIT_FIELDS = ("paralyze", "health", "maxHealth", "stunned")
COMBAT_FEATURE_FIELDS = ("health*2^10", "x", "y", "z", "vx", "vy", "vz", "heading", "reclaimLeft*2^20", "metal")
COMBAT_PROJECTILE_FIELDS = ("weaponDef", "x", "y", "z", "vx", "vy", "vz", "owner")
COMBAT_DIR_FIELDS = ("frontX", "frontY", "frontZ", "upX", "upY", "upZ", "rightX", "rightY", "rightZ",
                     "midX", "midY", "midZ", "aimX", "aimY", "aimZ")
COMBAT_WEAPON_FIELDS = ("angleGood", "reloadStatus", "salvoLeft", "nextSalvo", "targetType", "targetUnit",
                        "muzzleX", "muzzleY", "muzzleZ", "dirX", "dirY", "dirZ")


def load_combat(path):
    """Per frame: "uh" (health and paralysis per scenario unit), "fh"
    (watched and new features) and "pj" (projectiles), each keyed by its
    first column. A frame without projectiles or features has an empty row
    set, so a projectile one run lacks shows as "only in"."""
    units, features, projectiles, weapons, dirs, stockpiles, shields = {}, {}, {}, {}, {}, {}, {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            obj = json.loads(line)
            if "f" not in obj or "uh" not in obj or beyond_limit(obj):
                continue
            frame = obj["f"]
            units[frame] = {row[0]: row[1:] for row in obj["uh"]}
            features[frame] = {row[0]: row[1:] for row in obj.get("fh", [])}
            projectiles[frame] = {row[0]: row[1:] for row in obj.get("pj", [])}
            # "pjs" (native traces): the projectiles at the start of this
            # frame, after the gadgets' GameFrame; that is where the oracle
            # widget read the frame before's
            if "pjs" in obj and (frame - 1) in projectiles:
                projectiles[frame - 1] = {row[0]: row[1:] for row in obj["pjs"]}
            # "uw": a row per weapon (unit index * 16 + weapon number)
            if "uw" in obj:
                weapons[frame] = {row[0]: row[1:] for row in obj["uw"]}
            if "us" in obj:
                stockpiles[frame] = {row[0]: row[1:] for row in obj["us"]}
            if "sh" in obj:
                shields[frame] = {row[0]: row[1:] for row in obj["sh"]}
            if "shs" in obj and (frame - 1) in shields:
                shields[frame - 1] = {row[0]: row[1:] for row in obj["shs"]}
            if "uv" in obj:
                dirs[frame] = {row[0]: row[1:] for row in obj["uv"]}
    return {"units": units, "features": features, "projectiles": projectiles, "weapons": weapons, "dirs": dirs, "stockpiles": stockpiles, "shields": shields}


def summarize_rows(rows):
    """One line's worth of a compare_rows result."""
    total = sum(r["frames_compared"] for r in rows.values())
    differing = sum(r["frames_differing"] for r in rows.values())
    firsts = [r["first_differing_frame"] for r in rows.values() if r["first_differing_frame"] is not None]
    one_sided = sum(1 for r in rows.values() if r["only_in_native_from"] is not None or r["only_in_oracle_from"] is not None)
    worst = {}
    for r in rows.values():
        for name, w in r["worst"].items():
            if name not in worst or w["diff"] > worst[name]["diff"]:
                worst[name] = w
    return {"keys": len(rows), "rows": total, "differing": differing, "first": min(firsts) if firsts else None,
            "one_sided": one_sided, "worst": worst}


def compare_rows(native, oracle, shift, fields, warmup_fields=(), warmup=0):
    """Compares {frame: {key: row}} of both runs. Returns per key: frames
    compared, worst difference per field, first frame anything differs, and
    the frames on which only one run has the key."""
    out = {}
    keys = sorted(set().union(*[set(v) for v in native.values()]) | set().union(*[set(v) for v in oracle.values()])) if native and oracle else []
    for key in keys:
        compared = 0
        worst = {name: (0.0, None, None, None) for name in fields}
        first_diff = None
        differing_frames = 0
        only_native = only_oracle = None
        for f in sorted(native):
            if (f + shift) not in oracle:
                continue
            n = native[f].get(key)
            o = oracle[f + shift].get(key)
            if n is None and o is None:
                continue
            if n is None or o is None:
                if n is None and only_oracle is None:
                    only_oracle = f
                if o is None and only_native is None:
                    only_native = f
                continue
            compared += 1
            differs = False
            for i, name in enumerate(fields):
                if name in warmup_fields and f < warmup:
                    continue
                d = abs(f32(n[i]) - f32(o[i]))
                # the oracle's Lua prints nine decimals at most: below 1 its
                # last printed digit is coarser than a float
                # (and a float below 1 printed to nine decimals may read back
                # as its neighbour: equal when both print the same)
                if abs(o[i]) < 1.0 and (d <= PRINT_EPS or ("%.9f" % f32(n[i])) == ("%.9f" % o[i])):
                    d = 0.0
                if d > 0.0:
                    differs = True
                    if d > worst[name][0]:
                        worst[name] = (d, f, n[i], o[i])
            if differs:
                differing_frames += 1
                if first_diff is None:
                    first_diff = f
        out[key] = {
            "frames_compared": compared,
            "frames_differing": differing_frames,
            "first_differing_frame": first_diff,
            "only_in_native_from": only_native,
            "only_in_oracle_from": only_oracle,
            "worst": {name: {"diff": w[0], "frame": w[1], "native": w[2], "oracle": w[3]} for name, w in worst.items() if w[0] > 0.0},
        }
    return out


def compare_routes(native_routes, oracle_routes, shift):
    """Per unit, the route changes of both runs paired in order. A unit the
    oracle has no route for at all is left out: a widget cannot read the path
    of a unit that is not on its own side."""
    out = {}
    for unit in sorted(set(native_routes) & set(oracle_routes)):
        n_list = native_routes.get(unit, [])
        o_list = oracle_routes.get(unit, [])
        rows = []
        for i in range(max(len(n_list), len(o_list))):
            n = n_list[i] if i < len(n_list) else None
            o = o_list[i] if i < len(o_list) else None
            row = {
                "change": i,
                "frame_native": n[0] if n else None,
                "frame_oracle": (o[0] - shift) if o else None,
                "points_native": len(n[1]) if n else None,
                "points_oracle": len(o[1]) if o else None,
                "max_point_diff": None,
            }
            if n and o and len(n[1]) == len(o[1]):
                row["max_point_diff"] = max(
                    (math.hypot(a[0] - b[0], a[2] - b[2]) for a, b in zip(n[1], o[1])), default=0.0)
            row["same_frame"] = (n is not None and o is not None and row["frame_native"] == row["frame_oracle"])
            row["same_route"] = (row["max_point_diff"] is not None and row["max_point_diff"] <= 1e-3)
            rows.append(row)
        out[unit] = rows
    return out


def feature_timeline(start_features, events):
    """Per spot on the map: the frame the feature there stopped blocking, and
    the frame nothing was left there. Ids are not compared: BAR replaces a
    crushed tree with a new feature, the native sim keeps the old one."""
    live = {}
    for f in start_features:
        live[f["id"]] = {"spot": (round(float(f["x"]), 1), round(float(f["z"]), 1)), "blocking": bool(f["blocking"])}
    unblocked, removed = {}, {}
    for frame in sorted(events):
        touched = set()
        for ev in events[frame]:
            fid, kind = ev[0], ev[1]
            if kind == "gone":
                gone = live.pop(fid, None)
                if gone:
                    touched.add(gone["spot"])
            elif kind == "state":
                if fid in live:
                    live[fid]["blocking"] = bool(ev[2])
                    touched.add(live[fid]["spot"])
            elif kind == "new":
                spot = (round(ev[3], 1), round(ev[5], 1))
                live[fid] = {"spot": spot, "blocking": bool(ev[6])}
                touched.add(spot)
        for spot in touched:
            here = [f for f in live.values() if f["spot"] == spot]
            if not any(f["blocking"] for f in here):
                unblocked.setdefault(spot, frame)
            if not here:
                removed.setdefault(spot, frame)
            else:
                removed.pop(spot, None)
    return unblocked, removed


def first_motion(frames, unit):
    start = None
    for f in sorted(frames):
        row = frames[f].get(unit)
        if row is None:
            continue
        if start is None:
            start = (row[3], row[5])
            continue
        if abs(row[3] - start[0]) > MOVE_EPS or abs(row[5] - start[1]) > MOVE_EPS:
            return f
    return None


def rest_frame(frames, unit):
    """First frame after which the unit never moves again."""
    ordered = sorted(frames)
    last = None
    result = None
    for f in ordered:
        row = frames[f].get(unit)
        if row is None:
            continue
        pos = (row[3], row[5])
        if last is not None and (abs(pos[0] - last[0]) > MOVE_EPS or abs(pos[1] - last[1]) > MOVE_EPS):
            result = None
        elif result is None:
            result = f
        last = pos
    return result


def heading_diff(a, b):
    d = (a - b) % 65536
    return d - 65536 if d >= 32768 else d


def rng_diagnostic(native_path, oracle_path):
    """The synced random stream: the native trace carries the generator's position at
    the start of every frame ("rng"), oracle_rng.json next to the oracle trace the
    engine's (run_oracle.py, from the engine's /DumpRNG). Equal positions on every frame
    mean every draw was made in both runs. None without both."""
    rng_path = os.path.join(os.path.dirname(os.path.abspath(oracle_path)), "oracle_rng.json")
    native_rng, native_resyncs = {}, None
    with open(native_path) as f:
        for line in f:
            obj = json.loads(line) if line.strip() else {}
            if "f" in obj and "rng" in obj and not beyond_limit(obj):
                native_rng[obj["f"]] = obj["rng"]
                if "rngResyncs" in obj:
                    native_resyncs = obj["rngResyncs"]
    if not (native_rng and os.path.exists(rng_path) and native_resyncs is not None):
        return None
    engine_rng = json.load(open(rng_path))["positions"]
    # (a "fromStart" recording has no position for the frames before the dump: null)
    frames_rng = [f for f in sorted(native_rng) if f < len(engine_rng) and engine_rng[f] is not None]
    differ = [f for f in frames_rng if native_rng[f] != engine_rng[f]]
    first = differ[0] if differ else None
    return {"frames_compared": len(frames_rng), "frames_differ": len(differ), "first_differing_frame": first,
            "resyncs_before_scenario": native_resyncs,
            "draws_native": native_rng[frames_rng[-1]] - native_rng[frames_rng[0]] if frames_rng else 0,
            "draws_engine": engine_rng[frames_rng[-1]] - engine_rng[frames_rng[0]] if frames_rng else 0,
            "native_at_first_difference": native_rng[first] if differ else None,
            "oracle_at_first_difference": engine_rng[first] if differ else None}


def strict_frames(path, source):
    """The RNG gate's reading of a trace: one barsim.trace.v1 header from `source`, then
    frames 0, 1, 2, ... without a gap, as many as the header says (else ValueError)."""
    header, count = None, 0
    with open(path) as f:
        for line in f:
            if not line.strip():
                continue
            obj = json.loads(line)
            if "f" not in obj:
                if header is not None or obj.get("source") != source or obj.get("schema") != "barsim.trace.v1":
                    raise ValueError(f"{path}: expected a single barsim.trace.v1 {source} header")
                header = obj
                continue
            if header is None or type(obj["f"]) is not int or obj["f"] != count:
                raise ValueError(f"{path}: expected frame {count} after the header, got {obj['f']}")
            count += 1
    expected = (header or {}).get("frames")
    if type(expected) is not int or expected <= 0 or count != expected:
        raise ValueError(f"{path}: the header says {expected} frames, the trace has {count}")
    return header


def rng_gate(native_path, oracle_path, required_from):
    """--require-rng / --require-rng-from: the synced random stream's position recorded on
    every frame of both runs (from `required_from` on: a from-start recording whose dump
    begins late has nothing before), and equal. The positions are scenario-relative on
    both sides. Answers the "rng" report; ValueError when the recordings do not cover the
    scenario. From Codex's 1898aa3cc."""
    native_header = strict_frames(native_path, "barsim")
    oracle_header = strict_frames(oracle_path, "recoil_oracle")
    native, resyncs = {}, None
    with open(native_path) as f:
        for line in f:
            obj = json.loads(line) if line.strip() else {}
            if "f" in obj:
                native[obj["f"]] = obj.get("rng")
                if obj["f"] == 0:
                    resyncs = obj.get("rngResyncs")
    sidecar = os.path.join(os.path.dirname(os.path.abspath(oracle_path)), "oracle_rng.json")
    if not os.path.exists(sidecar):
        raise ValueError(f"missing RNG recording: {sidecar}")
    with open(sidecar) as f:
        dump = json.load(f)
    positions = dump.get("positions")
    frames = native_header["frames"]
    if not 0 <= required_from < frames:
        raise ValueError("the required RNG window must hold at least one frame")
    if oracle_header["frames"] != frames or not isinstance(positions, list) or len(positions) != frames:
        raise ValueError("frame counts differ between the native trace, the oracle trace and the RNG recording")
    if type(dump.get("startEngineFrame")) is not int or dump["startEngineFrame"] != oracle_header.get("startEngineFrame"):
        raise ValueError("the RNG recording and the oracle trace have different startEngineFrame")
    if required_from and dump["startEngineFrame"] != 0:
        raise ValueError("a missing RNG prefix is only expected in a from-start recording")
    if type(resyncs) is not int or resyncs < 0:
        raise ValueError("missing or invalid RNG replay metadata (rngResyncs) on native frame 0")
    for frame, position in enumerate(positions):
        sample = native.get(frame)
        if type(sample) is not int or sample < 0:
            raise ValueError(f"missing or invalid native RNG position at frame {frame}")
        if frame < required_from:
            if position is not None:
                raise ValueError(f"oracle RNG frame {frame} is recorded and must be compared")
        elif type(position) is not int or position < 0:
            raise ValueError(f"missing or invalid oracle RNG position at frame {frame}")
    compared = list(range(required_from, frames))
    differ = [f for f in compared if native[f] != positions[f]]
    first = differ[0] if differ else None
    return {"frames_compared": len(compared), "frames_differ": len(differ), "first_differing_frame": first,
            "first_compared_frame": compared[0], "last_compared_frame": compared[-1],
            "native_at_first_difference": native[first] if differ else None,
            "oracle_at_first_difference": positions[first] if differ else None,
            "resyncs_before_scenario": resyncs,
            "draws_native": native[compared[-1]] - native[compared[0]],
            "draws_engine": positions[compared[-1]] - positions[compared[0]]}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("native")
    parser.add_argument("oracle")
    parser.add_argument("--shift", type=int, help="oracle frame = native frame + shift")
    parser.add_argument("--threshold", type=float, default=8.0, help="2D position error that counts as divergence (elmos)")
    parser.add_argument("--json", action="store_true")
    # the RNG gate (a pass says the random streams are equal, nothing more); without
    # either option this reports and does not judge (exit 0)
    gate = parser.add_mutually_exclusive_group()
    gate.add_argument("--require-rng", action="store_const", const=0, dest="rng_first",
                      help="exit 1 unless the recorded RNG positions are equal on every frame")
    gate.add_argument("--require-rng-from", type=int, metavar="FRAME", dest="rng_first",
                      help="the same from FRAME on (a from-start recording's dump that begins late)")
    args = parser.parse_args()

    # the native run says where it stops being comparable (see FRAME_LIMIT)
    global FRAME_LIMIT
    unsupported = first_unsupported(args.native, args.oracle)
    gated = None
    if args.rng_first is not None:
        if unsupported is not None:
            parser.exit(1, f"the RNG gate cannot pass a scenario cut short: unsupported unit at frame {unsupported[0]}\n")
        try:
            gated = rng_gate(args.native, args.oracle, args.rng_first)
        except (ValueError, KeyError, OSError) as error:
            parser.exit(1, f"RNG gate: {error}\n")
    if unsupported is not None:
        FRAME_LIMIT = unsupported[0]
        if not args.json:
            print(f"equal up to the first unsupported unit is all that is compared: frames 0 to {FRAME_LIMIT - 1} "
                  f"(frame {FRAME_LIMIT}: {unsupported[1]}; the native sim does not simulate aircraft, nothing from there on is compared)")

    native_header, native, native_events, native_routes = load(args.native)
    oracle_header, oracle, oracle_events, oracle_routes = load(args.oracle)
    units = sorted(set().union(*[set(v) for v in native.values()]) & set().union(*[set(v) for v in oracle.values()]))

    per_unit_shift = {}
    for unit in units:
        a, b = first_motion(native, unit), first_motion(oracle, unit)
        if a is not None and b is not None:
            per_unit_shift[unit] = b - a
    n_teams, n_units_eco, n_wind = load_economy(args.native)
    o_teams, o_units_eco, o_wind = load_economy(args.oracle)
    has_economy = bool(n_teams and o_teams)

    if args.shift is not None:
        shift = args.shift
    elif per_unit_shift:
        shift = Counter(per_unit_shift.values()).most_common(1)[0][0]
    else:
        # nothing moves: an economy recording is one frame behind by
        # construction (see the module text), anything else is taken as is
        shift = 1 if has_economy else 0

    report = {"shift": shift, "per_unit_first_motion_shift": per_unit_shift, "threshold": args.threshold, "units": {}}
    for unit in units:
        pos_err, height_err, heading_err, speed_err = [], [], [], []
        first_divergence = None
        worst = (0.0, None)
        compared = 0
        for f in sorted(native):
            n = native[f].get(unit)
            o = oracle.get(f + shift, {}).get(unit)
            if n is None or o is None:
                continue
            compared += 1
            e2d = math.hypot(n[3] - o[3], n[5] - o[5])
            pos_err.append(e2d)
            height_err.append(abs(n[4] - o[4]))
            heading_err.append(abs(heading_diff(n[9], o[9])))
            speed_err.append(abs(math.hypot(n[6], n[8]) - math.hypot(o[6], o[8])))
            if e2d > worst[0]:
                worst = (e2d, f)
            if first_divergence is None and e2d > args.threshold:
                first_divergence = f
        if compared == 0:
            continue
        last_native = native[max(f for f in native if unit in native[f])][unit]
        last_oracle = oracle[max(f for f in oracle if unit in oracle[f])][unit]
        n_rest, o_rest = rest_frame(native, unit), rest_frame(oracle, unit)
        report["units"][unit] = {
            "def_id": last_native[1],
            "frames_compared": compared,
            "pos_error_max": max(pos_err),
            "pos_error_max_frame": worst[1],
            "pos_error_mean": sum(pos_err) / compared,
            "height_error_max": max(height_err),
            "heading_error_max": max(heading_err),
            "heading_error_mean": sum(heading_err) / compared,
            "speed_error_max": max(speed_err),
            "rest_frame_native": n_rest,
            "rest_frame_oracle": (o_rest - shift) if o_rest is not None else None,
            "final_pos_native": [last_native[3], last_native[5]],
            "final_pos_oracle": [last_oracle[3], last_oracle[5]],
            "final_pos_error": math.hypot(last_native[3] - last_oracle[3], last_native[5] - last_oracle[5]),
            "final_heading_error": abs(heading_diff(last_native[9], last_oracle[9])),
            "first_frame_over_threshold": first_divergence,
        }

    # features: the native run starts from the oracle's frame-0 list
    start_features = oracle_header.get("features", [])
    n_unblocked, n_removed = feature_timeline(start_features, native_events)
    o_unblocked, o_removed = feature_timeline(start_features, oracle_events)
    spots = sorted(set(n_unblocked) | set(o_unblocked) | set(n_removed) | set(o_removed))
    report["features"] = [
        {
            "spot": list(spot),
            "stopped_blocking_native": n_unblocked.get(spot),
            "stopped_blocking_oracle": (o_unblocked[spot] - shift) if spot in o_unblocked else None,
            "removed_native": n_removed.get(spot),
            "removed_oracle": (o_removed[spot] - shift) if spot in o_removed else None,
        }
        for spot in spots
    ]

    report["routes_recorded"] = {"native": bool(native_routes), "oracle": bool(oracle_routes)}
    report["routes"] = compare_routes(native_routes, oracle_routes, shift) if (native_routes and oracle_routes) else {}
    report["routes_not_recorded_by_oracle"] = sorted(set(native_routes) - set(oracle_routes)) if oracle_routes else []

    if has_economy:
        report["teams"] = compare_rows(n_teams, o_teams, shift, TEAM_FIELDS)
        report["unit_economy"] = compare_rows(n_units_eco, o_units_eco, shift, UNIT_ECO_FIELDS, UNIT_ECO_WARMUP_FIELDS, UNIT_ECO_WARMUP)
        # the native run has wind only when its scenario asks for it
        native_has_wind = any(v != 0 for v in n_wind.values())
        wind_diffs = [(abs(f32(n_wind[f]) - f32(o_wind[f + shift])), f) for f in sorted(n_wind) if (f + shift) in o_wind] if native_has_wind else []
        report["wind"] = {"frames_compared": len(wind_diffs), "worst_diff": max(wind_diffs)[0] if wind_diffs else 0.0,
                          "worst_frame": max(wind_diffs)[1] if wind_diffs else None}

    n_con, o_con = load_construction(args.native), load_construction(args.oracle)
    has_construction = bool(n_con["nano"] and o_con["nano"])
    # the end of a match: teams that died ("td") and the game-over call ("go"),
    # paired in order like unit removals
    if n_con["team_died"] or o_con["team_died"] or n_con["game_over"] or o_con["game_over"]:
        report["match_end"] = {
            "team_died": compare_events(n_con["team_died"], o_con["team_died"], shift, False),
            "game_over": compare_events(n_con["game_over"], o_con["game_over"], shift, False),
        }
    if has_construction:
        report["construction"] = {
            "created": compare_events(n_con["created"], o_con["created"], shift, True),
            "removed": compare_events(n_con["removed"], o_con["removed"], shift, False),
            "nanoframes": compare_rows(n_con["nano"], o_con["nano"], shift, NANOFRAME_FIELDS),
            "builders": compare_rows(n_con["builders"], o_con["builders"], shift, BUILDER_FIELDS),
            "reclaim": compare_rows(n_con["reclaim"], o_con["reclaim"], shift, RECLAIM_FIELDS),
            "heights": compare_heights(n_con["heights"], o_con["heights"], shift),
        }
        if n_con["queues"] and o_con["queues"]:
            report["construction"]["queues"] = compare_whole_rows(n_con["queues"], o_con["queues"], shift)
        if n_con["factories"] and o_con["factories"]:
            report["construction"]["factories"] = compare_whole_rows(n_con["factories"], o_con["factories"], shift)
            report["construction"]["produced"] = compare_rows(n_con["produced"], o_con["produced"], shift, PRODUCED_FIELDS)
            report["construction"]["given"] = compare_given(n_con["given"], o_con["given"], shift)

    n_combat, o_combat = load_combat(args.native), load_combat(args.oracle)
    if n_combat["units"] and o_combat["units"]:
        report["combat"] = {
            "units": compare_rows(n_combat["units"], o_combat["units"], shift, COMBAT_UNIT_FIELDS),
            "features": compare_rows(n_combat["features"], o_combat["features"], shift, COMBAT_FEATURE_FIELDS),
            "projectiles": compare_rows(n_combat["projectiles"], o_combat["projectiles"], shift, COMBAT_PROJECTILE_FIELDS),
        }
        # weapons: only where both runs wrote rows (recordings made before the
        # weapon work have none)
        if n_combat["weapons"] and o_combat["weapons"]:
            report["combat"]["weapons"] = compare_rows(n_combat["weapons"], o_combat["weapons"], shift, COMBAT_WEAPON_FIELDS)
        if n_combat["stockpiles"] and o_combat["stockpiles"]:
            report["combat"]["stockpiles"] = compare_rows(n_combat["stockpiles"], o_combat["stockpiles"], shift, ("ready", "queued", "progress"))
        if n_combat["shields"] and o_combat["shields"]:
            report["combat"]["shields"] = compare_rows(n_combat["shields"], o_combat["shields"], shift, ("enabled", "power"))
        if n_combat["dirs"] and o_combat["dirs"]:
            report["combat"]["dirs"] = compare_rows(n_combat["dirs"], o_combat["dirs"], shift, COMBAT_DIR_FIELDS)
        # A feature a gadget moves or turns in its GameFrame (BAR's falling,
        # sinking trees): the oracle's widget reads its row for frame n after
        # the gadgets' GameFrame(n), the native row is written before it. A
        # row that differs is then the native row of the next frame. Counted,
        # so that what is left over is a real difference.
        late = {"differing": 0, "equal_a_frame_later": 0}
        n_feat, o_feat = n_combat["features"], o_combat["features"]
        for f in sorted(n_feat):
            for key, n_row in n_feat[f].items():
                o_row = o_feat.get(f + shift, {}).get(key)
                if o_row is None:
                    continue
                def same(a, b):
                    return all(f32(x) == f32(y) or (abs(y) < 1.0 and abs(f32(x) - f32(y)) <= PRINT_EPS) for x, y in zip(a, b))
                if same(n_row, o_row):
                    continue
                late["differing"] += 1
                later = n_feat.get(f + 1, {}).get(key)
                if later is not None and same(later, o_row):
                    late["equal_a_frame_later"] += 1
        report["combat"]["features_frame_start"] = late

    gate_failed = gated is not None and gated["frames_differ"] > 0
    rng = gated if gated is not None else rng_diagnostic(args.native, args.oracle)
    if rng is not None:
        report["rng"] = rng
    if args.json:
        print(json.dumps(report, indent=1))
        return 1 if gate_failed else 0

    print(f"alignment: oracle frame = native frame + {shift}   (per-unit first-motion shifts: {per_unit_shift})")
    if oracle_header.get("orders"):
        issued = sorted({o["issuedEngineFrame"] - oracle_header.get("startEngineFrame", 0) for o in oracle_header["orders"]})
        print(f"oracle issued its orders at scenario frames {issued}")
    print(f"{'unit':>4} {'def':>5} {'pos max':>8} {'@frame':>6} {'pos mean':>8} {'height':>7} {'hdg max':>7} {'hdg mean':>8} {'spd max':>7} "
          f"{'rest nat':>8} {'rest orc':>8} {'final err':>9} {'final hdg':>9} {'>thr at':>7}")
    for unit, r in report["units"].items():
        div = "-" if r["first_frame_over_threshold"] is None else str(r["first_frame_over_threshold"])
        print(f"{unit:>4} {r['def_id']:>5} {r['pos_error_max']:>8.3f} {str(r['pos_error_max_frame']):>6} {r['pos_error_mean']:>8.3f} "
              f"{r['height_error_max']:>7.3f} {r['heading_error_max']:>7d} {r['heading_error_mean']:>8.1f} {r['speed_error_max']:>7.3f} "
              f"{str(r['rest_frame_native']):>8} {str(r['rest_frame_oracle']):>8} {r['final_pos_error']:>9.3f} {r['final_heading_error']:>9d} {div:>7}")
    print("units: elmos, frames, heading units (65536 per turn), elmos per frame")
    # The synced random stream: the native trace carries the generator's
    # position at the start of every frame ("rng"), oracle_rng.json next to
    # the oracle trace the engine's (run_oracle.py, from the engine's /DumpRNG).
    # Equal positions on every frame mean every draw was made in both runs.
    if "rng" in report:
        r = report["rng"]
        first = r["first_differing_frame"]
        detail = "" if first is None else f" (native at {r['native_at_first_difference']}, engine at {r['oracle_at_first_difference']})"
        print(f"synced random stream: {r['frames_compared']} frames compared, {r['frames_differ']} differ, first differing frame {first}{detail}; "
              f"generator steps during the scenario: native {r['draws_native']}, engine {r['draws_engine']}; "
              f"times the replay of the frames before the scenario found the stream elsewhere: {r['resyncs_before_scenario']}")
    # how the map's features settled at the start of the match (both headers
    # carry [id, frames on which it moved, first height, last height])
    if native_header.get("featureSettle") and oracle_header.get("featureSettle"):
        n_rows = {row[0]: row for row in native_header["featureSettle"]}
        o_rows = {row[0]: row for row in oracle_header["featureSettle"]}
        common = sorted(set(n_rows) & set(o_rows))
        frames_differ = [fid for fid in common if n_rows[fid][1] != o_rows[fid][1]]
        worst_start = max((abs(n_rows[fid][2] - o_rows[fid][2]) for fid in common), default=0.0)
        worst_end = max((abs(n_rows[fid][3] - o_rows[fid][3]) for fid in common), default=0.0)
        moved = Counter(o_rows[fid][1] for fid in common)
        print(f"features settling at match start: {len(common)} compared ({len(n_rows)} native, {len(o_rows)} oracle); "
              f"{len(frames_differ)} moved on a different number of frames; largest height difference at creation "
              f"{worst_start:.6f}, at rest {worst_end:.6f}; frames moved in the oracle: {dict(sorted(moved.items()))}")
    if start_features or report["features"]:
        print(f"features at frame 0: {len(start_features)}; changed in either run: {len(report['features'])}")
        for row in report["features"]:
            print(f"  feature at {row['spot']}: stopped blocking native {row['stopped_blocking_native']} / oracle {row['stopped_blocking_oracle']}; "
                  f"removed native {row['removed_native']} / oracle {row['removed_oracle']}")
    if report["routes"]:
        total = sum(len(rows) for rows in report["routes"].values())
        bad = [(unit, r) for unit, rows in report["routes"].items() for r in rows if not (r["same_frame"] and r["same_route"])]
        print(f"route changes: {total} in all; {total - len(bad)} identical in content and frame, {len(bad)} not")
        for unit, rows in report["routes"].items():
            for r in rows:
                flag = "" if (r["same_frame"] and r["same_route"]) else "   <-- differs"
                diff = "-" if r["max_point_diff"] is None else f"{r['max_point_diff']:.6f}"
                print(f"  unit {unit} change {r['change']}: frame native {r['frame_native']} / oracle {r['frame_oracle']}; "
                      f"waypoints native {r['points_native']} / oracle {r['points_oracle']}; max waypoint diff {diff}{flag}")
        if report["routes_not_recorded_by_oracle"]:
            print(f"  no routes recorded by the oracle for units {report['routes_not_recorded_by_oracle']} (not on the widget's side)")
    elif native_routes and not oracle_routes:
        print("route changes: the oracle trace has none recorded (older recording)")
    if has_economy:
        for team, r in report["teams"].items():
            print(f"team {team} resources: {r['frames_compared']} frames compared, {r['frames_differing']} differ, "
                  f"first differing frame {r['first_differing_frame']}")
            if r["only_in_native_from"] is not None or r["only_in_oracle_from"] is not None:
                print(f"  rows only in native from frame {r['only_in_native_from']}, only in oracle from {r['only_in_oracle_from']}")
            for name, w in r["worst"].items():
                print(f"  {name:>14}: worst difference {w['diff']:.9g} at frame {w['frame']} (native {w['native']:.9g}, oracle {w['oracle']:.9g})")
        total = sum(r["frames_compared"] for r in report["unit_economy"].values())
        bad = {unit: r for unit, r in report["unit_economy"].items()
               if r["frames_differing"] or r["only_in_native_from"] is not None or r["only_in_oracle_from"] is not None}
        print(f"unit resources: {len(report['unit_economy'])} units, {total} rows compared "
              f"(make/use from native frame {UNIT_ECO_WARMUP}); {len(bad)} units differ")
        for unit, r in bad.items():
            print(f"  unit {unit}: {r['frames_differing']} of {r['frames_compared']} rows differ, first at frame {r['first_differing_frame']}; "
                  f"only in native from {r['only_in_native_from']}, only in oracle from {r['only_in_oracle_from']}")
            for name, w in r["worst"].items():
                print(f"    {name:>13}: worst difference {w['diff']:.9g} at frame {w['frame']} (native {w['native']:.9g}, oracle {w['oracle']:.9g})")
        if report["wind"]["frames_compared"]:
            print(f"wind strength: {report['wind']['frames_compared']} frames compared, worst difference {report['wind']['worst_diff']:.9g}"
                  + (f" at frame {report['wind']['worst_frame']}" if report['wind']['worst_diff'] > 0 else ""))
        else:
            print("wind strength: not compared (the native scenario has no wind)")
    if "match_end" in report:
        end = report["match_end"]
        bad = [r for r in end["team_died"] if not r["same"]]
        print(f"teams died: {len(end['team_died'])}; {len(end['team_died']) - len(bad)} on the same frame with the same team")
        for r in end["team_died"]:
            flag = "" if r["same"] else "   <-- differs"
            print(f"  team died {r['index']}: frame native {r['frame_native']} / oracle {r['frame_oracle']}; team native {r['id_native']} / oracle {r['id_oracle']}{flag}")
        for r in end["game_over"]:
            flag = "" if r["same"] else "   <-- differs"
            print(f"game over: frame native {r['frame_native']} / oracle {r['frame_oracle']}; winning ally teams native {r['id_native']} / oracle {r['id_oracle']}{flag}")
        if not end["game_over"]:
            print("game over: not declared in either run")
    if has_construction:
        con = report["construction"]
        bad = [r for r in con["created"] if not r["same"]]
        print(f"units created: {len(con['created'])}; {len(con['created']) - len(bad)} on the same frame with the same id, definition, team and facing")
        for r in con["created"]:
            flag = "" if r["same"] else "   <-- differs"
            pos = "-" if r["pos_diff"] is None else f"{r['pos_diff']:.6f}"
            print(f"  created {r['index']}: frame native {r['frame_native']} / oracle {r['frame_oracle']}; id native {r['id_native']} / oracle {r['id_oracle']}; "
                  f"def native {r['def_native']} / oracle {r['def_oracle']}; position diff {pos}{flag}")
        bad = [r for r in con["removed"] if not r["same"]]
        print(f"units removed: {len(con['removed'])}; {len(con['removed']) - len(bad)} on the same frame with the same id")
        for r in con["removed"]:
            flag = "" if r["same"] else "   <-- differs"
            print(f"  removed {r['index']}: frame native {r['frame_native']} / oracle {r['frame_oracle']}; id native {r['id_native']} / oracle {r['id_oracle']}{flag}")
        for title, key, what in (("build frames (health, progress, position of every created unit)", "nanoframes", "created unit"),
                                 ("builder state (unit being built, current order, queue length)", "builders", "builder"),
                                 ("features being reclaimed", "reclaim", "feature")):
            rows = con[key]
            total = sum(r["frames_compared"] for r in rows.values())
            differing = sum(r["frames_differing"] for r in rows.values())
            print(f"{title}: {len(rows)} compared over {total} rows, {differing} rows differ")
            for k, r in rows.items():
                if not (r["frames_differing"] or r["only_in_native_from"] is not None or r["only_in_oracle_from"] is not None):
                    continue
                print(f"  {what} {k}: {r['frames_differing']} of {r['frames_compared']} rows differ, first at frame {r['first_differing_frame']}; "
                      f"only in native from {r['only_in_native_from']}, only in oracle from {r['only_in_oracle_from']}")
                for name, w in r["worst"].items():
                    print(f"    {name:>17}: worst difference {w['diff']:.9g} at frame {w['frame']} (native {w['native']:.9g}, oracle {w['oracle']:.9g})")
        if "queues" in con:
            rows = con["queues"]
            total = sum(r["frames_compared"] for r in rows.values())
            differing = sum(r["frames_differing"] for r in rows.values())
            print(f"order queues (move state, repeat, queued order ids, front order parameters): {len(rows)} compared over {total} rows, {differing} rows differ")
            for k, r in rows.items():
                if not (r["frames_differing"] or r["only_in_native_from"] is not None or r["only_in_oracle_from"] is not None):
                    continue
                if r["frames_compared"] == 0 and r["only_in_oracle_from"] is None:
                    print(f"  unit {k}: not compared (the widget cannot read the states of a unit that is not on its side)")
                    continue
                print(f"  unit {k}: {r['frames_differing']} of {r['frames_compared']} rows differ, first at frame {r['first_differing_frame']}; "
                      f"only in native from {r['only_in_native_from']}, only in oracle from {r['only_in_oracle_from']}")
                if r.get("first_difference"):
                    print(f"    first difference: native {r['first_difference']['native']} / oracle {r['first_difference']['oracle']}")
        if "factories" in con:
            for title, key, what in (("factory state (unit being built, repeat, rally orders, queue)", "factories", "factory"),
                                     ("orders of created mobile units (queue length, current order)", "produced", "unit")):
                rows = con[key]
                total = sum(r["frames_compared"] for r in rows.values())
                differing = sum(r["frames_differing"] for r in rows.values())
                print(f"{title}: {len(rows)} compared over {total} rows, {differing} rows differ")
                for k, r in rows.items():
                    if not (r["frames_differing"] or r["only_in_native_from"] is not None or r["only_in_oracle_from"] is not None):
                        continue
                    print(f"  {what} {k}: {r['frames_differing']} of {r['frames_compared']} rows differ, first at frame {r['first_differing_frame']}; "
                          f"only in native from {r['only_in_native_from']}, only in oracle from {r['only_in_oracle_from']}")
                    if r.get("first_difference"):
                        print(f"    first difference: native {r['first_difference']['native']} / oracle {r['first_difference']['oracle']}")
                    for name, w in r["worst"].items():
                        print(f"    {name:>17}: worst difference {w['diff']:.9g} at frame {w['frame']} (native {w['native']:.9g}, oracle {w['oracle']:.9g})")
            bad = [r for r in con["given"] if not r["same"]]
            print(f"units leaving a factory: {len(con['given'])}; {len(con['given']) - len(bad)} on the same frame with the same orders")
            for r in con["given"]:
                flag = "" if r["same"] else "   <-- differs"
                diff = "-" if r["max_param_diff"] is None else f"{r['max_param_diff']:.6f}"
                print(f"  left {r['index']}: frame native {r['frame_native']} / oracle {r['frame_oracle']}; unit native {r['unit_native']} / oracle {r['unit_oracle']}; "
                      f"orders native {r['orders_native']} / oracle {r['orders_oracle']}; max position diff {diff}{flag}")
        for watch, r in con["heights"].items():
            print(f"terrain heights, watch {watch}: {r['frames_compared']} frames compared; states native {r['distinct_states_native']} / oracle {r['distinct_states_oracle']}; "
                  f"worst difference {r['worst_diff']:.9g} at frame {r['worst_frame']}; first differing frame {r['first_differing_frame']}; "
                  f"difference on the last frame {r['last_frame_diff']:.9g}")
            snaps = [s for s in r["oracle_snapshots"] if s["best_diff"] is not None]
            if snaps:
                worst_snap = max(snaps, key=lambda s: s["best_diff"])
                exact = sum(1 for s in snaps if s["best_diff"] == 0.0)
                print(f"  the oracle (which sees the engine's unsynced copy of the heights) shows {len(snaps)} new states; {exact} are exactly the native "
                      f"heights of a frame up to {HEIGHT_SNAPSHOT_WINDOW} frames earlier; worst: {worst_snap['best_diff']:.9g} "
                      f"(oracle frame {worst_snap['frame_oracle']}, nearest native frame {worst_snap['native_frame']})")
    if "combat" in report:
        for title, what in (("unit health and paralysis", "units"), ("features (health, position, speed, heading, reclaim, metal)", "features"),
                            ("projectiles (definition, position, velocity, owner)", "projectiles"),
                            ("weapons (aim, reload, salvo, target, muzzle, direction)", "weapons"),
                            ("stockpiles (ready, queued, progress)", "stockpiles"), ("shields (enabled, power)", "shields"),
                            ("unit direction vectors, mid and aim positions", "dirs")):
            if what not in report["combat"]:
                continue
            rows = report["combat"][what]
            summary = summarize_rows(rows)
            print(f"{title}: {summary['keys']} compared over {summary['rows']} rows, {summary['differing']} rows differ, "
                  f"first differing frame {summary['first']}; {summary['one_sided']} present in one run on some frame")
            for name, w in summary["worst"].items():
                print(f"  {name:>16}: worst difference {w['diff']:.9g} at frame {w['frame']} (native {w['native']}, oracle {w['oracle']})")
            for key, r in rows.items():
                if r["only_in_native_from"] is not None or r["only_in_oracle_from"] is not None:
                    print(f"  {what[:-1]} {key}: only in native from {r['only_in_native_from']}, only in oracle from {r['only_in_oracle_from']}")
            late = report["combat"].get("features_frame_start")
            if what == "features" and late and late["differing"]:
                print(f"  of the {late['differing']} differing feature rows {late['equal_a_frame_later']} are the native row of the next frame "
                      f"(set in a gadget's GameFrame, which the oracle's widget reads a row early); {late['differing'] - late['equal_a_frame_later']} are not")
    if gated is not None:
        print(f"RNG gate: {'FAIL' if gate_failed else 'PASS'} ({gated['frames_compared']} frames from {gated['first_compared_frame']}, "
              f"{gated['frames_differ']} differ, first differing frame {gated['first_differing_frame']})")
    return 1 if gate_failed else 0


if __name__ == "__main__":
    sys.exit(main())
