#!/usr/bin/env python3
"""Rewrites general_profile_idc (and sets its compatibility flag) in the VPS and SPS of an Annex B
HEVC stream. Used to make a Main Still Picture test clip (profile 3) from a one-picture Main
stream, which x265 cannot write (its "mainstillpicture" profile comes out as RExt Main Intra).
A single intra picture of Main is a valid Main Still Picture bitstream apart from the profile.
  hevc-set-profile.py IN OUT PROFILE_IDC"""
import sys


def nals(data):
    i, starts = 0, []
    while True:
        j = data.find(b'\x00\x00\x01', i)
        if j < 0:
            break
        starts.append(j + 3)
        i = j + 3
    for k, s in enumerate(starts):
        e = starts[k + 1] - 3 if k + 1 < len(starts) else len(data)
        while k + 1 < len(starts) and e > s and data[e - 1] == 0:
            e -= 1
        yield s, e


def unescape(b):
    out, z = bytearray(), 0
    for x in b:
        if z >= 2 and x == 3:
            z = 0
            continue
        out.append(x)
        z = z + 1 if x == 0 else 0
    return out


def escape(b):
    out, z = bytearray(), 0
    for x in b:
        if z >= 2 and x <= 3:
            out.append(3)
            z = 0
        out.append(x)
        z = z + 1 if x == 0 else 0
    return out


def setbits(buf, pos, n, v):
    for k in range(n):
        bit = (v >> (n - 1 - k)) & 1
        byte, off = divmod(pos + k, 8)
        if bit:
            buf[byte] |= 0x80 >> off
        else:
            buf[byte] &= ~(0x80 >> off) & 0xff


def main():
    src, dst, idc = sys.argv[1], sys.argv[2], int(sys.argv[3])
    data = open(src, 'rb').read()
    out, last, changed = bytearray(), 0, 0
    for s, e in nals(data):
        t = (data[s] >> 1) & 0x3f
        if t not in (32, 33):
            continue
        rbsp = unescape(data[s:e])
        ptl = 16 + (32 if t == 32 else 8)  # NAL header, then the VPS or SPS fields before the PTL
        setbits(rbsp, ptl + 3, 5, idc)      # general_profile_idc
        setbits(rbsp, ptl + 8 + idc, 1, 1)  # general_profile_compatibility_flag[idc]
        out += data[last:s] + escape(rbsp)
        last = e
        changed += 1
    out += data[last:]
    open(dst, 'wb').write(out)
    print(f"rewrote {changed} parameter sets to profile {idc}")


main()
