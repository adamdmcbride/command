#!/usr/bin/env python3
"""Compares the line-of-sight rows of a native trace with the oracle's.

  compare_los.py <native.jsonl> <oracle.jsonl> [--shift N] [--json] [--show N]

Rows (written by barsim_run's barsim_run_los.h and by losRows in
barsim_oracle.lua): "lu" per scenario unit (cloaked, position error vector,
the raw losStatus each ally team has for it), "lr" (radar error size per ally
team), "lg" (a grid of map points per ally team: LOS, air LOS, radar,
jammed), "le" (the enter / leave / cloak / seismic call-ins). "la" names the
ally teams; only those both traces have are compared.

The oracle is `shift` frames behind the native trace (oracle frame = native
frame + shift), as in compare_traces.py; without --shift, 0, 1 and 2 are tried
and the one with the fewest differing unit rows is used. Events of the first
line (what happened before the scenario) are not compared. The widget's
numbers are printed by Recoil's Lua with eight digits, so the position error
vector is compared to 2e-7 of its value.
"""
import argparse
import json
from collections import Counter

EVENT_NAMES = ["UnitEnteredLos", "UnitLeftLos", "UnitEnteredRadar", "UnitLeftRadar", "UnitCloaked", "UnitDecloaked", "UnitSeismicPing"]


