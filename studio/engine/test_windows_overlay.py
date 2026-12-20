"""Check the real Windows kit overlay without compiling the engine.

Set COMMAND_VULKAN_SOURCE to the pinned fork's rendering_device_driver_vulkan.cpp.
"""
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
SOURCE = os.environ.get("COMMAND_VULKAN_SOURCE")


@unittest.skipUnless(SOURCE, "supply the stable Vulkan source file")
class WindowsOverlay(unittest.TestCase):
    def test_scoped_to_windows(self):
        kit = (HERE / "tests/kit-13c17.txt").read_text()
        self.assertIn("windows) windows_kit;;", kit)
        snippet = kit[kit.index("windows_kit() ("):kit.index("for P in $WANTED; do")]
        with tempfile.TemporaryDirectory() as tmp:
            driver = Path(tmp) / "drivers/vulkan/rendering_device_driver_vulkan.cpp"
            driver.parent.mkdir(parents=True)
            original = Path(SOURCE).read_bytes()
            driver.write_bytes(original)

            def build(stub, code):
                script = 'HERE=$1\nwindows() { ' + stub + '; }\n' + snippet + 'windows_kit'
                status = subprocess.run([shutil.which("bash") or "bash", "-eu", "-c", script, "test", HERE.as_posix()],
                                        cwd=tmp, capture_output=True)
                self.assertEqual(status.returncode, code, status.stderr)

            build('cp "$driver" built', 0)
            patched = (Path(tmp) / "built").read_bytes()
            self.assertIn(b"context_device.vendor == RenderingContextDriver::Vendor::VENDOR_INTEL", patched)
            self.assertEqual(driver.read_bytes(), original)
            build("exit 17", 17)
            self.assertEqual(driver.read_bytes(), original)
            driver.write_bytes(patched)
            build("true", 0)
            self.assertEqual(driver.read_bytes(), patched)
            driver.write_bytes(original + b"// drift\n")
            build("exit 17", 1)
            self.assertEqual(driver.read_bytes(), original + b"// drift\n")
            driver.write_bytes(original)
            build('echo "// edit" >> "$driver"', 1)
            self.assertEqual(driver.read_bytes(), patched + b"// edit\n")


if __name__ == "__main__":
    unittest.main()
