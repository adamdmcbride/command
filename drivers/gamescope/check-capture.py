"""Verify the interior of each test quadrant in Gamescope's compositor screen-buffer PNG."""
import hashlib
import json
import sys
from pathlib import Path
from PIL import Image

path = Path(sys.argv[1])
with Image.open(path) as frame:
    rgb = frame.convert("RGB")
if rgb.size != (640, 480):
    raise ValueError(f"unexpected compositor output {rgb.size}")
expected = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)]
for i, color in enumerate(expected):
    left = (i % 2) * 320 + 120
    top = (i // 2) * 240 + 80
    interior = rgb.crop((left, top, left + 80, top + 80))
    if any(max(abs(value - goal) for value, goal in zip(pixel, color)) > 5 for pixel in interior.getdata()):
        raise ValueError(f"wrong sampled colors in quadrant {i}, center pixel {interior.getpixel((40,40))}")
print(json.dumps({"width":640, "height":480, "verified_interior_pixels":4 * 80 * 80,
                  "png_sha256": hashlib.sha256(path.read_bytes()).hexdigest()}))
