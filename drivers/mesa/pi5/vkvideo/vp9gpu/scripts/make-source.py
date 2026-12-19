#!/usr/bin/env python3
"""Writes a deterministic synthetic Y4M test source (no external media):
panning textured background, moving and zooming shapes, sharp edges, fine
noise and a fade, so the encoder uses many intra modes, motion vectors,
transform sizes and filters.
  make-source.py WIDTH HEIGHT FRAMES BITDEPTH OUT.y4m [420|444]
SPDX-License-Identifier: BSD-3-Clause
"""
import math
import random
import struct
import sys

w, h, n, bd = (int(a) for a in sys.argv[1:5])
out = open(sys.argv[5], 'wb')
cs = sys.argv[6] if len(sys.argv) > 6 else '420'
sub = 2 if cs == '420' else 1
cw, ch = (w + sub - 1) // sub, (h + sub - 1) // sub
if cs == '420':
    fmt = 'C420jpeg' if bd == 8 else 'C420p%d XYSCSS=420P%d' % (bd, bd)
else:
    fmt = 'C444' if bd == 8 else 'C444p%d XYSCSS=444P%d' % (bd, bd)
out.write(b'YUV4MPEG2 W%d H%d F30:1 Ip A1:1 %s\n' % (w, h, fmt.encode()))
rnd = random.Random(1234)
noise = [rnd.randint(-6, 6) for _ in range(4096)]
mx = (1 << bd) - 1
sh = bd - 8


def tex(x, y):
    v = 110 + 50 * math.sin(x * 0.07) * math.cos(y * 0.05) + 30 * ((int(x) // 9 + int(y) // 7) & 1)
    return v + 20 * math.sin((x + 2 * y) * 0.31)


for f in range(n):
    px, py = 1.7 * f, 0.9 * f
    shapes = [
        (w * (0.3 + 0.25 * math.sin(f * 0.21)), h * (0.4 + 0.2 * math.cos(f * 0.17)),
         min(w, h) * (0.12 + 0.03 * math.sin(f * 0.3)), 230),
        (w * (0.7 - 0.01 * f), h * 0.6, min(w, h) * 0.18, 40),
    ]
    ybuf = bytearray()
    ubuf = bytearray()
    vbuf = bytearray()
    fade = 1.0 - 0.3 * max(0, f - n * 0.7) / max(1, n * 0.3)
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            v = tex(x + px, y + py)
            for (sx, sy, r, c) in shapes:
                if abs(x - sx) + abs(y - sy) * 0.8 < r:
                    v = c + 10 * math.sin(x * 0.5)
            if (x * 3 + y * 5 + f * 7) % 97 == 0:
                v = 255 - v
            v = v * fade + noise[(x * 31 + y * 17 + f * 13) & 4095]
            row.append(v)
        rows.append(row)
    pack = (lambda v: struct.pack('<H', v)) if bd > 8 else (lambda v: bytes([v]))
    for y in range(h):
        for x in range(w):
            ybuf += pack(max(0, min(mx, int(rows[y][x] * (1 << sh)))))
    for y in range(ch):
        for x in range(cw):
            yy, xx = min(h - 1, sub * y), min(w - 1, sub * x)
            u = 128 + 40 * math.sin((xx + px) * 0.03 + f * 0.1) + (rows[yy][xx] - 128) * 0.2
            v = 128 + 40 * math.cos((yy + py) * 0.04) - (rows[yy][xx] - 128) * 0.15
            ubuf += pack(max(0, min(mx, int(u * (1 << sh)))))
            vbuf += pack(max(0, min(mx, int(v * (1 << sh)))))
    out.write(b'FRAME\n')
    out.write(ybuf)
    out.write(ubuf)
    out.write(vbuf)
out.close()
