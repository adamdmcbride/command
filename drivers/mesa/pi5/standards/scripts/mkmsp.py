#!/usr/bin/env python3
# Rewrites an x265 Main intra single-picture stream (Annex B) into Main Still Picture: general_profile_idc 3
# and the matching compatibility flag in the VPS and SPS profile_tier_level. The picture data is unchanged,
# which is valid because one Main intra picture already meets the Main Still Picture constraints.
import sys
d = bytearray(open(sys.argv[1], "rb").read())
i = 0; done = 0
while True:
    j = d.find(b"\x00\x00\x01", i)
    if j < 0: break
    h = j + 3; t = (d[h] >> 1) & 0x3f
    if t in (32, 33):
        p = h + 2 + (4 if t == 32 else 1)   # first profile_tier_level byte
        assert d[p] & 0x1f == 1, "expected Main"
        d[p] = (d[p] & 0xe0) | 3
        d[p + 1] |= 0x10                    # general_profile_compatibility_flag[3]
        done += 1
    i = h
assert done == 2, done
open(sys.argv[2], "wb").write(d)
