"""Exercise Studio asset packaging offline. No runtime or transcoder required."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from etc2_rgba import bake


class Assets(unittest.TestCase):
    def test_pine(self):
        script = Path(__file__).resolve().parents[1] / "tests/tree/make.py"
        with tempfile.TemporaryDirectory() as home:
            def generate(name, *args):
                folder = Path(home) / name
                subprocess.run([sys.executable, "-B", script, folder, *args], check=True, timeout=20)
                manifest = json.loads((folder / "tree.json").read_text())
                for entry in manifest["variants"].values():
                    data = (folder / entry["path"].removeprefix("res://")).read_bytes()
                    self.assertEqual(entry["sha256"], hashlib.sha256(data).hexdigest())
                    self.assertEqual(entry["bytes"], len(data))
                return manifest
            full = generate("full")
            base = generate("base", "--base")
            self.assertEqual(full, generate("again"))
            for key in ("id", "source_sha256", "bounds", "pivot", "units", "fallback"):
                self.assertEqual(base[key], full[key])
            self.assertEqual(set(full["variants"]), {"base", "near", "far"})
            self.assertEqual(base["variants"], {"base": full["variants"]["base"]})
            self.assertLess(full["variants"]["base"]["triangles"], full["variants"]["near"]["triangles"])

    def test_atlas_integrity(self):
        atlas = bytearray(180)
        atlas[:12] = b"\xabKTX 20\xbb\r\n\x1a\n"
        struct.pack_into("<10I", atlas, 12, 0, 1, 4, 4, 0, 0, 1, 3, 0, 152)
        atlas[164:167:2] = bytes([166, 1])
        digest = hashlib.sha256(atlas).hexdigest()
        header = b"\xabKTX 11\xbb\r\n\x1a\n" + struct.pack(
            "<13I", 0x04030201, 0, 1, 0, 0x9278, 0x1908, 4, 4, 0, 0, 1, 3, 0)
        payload = header + 3 * (struct.pack("<I", 16) + bytes(16))
        with tempfile.TemporaryDirectory() as home:
            source = Path(home) / "atlas.ktx2"
            source.write_bytes(atlas)
            with patch("etc2_rgba.subprocess.run") as run:
                with self.assertRaisesRegex(ValueError, "digest"):
                    bake(source, "0" * 64)
                run.assert_not_called()
                def emit(argv, *, cwd, **kwargs):
                    self.assertEqual(argv[0], "basisu")
                    (Path(cwd) / "atlas_transcoded_ETC2_RGBA_layer_0000.ktx").write_bytes(result)
                run.side_effect = emit
                for result in (b"", header, payload[:-1], payload + b"x", payload[:64] + bytes(60)):
                    with self.assertRaises(ValueError):
                        bake(source, digest)
                result = payload
                data, info = bake(source, digest)
                self.assertEqual((data, info["levels"], info["format"]), (payload, 3, "ETC2_RGBA8"))


if __name__ == "__main__":
    unittest.main()