def load(path):
    frames = {}
    ally = None
    grids = {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            obj = json.loads(line)
            if "f" not in obj or "lu" not in obj:
                continue
            if "la" in obj:
                ally = obj["la"]
            for at, digits in obj.get("lg", []):
                grids[at] = digits
            frames[obj["f"]] = {
                "lu": {row[0]: row[1:] for row in obj["lu"]},
                "lr": obj.get("lr", []),
                "lg": dict(grids),
                "le": [tuple(e) for e in obj.get("le", [])],
            }
    return ally or [], frames


def compare(native, oracle, n_ally, o_ally, shift, show):
    common = [at for at in n_ally if at in o_ally]
    n_col = {at: n_ally.index(at) for at in common}
    o_col = {at: o_ally.index(at) for at in common}
    out = {"shift": shift, "allyTeams": common, "frames": 0}
    unit_rows = unit_diff = 0
    mask_cells = mask_diff = 0
    cloak_diff = err_diff = 0
    first_mask = first_err = first_cloak = None
    examples = []
    radar_rows = radar_diff = 0
    grid_frames = grid_frames_diff = 0
    grid_points = grid_points_diff = 0
    first_grid = None
    grid_bits = Counter()
    n_events, o_events = Counter(), Counter()
    for f in sorted(native):
        if (f + shift) not in oracle:
            continue
        n, o = native[f], oracle[f + shift]
        out["frames"] += 1
        for index, nrow in n["lu"].items():
            orow = o["lu"].get(index)
            if orow is None:
                continue
            unit_rows += 1
            bad = False
            if nrow[0] != orow[0]:
                cloak_diff += 1
                bad = True
                first_cloak = f if first_cloak is None else first_cloak
            if any(abs(x - y) > 1e-8 + 2e-7 * abs(y) for x, y in zip(nrow[1:4], orow[1:4])):
                err_diff += 1
                bad = True
                first_err = f if first_err is None else first_err
            for at in common:
                mask_cells += 1
                a, b = nrow[4 + n_col[at]], orow[4 + o_col[at]]
                if a != b:
                    mask_diff += 1
                    bad = True
                    first_mask = f if first_mask is None else first_mask
                    if len(examples) < show:
                        examples.append({"frame": f, "unit": index, "allyTeam": at, "native": a, "oracle": b})
            unit_diff += bad
        for at in common:
            if n_col[at] < len(n["lr"]) and o_col[at] < len(o["lr"]):
                radar_rows += 1
                radar_diff += abs(n["lr"][n_col[at]] - o["lr"][o_col[at]]) > 1e-6 * abs(o["lr"][o_col[at]])
            a, b = n["lg"].get(at), o["lg"].get(at)
            if a is None or b is None:
                continue
            grid_frames += 1
            grid_points += min(len(a), len(b))
            if a != b:
                grid_frames_diff += 1
                first_grid = f if first_grid is None else first_grid
                for x, y in zip(a, b):
                    if x != y:
                        grid_points_diff += 1
                        grid_bits[int(x, 16) ^ int(y, 16)] += 1
                if len(a) != len(b):
                    grid_points_diff += abs(len(a) - len(b))
        if f > 0:
            for e in n["le"]:
                if len(e) == 3 and (e[2] in common or e[2] < 0):
                    n_events[(f,) + e] += 1
            for e in o["le"]:
                if len(e) == 3 and (e[2] in common or e[2] < 0):
                    o_events[(f,) + e] += 1
    # BAR's widget handler does not hand a widget the ally team of a LOS
    # call-in: the oracle's events then carry -2 (or, in recordings made
    # before that was noticed, the spectator's own ally team throughout) and
    # are compared without it
    o_ats = {e[3] for e in o_events if e[1] < 4}
    if o_ats and (o_ats == {-2} or (len(o_ats) == 1 and len({e[3] for e in n_events if e[1] < 4}) > 1)):
        strip = lambda c: Counter({(e[0], e[1], e[2], -2 if e[1] < 4 else e[3]): 0 for e in c}) + Counter(
            (e[0], e[1], e[2], -2 if e[1] < 4 else e[3]) for e in c.elements())
        n_events, o_events = strip(n_events), strip(o_events)
        out["events_without_ally_team"] = True
    only_n = sorted((n_events - o_events).elements())
    only_o = sorted((o_events - n_events).elements())
    out.update({
        "unit_rows": unit_rows, "unit_rows_differing": unit_diff,
        "los_states": mask_cells, "los_states_differing": mask_diff, "first_los_state_difference": first_mask,
        "cloak_differing": cloak_diff, "first_cloak_difference": first_cloak,
        "pos_error_differing": err_diff, "first_pos_error_difference": first_err,
        "radar_error_rows": radar_rows, "radar_error_differing": radar_diff,
        "grid_frames": grid_frames, "grid_frames_differing": grid_frames_diff, "grid_points": grid_points,
        "grid_points_differing": grid_points_diff, "first_grid_difference": first_grid,
        "grid_bits_differing": {str(k): v for k, v in sorted(grid_bits.items())},
        "events_native": sum(n_events.values()), "events_oracle": sum(o_events.values()),
        "events_by_type_native": {EVENT_NAMES[t]: c for t, c in sorted(Counter(e[1] for e in n_events.elements()).items())},
        "events_by_type_oracle": {EVENT_NAMES[t]: c for t, c in sorted(Counter(e[1] for e in o_events.elements()).items())},
        "events_only_native": len(only_n), "events_only_oracle": len(only_o),
        "examples": examples,
        "event_examples": {"only_native": only_n[:show], "only_oracle": only_o[:show]},
    })
    return out


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("native")
    parser.add_argument("oracle")
    parser.add_argument("--shift", type=int)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--show", type=int, default=6)
    args = parser.parse_args()
    n_ally, native = load(args.native)
    o_ally, oracle = load(args.oracle)
    if not native or not oracle:
        raise SystemExit("no line-of-sight rows in %s" % (args.native if not native else args.oracle))
    shifts = [args.shift] if args.shift is not None else [0, 1, 2]
    best = min((compare(native, oracle, n_ally, o_ally, s, args.show) for s in shifts),
               key=lambda r: (r["unit_rows_differing"] + r["grid_frames_differing"], abs(r["shift"] - 1)))
    if args.json:
        print(json.dumps(best))
        return
    r = best
    print(f"line of sight: shift {r['shift']}, ally teams {r['allyTeams']}, {r['frames']} frames")
    print(f"  losStatus (unit x ally team): {r['los_states_differing']} / {r['los_states']} differ"
          + (f", first at frame {r['first_los_state_difference']}" if r["first_los_state_difference"] is not None else ""))
    print(f"  cloak state: {r['cloak_differing']} / {r['unit_rows']} differ"
          + (f", first at frame {r['first_cloak_difference']}" if r["first_cloak_difference"] is not None else ""))
    print(f"  position error vector: {r['pos_error_differing']} / {r['unit_rows']} differ"
          + (f", first at frame {r['first_pos_error_difference']}" if r["first_pos_error_difference"] is not None else ""))
    print(f"  radar error size: {r['radar_error_differing']} / {r['radar_error_rows']} differ")
    print(f"  grid: {r['grid_frames_differing']} / {r['grid_frames']} (frame x ally team) differ, {r['grid_points_differing']} / {r['grid_points']} points"
          + (f", first at frame {r['first_grid_difference']}, bits {r['grid_bits_differing']}" if r["first_grid_difference"] is not None else ""))
    print(f"  events: native {r['events_native']} {r['events_by_type_native']}, oracle {r['events_oracle']} {r['events_by_type_oracle']}; "
          f"only native {r['events_only_native']}, only oracle {r['events_only_oracle']}")
    for e in r["examples"]:
        print(f"    frame {e['frame']} unit {e['unit']} ally team {e['allyTeam']}: native {e['native']} oracle {e['oracle']}")
    for side in ("only_native", "only_oracle"):
        for e in r["event_examples"][side]:
            print(f"    {side}: frame {e[0]} {EVENT_NAMES[e[1]]} unit {e[2]} ally team {e[3]}")


if __name__ == "__main__":
    main()
