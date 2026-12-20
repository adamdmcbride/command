"""Run from the root of the pinned fork. Writes only temporary fixtures."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import pi_overlay as overlay


class PiOverlay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not Path("SConstruct").exists():
            raise unittest.SkipTest("run inside the pinned fork")
        cls.states = overlay.variants()
        cls.git = subprocess.check_output(["git", "rev-parse", "--absolute-git-dir"], text=True).strip()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.env = dict(os.environ, GIT_DIR=self.git, GIT_WORK_TREE=tmp.name, GIT_OPTIONAL_LOCKS="0")
        self.write("base")

    def write(self, state):
        for name, data in self.states[state].items():
            path = self.root/name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)

    def invoke(self, action, success=True):
        proc = subprocess.run(["python3", "-B", str(overlay.HERE/"pi_overlay.py"), action],
                              cwd=self.root, env=self.env, text=True, capture_output=True)
        self.assertEqual(proc.returncode == 0, success, proc.stderr)
        return proc.stdout.strip()

    def test_invalid_inputs(self):
        with patch.object(overlay, "FORK", "0"*40), self.assertRaises(SystemExit):
            overlay.variants()
        for key in overlay.PATCHES:
            with patch.dict(overlay.PATCHES, {key: "0"*64}), self.assertRaises(SystemExit):
                overlay.variants()

    def test_cycle(self):
        for _ in range(2):
            self.assertEqual(self.invoke("apply"), "base")
            self.assertEqual(self.invoke("apply"), "pi")
            self.assertEqual(overlay.sources(self.root), self.states["pi"])
            self.assertEqual(self.invoke("base"), "pi")
            self.assertEqual(overlay.sources(self.root), self.states["base"])

    def test_partial_and_drift(self):
        for name, data in self.states["pi"].items():
            self.write("base")
            (self.root/name).write_bytes(data)
            self.invoke("apply", False)
            self.assertEqual((self.root/name).read_bytes(), data)
        self.write("pi")
        (self.root/name).write_bytes(data + b"// concurrent change")
        before = overlay.sources(self.root)
        self.invoke("base", False)
        self.assertEqual(overlay.sources(self.root), before)

    def test_all_kit_sources(self):
        # Use the actual platform wrappers and dispatch loop. Take snapshots
        # instead of invoking SCons, including a non-Pi build after Pi.
        script = (overlay.HERE/"tests/kit-13c17.txt").read_text()
        platforms = script.split('ALL="', 1)[1].split('"', 1)[0].split()
        body = """set -euo pipefail
HERE=$1
WANTED="$2"
capture() {
    mkdir "$1"
    while IFS= read -r file; do
        git hash-object --no-filters "$file" >> "$1/hashes"
    done < files
}
pi() { capture pi; }
mac() { capture mac; }
apple() { capture "$1"; }
windows() { capture windows; }
linux() { capture linux; }
""" + script[script.index("pi_kit() ("):]
        (self.root/"files").write_text("".join(name+"\n" for name in overlay.TARGET))
        order = ["pi"] + [p for p in platforms if p != "pi"]
        subprocess.run(["bash", "-c", body, "test", str(overlay.HERE), " ".join(order)],
                       cwd=self.root, env=dict(self.env, COMMAND_PI_OVERWRITE="1"), check=True)
        for platform in order:
            with self.subTest(platform=platform):
                expected = dict(overlay.TARGET) if platform == "pi" else {
                    name: subprocess.check_output(["git", "rev-parse", overlay.FORK+":"+name],
                                                  text=True).strip() for name in overlay.TARGET}
                if platform == "windows":
                    expected["drivers/vulkan/rendering_device_driver_vulkan.cpp"] = "1c0b31c748adaaeb28000304ae200136f26ab64f"
                got = (self.root/platform/"hashes").read_text().splitlines()
                self.assertEqual(got, list(expected.values()))
        self.assertEqual(overlay.sources(self.root), self.states["base"])

    def test_pre_overwrite_input_is_partial(self):
        self.write("pi")
        for name, data in self.states["base"].items():
            if name.startswith("servers/rendering/renderer_rd/"):
                (self.root/name).write_bytes(data)
        before = overlay.sources(self.root)
        self.invoke("apply", False)
        self.assertEqual(overlay.sources(self.root), before)

    def test_incomplete_alpha_update(self):
        # Both a fresh transparent view and an already configured viewport must work.
        buffers = "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.cpp"
        viewport = "servers/rendering/renderer_viewport.cpp"
        for stale in ((buffers, viewport), (buffers,), (viewport,)):
            with self.subTest(stale=stale):
                self.write("pi")
                for name in stale:
                    (self.root/name).write_bytes(self.states["base"][name])
                mixed = overlay.sources(self.root)
                self.invoke("apply", False)
                self.assertEqual(overlay.sources(self.root), mixed)

    def test_incomplete_allocator(self):
        pair = ["servers/rendering/renderer_rd/storage_rd/material_storage." + ext
                for ext in ("cpp", "h")]
        # Also reject the complete previous Pi overlay with neither allocator file.
        for stale in (pair, pair[:1], pair[1:]):
            with self.subTest(stale=stale):
                self.write("pi")
                for name in stale:
                    (self.root/name).write_bytes(self.states["base"][name])
                mixed = overlay.sources(self.root)
                self.invoke("verify", False)
                self.invoke("apply", False)
                self.assertEqual(overlay.sources(self.root), mixed)

    def test_dispatch(self):
        script = (overlay.HERE/"tests/kit-13c17.txt").read_text()
        wrapper = script[script.index("pi_kit() ("):script.index("for P in $WANTED; do")]
        body = '''set -euo pipefail
HERE=$1
pi() {
  test "$(python3 -B "$HERE/pi_overlay.py" verify)" = pi
  return "$status"
}
''' + wrapper + '\npi_kit\n'
        for state in ("base", "pi"):
            for code in (0, 17):
                self.write(state)
                result = subprocess.run(["bash", "-c", body, "test", str(overlay.HERE)],
                                        cwd=self.root, env=dict(self.env, status=str(code)))
                self.assertEqual(result.returncode, code)
                self.assertEqual(overlay.sources(self.root), self.states[state])


if __name__ == "__main__":
    unittest.main()
