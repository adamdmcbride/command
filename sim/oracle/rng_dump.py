#!/usr/bin/env python3
# BAR native simulation tools. GPL v2 or later.
"""Reads the engine's /DumpRNG file (every draw from Recoil's synced random
numbers, frame by frame) and places it on the generator's stream.

  rng_dump.py <oracle_rng.txt> [--start ENGINE_FRAME]
      Prints the seed, where on the stream the dump begins and how many
      generator steps each engine frame took.

Recoil's synced generator is PCG32 (System/GlobalRNG.h). The dump lists each
call as "N=<bound>, R=<result>" (N=0: a raw 32-bit draw) under "frame: K"
lines; the lines after the second "frame: K" belong to engine frame K + 1
(CGame::SimFrame calls DumpRNG before it counts the frame up). A "position"
here is the number of generator steps since the generator was seeded: a
bounded draw takes one step, or more when it rejects (PCG32::bnext).
"""
import re
import sys

MASK = (1 << 64) - 1
MULT = 6364136223846793005
DEF_SEQ = 0xda3e39cb94b95bdb


class PCG32:
    def __init__(self, seed):
        self.val = 0
        self.seq = ((DEF_SEQ << 1) | 1) & MASK
        self.steps = 0
        self.next()
        self.val = (self.val + seed) & MASK
        self.next()
        self.steps = 0

    def next(self):
        old = self.val
        self.val = (old * MULT + self.seq) & MASK
        self.steps += 1
        xsh = (((old >> 18) ^ old) >> 27) & 0xffffffff
        rot = old >> 59
        return ((xsh >> rot) | (xsh << ((-rot) & 31))) & 0xffffffff

    def bnext(self, bound):
        threshold = ((1 << 32) - bound) % bound
        while True:
            r = self.next()
            if r >= threshold:
                return r % bound

    def call(self, n):
        return self.next() if n == 0 else self.bnext(n)

    def clone(self):
        other = PCG32.__new__(PCG32)
        other.val, other.seq, other.steps = self.val, self.seq, self.steps
        return other


def load(path):
    """-> (seed, [(engine frame, [(N, R), ...]), ...]) in file order. The
    first entry holds what was drawn in the rest of the frame the dump was
    asked for on."""
    frames = []
    seed = None
    first = True
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"frame: (-?\d+), seed: (\d+)", line)
        if m:
            k, s = int(m.group(1)), int(m.group(2))
            if seed is None:
                seed = s
            elif s != seed:
                raise SystemExit(f"rng dump: the seed changes at frame {k} ({seed} -> {s}); a gadget called math.randomseed")
            frames.append((k if first else k + 1, []))
            first = False
            continue
        m = re.match(r"N=(\d+), R=(\d+)", line)
        if m and frames:
            frames[-1][1].append((int(m.group(1)), int(m.group(2))))
    return seed, frames


def locate(seed, calls, limit=200_000_000, need=12):
    """The stream position at which `calls` begin, or None."""
    probe = calls[:need]
    if not probe:
        return None
    gen = PCG32(seed)
    n0, r0 = probe[0]
    while gen.steps < limit:
        at = gen.clone()
        if at.call(n0) == r0 and all(at.call(n) == r for n, r in probe[1:]):
            return gen.steps
        gen.next()
    return None


def positions(path):
    """-> (seed, {engine frame: position at the start of that frame}, end
    position). Raises SystemExit when the dump is not on the stream."""
    seed, frames = load(path)
    calls = [c for _, cs in frames for c in cs]
    start = locate(seed, calls)
    if start is None:
        raise SystemExit("rng dump: its draws were not found on the stream of its seed")
    gen = PCG32(seed)
    for _ in range(start):
        gen.next()
    at = {}
    for frame, cs in frames:
        at.setdefault(frame, gen.steps)
        for n, r in cs:
            if gen.call(n) != r:
                raise SystemExit(f"rng dump: frame {frame} leaves the stream (N={n}, R={r})")
    return seed, at, gen.steps


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    seed, at, end = positions(args[0])
    frames = sorted(at)
    print(f"seed {seed}; dump starts at engine frame {frames[0]}, stream position {at[frames[0]]}; ends at position {end}")
    busy = [(f, (at[frames[i + 1]] if i + 1 < len(frames) else end) - at[f]) for i, f in enumerate(frames)]
    busy = [(f, n) for f, n in busy if n]
    print(f"{len(busy)} of {len(frames)} frames draw; first: {busy[:12]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
