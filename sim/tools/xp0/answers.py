#!/usr/bin/env python3
"""answers.py NAT.bin DEMO.sdfz [DEMO2.sdfz...]: the native sync log's answers (0x300 marker of
frame f+1 = answer of frame f, as xpcmp.cpp) against each demo's SYNCRESPONSE answers."""
import struct, sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))), "sim/oracle"))
import demo
nat = {}
rec = struct.Struct("<8I")
with open(sys.argv[1], "rb") as f:
    data = f.read(rec.size * 65536)
    while data:
        for kind, value, cs, frame, *_ in rec.iter_unpack(data[: len(data) - len(data) % rec.size]):
            if kind == 0x300 and frame > 0:
                nat[frame - 1] = cs
        data = f.read(rec.size * 65536)
for path in sys.argv[2:]:
    ans = [(fr, cs) for _, fr, cs, _ in demo.sync_responses(demo.load(path))]
    both = [(fr, cs) for fr, cs in ans if fr in nat]
    eq = [fr for fr, cs in both if nat[fr] == cs]
    diff = [fr for fr, cs in both if nat[fr] != cs]
    print(f"{os.path.basename(os.path.dirname(path)) or path}: demo answers {len(ans)}, native has {len(both)}, equal {len(eq)}, first differing {diff[0] if diff else None}, differing {len(diff)} {diff[:10]}")
if os.environ.get("DUMP"):
    with open(os.environ["DUMP"], "w") as f:
        for fr in sorted(k for k in nat if k % 60 == 0): f.write(f"{fr} {nat[fr]:08x}\n")
