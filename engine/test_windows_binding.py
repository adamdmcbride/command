"""Run with Git for Windows, GODOT_CPP and GODOT_API set to the pinned inputs."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import windows_binding as binding


@unittest.skipUnless(os.environ.get("GODOT_CPP") and os.environ.get("GODOT_API"),
                     "supply the pinned godot-cpp and extension API")
class Binding(unittest.TestCase):
    def test_stage_and_refuse_drift(self):
        src, api = (Path(os.environ[k]) for k in ("GODOT_CPP", "GODOT_API"))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            dest = root / "stage"
            binding.prepare(src, api, dest)
            binding.prepare(src, api, dest)
            self.assertEqual(binding.digest(dest), binding.PATCHED)
            with self.assertRaisesRegex(ValueError, "unrecognized"):
                binding.prepare(dest, api, root / "second")
            with self.assertRaisesRegex(ValueError, "inside dependency"):
                binding.prepare(src, api, src / "nested")
            damaged = dest / "src/godot.cpp"
            damaged.write_bytes(b"drift")
            with self.assertRaisesRegex(ValueError, "changed binding"):
                binding.prepare(src, api, dest)
            self.assertEqual(damaged.read_bytes(), b"drift")
            with self.assertRaisesRegex(ValueError, "extension API"):
                binding.prepare(src, damaged, root / "second")
            with patch.object(binding, "PATCH", damaged):
                with self.assertRaisesRegex(ValueError, "class-name patch"):
                    binding.prepare(src, api, root / "second")
            with patch.object(binding, "PATCHED", "wrong"):
                with self.assertRaisesRegex(ValueError, "unexpected patched"):
                    binding.prepare(src, api, root / "second")
            self.assertFalse((root / "second").exists())
            self.assertEqual(binding.digest(src), binding.SOURCE)


if __name__ == "__main__":
    unittest.main()
