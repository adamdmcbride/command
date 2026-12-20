#!/usr/bin/env python3
# cmp.py REF TEST rgba8|rgba16f W H : max / mean error in 8-bit steps (RGB), PSNR, pixels over 1 and 2 steps.
import array, math, struct, sys
a, b, fmt, w, h = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), int(sys.argv[5])
def load(p):
    d = open(p, 'rb').read()
    if fmt == 'rgba8': return [x / 255.0 for x in d]
    return list(struct.unpack('<%de' % (len(d) // 2), d))
x, y = load(a), load(b)
mx = s = s2 = 0.0; o1 = o2 = 0; worst = 0
for i in range(0, w * h * 4, 4):
    e = max(abs(x[i + c] - y[i + c]) for c in range(3)) * 255.0
    for c in range(3):
        d = (x[i + c] - y[i + c]); s += abs(d); s2 += d * d
    if e > mx: mx, worst = e, i // 4
    o1 += e > 1; o2 += e > 2
n = w * h * 3
psnr = float('inf') if s2 == 0 else 10 * math.log10(n / s2)
print('CMP max=%.3f mean=%.4f psnr=%.1f px_over1=%d px_over2=%d worst=%d,%d' % (mx, s / n * 255, psnr, o1, o2, worst % w, worst // w))
