"""Identify differing sections at a reported lockstep mismatch, offline.

Usage: python3 sim/tools/desync_compare.py A.json B.json
Exit 1 for a confirmed mismatch, 2 for unusable or ambiguous evidence.
No first-divergence inference is made. When both files carry unit reports ("units", R-0412
item 18: Sim::UnitReport, each unit's digest and those of its eight parts) of one simulation
frame, the units only one side has and, for each unit whose digest differs, which of its parts
differ are named too; reports of different frames are not compared.
"""
import json
import re
import sys

SECTIONS = "units terrain random features paths economy scripts combat projectiles sight smooth lua".split()
UNIT_PARTS = ["body", "orders", "mover", "construction", "command ai", "air and transport", "weapons",
              "factory and blocking"]


def require(ok, why):
    if not ok:
        raise ValueError(why)


def unique(items):
    result = {}
    for key, value in items:
        require(key not in result, "duplicate JSON field")
        result[key] = value
    return result


def digest(value):
    require(isinstance(value, str) and re.fullmatch("[0-9a-f]{16}", value), "invalid hash")
    return value


def integer(value):
    require(type(value) is int and value >= 0, "invalid index")
    return value


def section_row(doc):
    require(isinstance(doc, dict), "expected a dump object")
    digest(doc["match"])
    identity = doc["identity"]
    require(isinstance(identity, dict) and all(isinstance(identity.get(k), str)
            for k in ("version", "simulation", "data")), "invalid session identity")
    tick = integer(doc["frame"])
    integer(doc["this_player"])
    integer(doc["player_out_of_step"])
    require(type(doc["seed"]) is int, "invalid seed")
    own = digest(doc["this_hash"])
    require(isinstance(doc["hashes"], list) and isinstance(doc["sections"], list), "missing history")
    ticks = {}
    for line in doc["hashes"]:
        require(isinstance(line, str), "bad hash row")
        frame, value = line.split()
        frame = integer(int(frame))
        require(frame not in ticks, "duplicate lockstep frame")
        ticks[frame] = digest(value)
    require(ticks.get(tick) == own, "reported hash not found at lockstep frame")
    hits, seen = [], set()
    for line in doc["sections"]:
        require(isinstance(line, str), "bad section row")
        words = line.split()
        require(len(words) == 4 + 2 * len(SECTIONS) and words[0] == "frame" and words[2] == "hash",
                "unexpected section layout")
        frame = integer(int(words[1]))
        require(frame not in seen and words[4::2] == SECTIONS, "duplicate frame or unexpected section names")
        seen.add(frame)
        values = [digest(v) for v in words[5::2]]
        if digest(words[3]) == own:
            hits.append((frame, values))
    require(len(hits) == 1, "missing or ambiguous simulation row for this hash")
    return hits[0]


def unit_rows(doc):
    """None without a unit report, else (frame, {id: {"def", "team", "digest", "parts", "pos", "health"}})."""
    rows = doc.get("units")
    if rows is None or rows == []:
        return None
    require(isinstance(rows, list) and all(isinstance(line, str) for line in rows), "bad unit report")
    words = rows[0].split()
    require(len(words) == 4 and words[0] == "frame" and words[2] == "units", "unexpected unit report layout")
    frame, count = integer(int(words[1])), integer(int(words[3]))
    require(len(rows) == count + 1, "unit report count does not match its rows")
    units = {}
    for line in rows[1:]:
        head, *parts = line.split(" | ")
        words = head.split()
        require(len(words) == 13 and words[0] == "unit" and words[2] == "team" and words[5] == "digest"
                and words[7] == "pos" and words[11] == "health", "unexpected unit row layout")
        uid = int(words[1])
        require(uid not in units, "duplicate unit in report")
        names, digests = [], {}
        for part in parts:
            name, _, value = part.rpartition(" ")
            names.append(name)
            digests[name] = digest(value)
        require(names == UNIT_PARTS, "unexpected unit part names")
        units[uid] = {"def": words[4], "team": int(words[3]), "digest": digest(words[6]), "parts": digests,
                      "pos": [float(v) for v in words[8:11]], "health": float(words[12])}
    return frame, units


def compare_units(a, b):
    """The unit-level part of a comparison, or {} when either file has no unit report."""
    ra, rb = unit_rows(a), unit_rows(b)
    if ra is None or rb is None:
        return {}
    (fa, ua), (fb, ub) = ra, rb
    if fa != fb:
        return {"unit_frames": [fa, fb], "units_compared": False}
    both = sorted(set(ua) & set(ub))
    differ = []
    for uid in both:
        x, y = ua[uid], ub[uid]
        if x["digest"] == y["digest"]:
            continue
        differ.append({"unit": uid, "def": x["def"], "team": x["team"],
                       "parts": [p for p in UNIT_PARTS if x["parts"][p] != y["parts"][p]],
                       "pos": [x["pos"], y["pos"]], "health": [x["health"], y["health"]]})
    return {"unit_frames": [fa, fb], "units_compared": True, "units_only_in_a": sorted(set(ua) - set(ub)),
            "units_only_in_b": sorted(set(ub) - set(ua)), "different_units": differ}


def compare(a, b):
    fa, va = section_row(a)
    fb, vb = section_row(b)
    for key in ("match", "identity", "seed", "frame", "player_out_of_step", "expected", "got"):
        require(a[key] == b[key], "different " + key)
    require(a["this_player"] != b["this_player"], "same player")
    require({a["this_hash"], b["this_hash"]} == {digest(a["expected"]), digest(a["got"])}
            and a["expected"] != a["got"], "reports do not cover both sides of the mismatch")
    require(fa == fb, "different simulation frames")
    changed = [key for key, x, y in zip(SECTIONS, va, vb) if x != y]
    result = {"lockstep_frame": a["frame"], "simulation_frame": fa, "different_sections": changed,
              "localized": bool(changed)}
    result.update(compare_units(a, b))
    return result


def main(paths):
    try:
        require(len(paths) == 2, "provide two desync JSON files")
        docs = []
        for path in paths:
            with open(path, encoding="utf-8") as stream:
                docs.append(json.load(stream, object_pairs_hook=unique))
        print(json.dumps(compare(*docs), sort_keys=True))
        return 1
    except (ValueError, KeyError, OSError, RecursionError) as exc:
        print("Cannot compare:", exc, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
