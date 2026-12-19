#!/usr/bin/env python3
"""Compares unit piece transforms between a native trace and an oracle trace.

  compare_pieces.py <native.jsonl> <oracle.jsonl> [--shift N] [--threshold 1e-3] [--json]

Both traces carry a "pc" record per frame (scenario "pieces": true): for each
unit, 12 numbers per model piece - the three rotation rows and the position of
the piece's model-space matrix, as Spring.GetUnitPieceMatrix reports it.

The oracle widget sees a frame's result one frame late, so its frame f + shift
is compared with the native frame f. The shift is taken from the unit
positions (the same rule compare_traces.py uses), never from the pieces.

Per unit: the worst rotation-entry difference (matrix entries are in [-1, 1]),
the worst position difference in elmos, on which frame and piece, and the
first frame on which any piece differs by more than the threshold. Exit code 1
when any unit exceeds it. Standard library only.
"""
import argparse
import json
import sys


def load(path):
    header = None
    frames = {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            row = json.loads(line)
            if header is None:
                header = row
                continue
            frames[row["f"]] = row
    return header, frames


def unit_pos(frames, f):
    return {u[0]: u[3:6] for u in frames.get(f, {}).get("u", [])}


def position_error(native, oracle, shift):
    worst, n = 0.0, 0
    for f in native:
        a, b = unit_pos(native, f), unit_pos(oracle, f + shift)
        for unit, p in a.items():
            if unit in b:
                worst = max(worst, max(abs(x - y) for x, y in zip(p, b[unit])))
                n += 1
    return worst if n else float("inf")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("native")
    parser.add_argument("oracle")
    parser.add_argument("--shift", type=int, help="oracle frame = native frame + shift (default: from unit positions)")
    parser.add_argument("--threshold", type=float, default=1e-3)
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()

    _, native = load(args.native)
    oheader, oracle = load(args.oracle)
    if args.shift is not None:
        shift = args.shift
    else:
        shift = min((0, 1, 2), key=lambda s: position_error(native, oracle, s))
    info = oheader.get("pieces") or []

    report = {"shift": shift, "threshold": args.threshold, "units": {}}
    failed = False
    for f in sorted(native):
        if (f + shift) not in oracle:
            continue
        a = {u: m for u, m in native[f].get("pc", [])}
        b = {u: m for u, m in oracle[f + shift].get("pc", [])}
        for unit in sorted(set(a) | set(b)):
            entry = report["units"].setdefault(unit, {
                "script": (info[unit].get("script") if unit < len(info) else None),
                "pieces": None, "frames": 0, "worst_rot": 0.0, "worst_rot_at": None, "worst_pos": 0.0, "worst_pos_at": None,
                "first_divergence": None, "frames_over_threshold": 0, "problem": None})
            if unit not in a or unit not in b:
                entry["problem"] = "missing in the %s trace" % ("native" if unit not in a else "oracle")
                continue
            ma, mb = a[unit], b[unit]
            if len(ma) != len(mb) or len(ma) % 12:
                entry["problem"] = "piece counts differ: native %d, oracle %d" % (len(ma) // 12, len(mb) // 12)
                continue
            names = info[unit].get("names", []) if unit < len(info) else []
            entry["pieces"] = len(ma) // 12
            entry["frames"] += 1
            over = False
            for p in range(len(ma) // 12):
                name = names[p] if p < len(names) else str(p)
                rot = max(abs(ma[p * 12 + i] - mb[p * 12 + i]) for i in range(9))
                pos = max(abs(ma[p * 12 + i] - mb[p * 12 + i]) for i in range(9, 12))
                if rot > entry["worst_rot"]:
                    entry["worst_rot"], entry["worst_rot_at"] = rot, [f, name]
                if pos > entry["worst_pos"]:
                    entry["worst_pos"], entry["worst_pos_at"] = pos, [f, name]
                if rot > args.threshold or pos > args.threshold:
                    over = True
                    if entry["first_divergence"] is None:
                        entry["first_divergence"] = {"frame": f, "piece": name, "rot": rot, "pos": pos}
            entry["frames_over_threshold"] += over

    for unit, entry in report["units"].items():
        if entry["problem"] or entry["first_divergence"] or not entry["frames"]:
            failed = True
    if not report["units"]:
        failed = True

    if args.json:
        print(json.dumps(report, indent=1))
    else:
        print(f"shift {shift} (oracle frame = native frame + shift), threshold {args.threshold:g}")
        if not report["units"]:
            print("no piece records in common: was the scenario recorded with \"pieces\": true?")
        for unit, e in sorted(report["units"].items()):
            if e["problem"]:
                print(f"unit {unit} ({e['script']}): {e['problem']}")
                continue
            line = (f"unit {unit} ({e['script']}): {e['pieces']} pieces, {e['frames']} frames, "
                    f"worst rotation entry {e['worst_rot']:.3g} at {e['worst_rot_at']}, worst position {e['worst_pos']:.3g} elmos at {e['worst_pos_at']}")
            if e["first_divergence"]:
                d = e["first_divergence"]
                line += (f"; FIRST DIVERGENCE frame {d['frame']} piece {d['piece']} (rot {d['rot']:.3g}, pos {d['pos']:.3g}), "
                         f"{e['frames_over_threshold']} frames over the threshold")
            else:
                line += "; no divergence"
            print(line)
        print("PIECES_FAIL" if failed else "PIECES_PASS")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
