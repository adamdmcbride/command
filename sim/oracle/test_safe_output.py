"""VFS-WIPE: an exporter never clears another tree through a link (safe_output.py)."""
import os
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import safe_output  # noqa: E402
import export_lua_vfs  # noqa: E402
import export_variant  # noqa: E402


class SafeOutputTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(os.path.realpath(self.tmp.name))
        # the shared data's stand-in, and a second tree that links to it
        self.shared = root / "shared/sim/data.nosync"
        for part in ("base", "game", "map"):
            (self.shared / "vfs" / part / "inner").mkdir(parents=True)
            (self.shared / "vfs" / part / ".vfs_index").write_text("index\n")
            (self.shared / "vfs" / part / "inner/file.lua").write_text("-- %s\n" % part)
        self.other = root / "worktree/sim"
        self.other.mkdir(parents=True)
        (self.other / "data.nosync").symlink_to(self.shared)
        self.before = self.listing()

    def listing(self):
        return sorted(str(p.relative_to(self.shared)) for p in self.shared.rglob("*"))

    def test_path_through_a_link_refused(self):
        with self.assertRaises(SystemExit) as said:
            safe_output.clear(self.other / "data.nosync/vfs/game")
        self.assertIn("is a link to", str(said.exception))
        self.assertEqual(self.listing(), self.before)

    def test_link_itself_removed_alone(self):
        link = self.other / "game_link"
        link.symlink_to(self.shared / "vfs/game")
        safe_output.clear(link)
        self.assertFalse(os.path.lexists(link))
        self.assertEqual(self.listing(), self.before)

    def test_real_folder_removed(self):
        own = self.other / "own/vfs/game"
        (own / "deeper").mkdir(parents=True)
        (own / ".vfs_index").write_text("x")
        (own / "to_shared").symlink_to(self.shared / "vfs")      # (a link inside: rmtree unlinks it)
        safe_output.clear(own)
        self.assertFalse(own.exists())
        self.assertEqual(self.listing(), self.before)

    def test_export_lua_vfs_refuses_a_linked_out(self):
        for export in (lambda out: export_lua_vfs.export_base(out), lambda out: export_lua_vfs.export_map("none.sd7", out)):
            with self.assertRaises(SystemExit):
                export(str(self.other / "data.nosync/vfs"))
        self.assertEqual(self.listing(), self.before)

    def test_export_variant_overlay(self):
        folder = self.other / "faction.sdd"
        (folder / "units").mkdir(parents=True)
        (folder / "units/own.lua").write_text("-- own\n")
        with self.assertRaises(SystemExit):
            export_variant.game_overlay(str(self.shared / "vfs/game"), str(folder), str(self.other / "data.nosync/variants/v/game"))
        out = self.other / "overlay"
        out.symlink_to(self.shared / "vfs/game")                  # (a link where the overlay goes: the link alone)
        export_variant.game_overlay(str(self.shared / "vfs/game"), str(folder), str(out))
        self.assertTrue(out.is_dir() and not out.is_symlink() and (out / "units/own.lua").exists())
        self.assertEqual(self.listing(), self.before)


if __name__ == "__main__":
    unittest.main()
