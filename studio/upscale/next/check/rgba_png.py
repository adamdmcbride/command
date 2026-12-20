#!/usr/bin/env python3
"""rgba8 raw <-> PNG, standard library only (checking pictures; not part of a game build).
  rgba_png.py topng IN.rgba W H OUT.png
  rgba_png.py toraw IN.png OUT.rgba        (8-bit RGB or RGBA, not interlaced; prints W H)
  rgba_png.py crop IN.rgba W H X Y CW CH SCALE OUT.png   (a crop, enlarged SCALE times by repetition)
"""
import struct, sys, zlib


def write_png(path, w, h, rgba):
    rows = b"".join(b"\0" + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def read_png(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos, idat, w = 8, b"", 0
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", body)
            assert depth == 8 and ctype in (2, 6) and inter == 0, (depth, ctype, inter)
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    bpp = 4 if ctype == 6 else 3
    raw = zlib.decompress(idat)
    stride = w * bpp
    out = bytearray(h * stride)
    prev = bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    if bpp == 3:
        rgba = bytearray(w * h * 4)
        rgba[0::4], rgba[1::4], rgba[2::4] = out[0::3], out[1::3], out[2::3]
        rgba[3::4] = b"\xff" * (w * h)
        out = rgba
    return w, h, bytes(out)


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[0] == "topng":
        w, h = int(a[2]), int(a[3])
        write_png(a[4], w, h, open(a[1], "rb").read())
    elif a[0] == "toraw":
        w, h, rgba = read_png(a[1])
        open(a[2], "wb").write(rgba)
        print(w, h)
    elif a[0] == "crop":
        w, h, x0, y0, cw, ch, s = map(int, a[2:9])
        src = open(a[1], "rb").read()
        out = bytearray()
        for y in range(ch):
            line = bytearray()
            for x in range(cw):
                i = ((y0 + y) * w + x0 + x) * 4
                line += src[i:i + 4] * s
            out += bytes(line) * s
        write_png(a[9], cw * s, ch * s, bytes(out))
    else:
        sys.exit(__doc__)
