import struct
import tempfile
from pathlib import Path
import unittest
from sky_publication import verify_failure, verify_success


class Publication(unittest.TestCase):
    def test_sky(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            folder = root / "build"
            folder.mkdir()
            pack = folder / "Skirmish.pck"
            reason = "res://main.tscn needs res://sky.svg: restore the texture"
            verify_failure(1, reason, root)
            for code, text in [(0, reason), (1, "other error")]:
                with self.assertRaises(ValueError):
                    verify_failure(code, text, root)
            pack.touch()
            with self.assertRaises(ValueError):
                verify_failure(1, reason, root)
            target = ".godot/imported/sky.svg-123.ctex"
            entries = {"main.tscn": b'[ext_resource type="Texture2D" path="res://sky.svg" id="2"]',
                       "sky.svg.import": b'[remap]\npath.etc2="res://.godot/imported/sky.svg-123.ctex"\n'}
            for data in [None, b"", b"cooked"]:
                if data is not None:
                    entries[target] = data
                # Minimal synthetic directory and offsets for the existing Pck reader.
                payload = bytearray()
                index = bytearray(struct.pack("<I", len(entries)))
                for key, body in entries.items():
                    name = key.encode()
                    index += struct.pack("<I", len(name)) + name
                    index += struct.pack("<QQ", len(payload), len(body)) + bytes(20)
                    payload += body
                header = struct.pack("<4s5IQQ", b"GDPC", 3, 4, 8, 0, 2, 40, 40 + len(payload))
                pack.write_bytes(header + payload + index)
                if data:
                    self.assertEqual(verify_success(pack), "res://" + target)
                else:
                    with self.assertRaises(ValueError):
                        verify_success(pack)


if __name__ == "__main__":
    unittest.main()
