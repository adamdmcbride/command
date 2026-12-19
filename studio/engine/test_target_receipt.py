import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from target_receipt import TARGETS, flags, match


class Receipt(unittest.TestCase):
    def test_cpu_scope(self):
        host = TARGETS["mac"]
        for target in TARGETS.values():
            self.assertEqual(flags(target, "portable", host), [])
            if target != host:
                with self.assertRaises(ValueError):
                    flags(target, "host", host)
            if target != TARGETS["pi"]:
                with self.assertRaises(ValueError):
                    flags(target, "pi5", host)
        self.assertIn("target-feature=-dpb", flags(TARGETS["pi"], "pi5", host))

    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.out = Path(folder.name)
        (self.out/"deps").mkdir()
        self.artifact = self.out/"libcommand.a"
        self.artifact.write_bytes(b"actual")

    def make(self, tag, content, options):
        parent = self.out/".fingerprint"/("command-"+tag)
        parent.mkdir(parents=True)
        (parent/"lib-command.json").write_text(json.dumps(
            dict(rustflags=options, profile=1, rustc=2, compile_kind=3)))
        (self.out/"deps"/("libcommand-"+tag+".a")).write_bytes(content)

    def test_stale_and_wrong_flags(self):
        self.make("aa", b"actual", [])
        self.make("bb", b"oldold", ["-C", "target-cpu=native"])
        self.assertIn("command-aa", match(self.out,self.artifact,[])["fingerprint"])
        with self.assertRaises(ValueError):
            match(self.out,self.artifact,["-C","target-cpu=native"])

    def test_missing_and_duplicate(self):
        with self.assertRaises(ValueError):
            match(self.out,self.artifact,[])
        for tag in ["a", "b"]:
            self.make(tag,b"actual",[])
        with self.assertRaises(ValueError):
            match(self.out,self.artifact,[])

    def test_library_mismatch(self):
        self.make("aa", b"actual", ["-C","target-cpu=native"])
        (self.out/".fingerprint/command-aa/lib-command").write_text("0100000000000000")
        folder = self.out/".fingerprint/command-bb"
        folder.mkdir()
        (folder/"bin-command-tools.json").write_text(json.dumps(dict(
            rustflags=[], profile=1, rustc=2, compile_kind=3, deps=[[0,"command",False,1]])))
        cli = self.out/"command-tools"
        cli.write_bytes(b"cli")
        (self.out/"deps/command_tools-bb").write_bytes(b"cli")
        with self.assertRaisesRegex(ValueError,"library and CLI"):
            match(self.out,cli,[])


if __name__ == "__main__":
    unittest.main()
