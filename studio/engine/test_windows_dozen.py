"""Offline staging controls. Never launch code from the kit."""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch
import hashlib
import os
import windows_dozen as d


class Dozen(TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.source = self.base / "source"
        self.source.mkdir()
        pins = {}
        for name in d.PINS:
            data = name.encode()
            (self.source / name).write_bytes(data)
            pins[name] = hashlib.sha256(data).hexdigest()
        self.assertEqual(set(pins), {"dzn_icd.json", "vulkan_dzn.dll"})
        mock = patch.object(d, "PINS", pins)
        mock.start()
        self.addCleanup(mock.stop)
        self.game = self.base / "game.exe"
        self.game.write_bytes(d.MARKER + b"".join(h.encode() for h in pins.values()))

    def stage(self):
        return d.stage(self.source, self.base, [self.game])

    def test_pair_only_no_replace(self):
        (self.source / "extra.dll").write_bytes(b"extra")
        self.stage()
        self.assertEqual(set(d.PINS), {p.name for p in (self.base / "dzn").iterdir()})
        self.assertRaises(ValueError, self.stage)

    def test_reject_each_bad_input(self):
        for name in d.PINS:
            path = self.source / name
            data = path.read_bytes()
            path.write_bytes(data + b"x")
            self.assertRaises(ValueError, self.stage)
            path.unlink()
            self.assertRaises(ValueError, self.stage)
            if os.name != "nt":
                path.symlink_to(self.game)
                self.assertRaises(ValueError, self.stage)
                path.unlink()
            path.write_bytes(data)
            self.assertFalse((self.base / "dzn").exists())

    def test_legacy_sibling(self):
        legacy = self.base / "sibling.exe"
        legacy.write_bytes(b"legacy")
        self.assertRaises(ValueError, d.stage, self.source, self.base, [self.game, legacy])
        self.assertFalse((self.base / "dzn").exists())

    def test_direct_build_requires_private_destination(self):
        import subprocess
        script = Path(__file__).resolve().parents[1] / "build.sh"
        result = subprocess.run(["bash", str(script), "windows"], env={
            "PATH": os.environ["PATH"], "HOME": str(self.base),
            "COMMAND_WINDOWS_DZN_DIR": str(self.source)
        }, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("private COMMAND_KITS", result.stderr)

    def test_packager_and_runtime_agree(self):
        rust = (d.HEADER.parents[1] / "src/tools/graphics.rs").read_text()
        import re
        rust = rust.split("#[cfg(test)]", 1)[0]
        pairs = dict(re.findall(r'\("([^"]+)", "([a-f0-9]{64})"\)', rust))
        values = re.findall(r'(?:manifest|driver)_sha = "([0-9a-f]{64})"', d.HEADER.read_text())
        self.assertEqual([pairs[k] for k in ("dzn_icd.json", "vulkan_dzn.dll")], values)
