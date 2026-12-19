"""Verify both RGBA8 paths against the CPU reference for the laboratory's 64x64 tile shader."""
import hashlib
import json
from pathlib import Path
import sys

def color(value):
    quantized = round(min(1, value / 32) * 255) / 255
    return round(quantized / (1 + quantized) * 255)

expected = bytes(channel for y in range(64) for x in range(64)
                 for channel in (color(x & 63), color(y & 31), color((3 * x + y) & 127), 255))
root = Path(sys.argv[1])
for name in ("sampled.rgba", "local.rgba"):
    data = (root / name).read_bytes()
    if data != expected:
        raise ValueError(f"{name} disagrees with the CPU reference")
print(json.dumps({"width": 64, "height": 64, "verified_bytes_per_path": len(expected),
                  "distinct_rgba_values": len(set(zip(*[iter(expected)] * 4))),
                  "cpu_rgba_sha256": hashlib.sha256(expected).hexdigest()}, indent=2))
