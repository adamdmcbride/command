"""Generate a tiny independent Godot project. No editor, GPU or external assets."""
import hashlib
import json
import math
from pathlib import Path
import shutil
import struct
import sys
import zlib

# Ground height, radius, crown height, tip radius, sun and shadow colours.
PINE = [
    (0, 0.16, 3.6, 0.06, "af7144", "63412e"),
    (0.85, 1.5, 3.65, 0, "368467", "164636"),
    (1.95, 1.22, 4.45, 0, "439974", "205540"),
    (3.05, 0.94, 5.25, 0, "58aa77", "296149"),
    (4.12, 0.64, 6, 0, "83bc76", "397453"),
]


def triangles(sides):
    for y, r, top, tip, sun, shade in PINE:
        def point(i, radius, height):
            angle = math.tau * i / sides
            return [round(radius * math.cos(angle), 5), height, round(radius * math.sin(angle), 5)]

        def rim(i):
            if sides > 4 and i % 2 and not tip:
                return point(i, r * 0.78, y + 0.18)
            return point(i, r, y)

        for i in range(sides):
            a, b = rim(i), rim(i + 1)
            c, d = point(i, tip, top), point(i + 1, tip, top)
            light = (1 + math.sin(math.tau * (i + 0.5) / sides - 0.85)) / 2
            color = [round(l * light + s * (1 - light)) for l, s in zip(bytes.fromhex(sun), bytes.fromhex(shade))]
            yield [a, b, c, color]
            if tip:
                yield [b, d, c, color]
            yield [b, a, [0, y, 0], list(bytes.fromhex(shade))]


def bake(mesh):
    # Orthographic view from +Z. Sample triangle depth at each pixel centre.
    width, height = 96, 192
    pixels = bytearray(width * height * 4)
    depth = [-math.inf] * (width * height)
    for a, b, c, rgb in mesh:
        (x, y, z), (u, v, w), (s, t, r) = [((i + 1.5) * 32, (6 - j) * 32, k) for i, j, k in (a, b, c)]
        det = (v - t) * (x - s) + (s - u) * (y - t)
        if not det:
            continue
        for j in range(int(min(y, v, t)), math.ceil(max(y, v, t))):
            for i in range(int(min(x, u, s)), math.ceil(max(x, u, s))):
                dx, dy = i + 0.5 - s, j + 0.5 - t
                p = ((v - t) * dx + (s - u) * dy) / det
                q = ((t - y) * dx + (x - s) * dy) / det
                f = 1 - p - q
                index = j * width + i
                distance = p * z + q * w + f * r
                if min(p, q, f) >= -1e-8 and distance > depth[index]:
                    depth[index] = distance
                    pixels[4 * index:4 * index + 4] = bytes(rgb + [255])

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    stride = width * 4
    rows = b"".join(b"\0" + pixels[i:i + stride] for i in range(0, len(pixels), stride))
    header = struct.pack(">2I5B", width, height, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b"")


def encode(value):
    return json.dumps(value, separators=(",", ":")).encode()


def make(folder, full):
    folder.mkdir(parents=True)
    for name in ("main.gd", "main.tscn", "project.godot"):
        shutil.copyfile(Path(__file__).with_name(name), folder / name)
    variants = {}

    def add(key, name, data, **facts):
        (folder / name).write_bytes(data)
        variants[key] = dict(path="res://" + name, bytes=len(data), sha256=hashlib.sha256(data).hexdigest(), **facts)

    for key, sides in [("base", 4), ("near", 16)]:
        mesh = list(triangles(sides))
        points = [p for face in mesh for p in face[:3]]
        bounds = [[fn(axis) for axis in zip(*points)] for fn in (min, max)]
        assert bounds == [[-1.5, 0, -1.5], [1.5, 6, 1.5]]
        add(key, key + ".json", encode(mesh), triangles=len(mesh), format="xyz-rgb8")
        if not full:
            break
        if key == "near":
            add("far", "far.png", bake(mesh), format="rgba8", pixels=[96, 192], view="+Z")
    manifest = dict(schema=1, id="studio.pine.01", source="Original Studio fixture, make.py PINE",
                    source_sha256=hashlib.sha256(encode(PINE)).hexdigest(), units="m", pivot=[0, 0, 0],
                    bounds=bounds, fallback="base", variants=variants)
    (folder / "tree.json").write_bytes(encode(manifest))


if __name__ == "__main__":
    make(Path(sys.argv[1]), "--base" not in sys.argv)
