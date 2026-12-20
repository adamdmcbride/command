#!/usr/bin/env python3
# crop.py A.rgba B.rgba W H X Y OUT.ppm : A, B and |A-B| x 8 side by side, 64x64 at 4x, around X,Y (rgba8 dumps).
import sys
a, b = open(sys.argv[1], 'rb').read(), open(sys.argv[2], 'rb').read()
w, h, x, y = map(int, sys.argv[3:7])
x0, y0 = min(max(x - 32, 0), w - 64), min(max(y - 32, 0), h - 64)
rows = []
for j in range(64):
    row = bytearray()
    for img in (0, 1, 2):
        for i in range(64):
            p = ((y0 + j) * w + x0 + i) * 4
            if img == 0: px = a[p:p + 3]
            elif img == 1: px = b[p:p + 3]
            else: px = bytes(min(255, abs(a[p + c] - b[p + c]) * 8) for c in range(3))
            row += bytes(px) * 4
    rows += [row] * 4
with open(sys.argv[7], 'wb') as f:
    f.write(b'P6 %d %d 255\n' % (64 * 3 * 4, 64 * 4)); [f.write(r) for r in rows]
