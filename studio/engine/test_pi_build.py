"""Run Pi build command selection without creating or installing a kit."""
import os, shutil, subprocess, sys, tempfile, unittest
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]


class PiBuild(unittest.TestCase):
    def shell(self, script, *args, env=None):
        with tempfile.TemporaryDirectory() as tmp:
            return subprocess.check_output([shutil.which("bash") or "bash", "-eu", "-c", script, "test", *args], cwd=tmp,
                env=dict(os.environ, ROOT=str(ROOT), **(env or {})), text=True, stderr=subprocess.STDOUT)

    def test_kit(self):
        # Use the actual argument parser and engine function, record SCons arguments.
        s = (ROOT/"engine/kit.sh").read_text()
        prefix = s[s.index("ALL="):s.index("HERE=")]
        functions = s[s.index("OFF="):s.index("mac() {")] + s[s.index("pi() {"):s.index("  LINK=", s.index("pi() {"))] + "}\n"
        body = prefix + functions + '''
# Test the inner engine command without a fork. test_pipeline_overlay.py
# checks the real source transformation and both restoration paths.
HERE=$PWD
cat >pipeline_overlay.py <<'PYTHON'
import sys
from pathlib import Path
state = Path("overlay-active")
if sys.argv[1:] == ["apply", "pi"]:
    state.touch(exist_ok=False)
    print("pi")
elif sys.argv[1:] == ["restore", "pi"]:
    state.unlink()
else:
    raise SystemExit(1)
PYTHON
mkdir bin
printf '#!/bin/bash\nprintf "%s\\\\n" "$@"\n' '%s' > scons
printf '#!/bin/bash\nexit 1\n' > clang++; chmod +x clang++ scons
PI_CLANG=$PWD
pi
test ! -e overlay-active
cat bin/kit-pi.log
'''
        for args,lto in [([], "full"), (["lto=none"], "none")]:
            log=self.shell(body, "pi", *args)
            flags=dict(x.split("=",1) for x in log.splitlines() if "=" in x)
            for key,value in dict(production="yes",lto=lto,module_astcenc_enabled="yes",vulkan="yes",arch="arm64",optimize="speed").items():
                self.assertEqual(flags.get(key),value,key)

    def test_launcher(self):
        source = (ROOT/"src/tools/pi-play.sh").read_text()
        with tempfile.TemporaryDirectory() as work:
            d=Path(work)
            (d/"play.sh").write_text(source.replace("@METHOD@", "one").replace("@GAME@", "demo"))
            for name,script in [("vulkaninfo",'echo "$SUMMARY"'),("demo",'echo "$COMMAND_SHADER_TIER $*"')]:
                (d/name).write_text("#!/bin/sh\n"+script+"\n")
                (d/name).chmod(0o755)
            def launch(driver):
                summary="vendorID = 0x14e4\ndeviceName = V3D 7.1.10.2\ndriverName = "+driver+"\ndriverInfo = Mesa 27.0"
                return subprocess.run(["sh","play.sh"],cwd=d,env={"PATH":work+":"+os.environ["PATH"],"HOME":work,"SUMMARY":summary},text=True,capture_output=True)
            accepted=launch("V3DV Mesa")
            self.assertEqual(accepted.returncode,0,accepted.stderr)
            self.assertIn("pi5 --rendering-driver vulkan --rendering-method one --",accepted.stdout)
            self.assertNotEqual(launch("llvmpipe").returncode,0)

    def test_pi_receipt(self):
        from unittest.mock import patch
        with patch.object(sys, "path", [str(ROOT/"engine"), *sys.path]):
            import pi_overlay as overlay
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            kit, wrappers = root/"kit-pi", root/"wrappers"
            kit.mkdir()
            wrappers.mkdir()
            def cpu(name):
                for tool in ("clang", "clang++"):
                    (wrappers/tool).write_text("exec zig -mcpu=" + name + " -O3")
            cpu("generic")
            for name in ("flags", "engine.a", "zconf.h", "zlib.h"):
                (kit/name).write_bytes(b"fixture")
            def check(ok):
                run = subprocess.run([sys.executable, "-IB", ROOT/"engine/pi_overlay.py",
                                      "check-kit", kit, wrappers], capture_output=True)
                self.assertEqual(run.returncode == 0, ok, run.stderr)
            check(False)
            with patch.object(overlay, "change", return_value="base"), self.assertRaises(SystemExit):
                overlay.kit_receipt("record-kit", kit, wrappers)
            with patch.object(overlay, "change", return_value="pi"):
                overlay.kit_receipt("record-kit", kit, wrappers)
                with self.assertRaises(FileExistsError):
                    overlay.kit_receipt("record-kit", kit, wrappers)
            check(True)
            for path in kit.iterdir():
                original = path.read_bytes()
                path.write_bytes(original + b"x")
                check(False)
                path.write_bytes(original)
            # Simulate a changed overlay with the same filename and output kit.
            recipe = root/"recipe"
            recipe.mkdir()
            for name in overlay.KIT_RECIPE:
                shutil.copyfile(overlay.HERE/name, recipe/name)
            with patch.object(overlay, "HERE", recipe):
                overlay.kit_receipt("check-kit", kit, wrappers)
                for name in ("streaming-prepass.patch", "texture-placeholder.patch", "allocator.patch", "effect-provider.patch", "shadow-raster.patch", "gather.patch", "present.patch", "sgsr1.patch", "lean-taa.patch"):
                    source = recipe/name
                    saved = source.read_bytes()
                    source.write_bytes(b"old")
                    with self.assertRaises(SystemExit):
                        overlay.kit_receipt("check-kit", kit, wrappers)
                    source.write_bytes(saved)
                (recipe/"transparent.patch").write_bytes(b"old")
                with self.assertRaises(SystemExit):
                    overlay.kit_receipt("check-kit", kit, wrappers)
            (wrappers/"clang").write_text("-mcpu=cortex_a76-ccpp")
            check(False)
            cpu("cortex_a76-ccpp")
            check(False)
            (kit/"pi-kit.sha256").unlink()
            with patch.object(overlay, "change", return_value="pi"):
                overlay.kit_receipt("record-kit", kit, wrappers)
            check(True)
            (kit/"engine.a").rename(kit/"other")
            (kit/"engine.a").symlink_to(kit/"other")
            check(False)

    def test_rust(self):
        s = (ROOT/"build.sh").read_text()
        # Stop before linking and verify the Pi uses the staged binding.
        start = s.index("pi() {")
        script = s[start:s.index('  rust\n', start)] + '''
[[ $staged == unused-pi ]]
echo "$CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS"
}
check_pi_kit() { [[ $1 == unused-pi && $2 == "$PWD" ]] && verified=1; }
desktop_code() { [[ $verified == 1 && $# == 1 ]] && staged=$1; }
code() { exit 1; }
ln -s "$ROOT/engine" engine
printf '#!/bin/bash\nexit 1\n' > clang++; chmod +x clang++
KIT=unused PI_CLANG=$PWD
unset RUSTFLAGS CARGO_ENCODED_RUSTFLAGS CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS
pi
'''
        self.assertEqual(self.shell(script).strip(), "-C target-cpu=cortex-a76 -C target-feature=-dpb")
        self.assertEqual(self.shell(script,env={"PI_RUST_PROFILE":"portable"}).strip(),"")
        with self.assertRaises(subprocess.CalledProcessError):
            self.shell(script,env={"PI_RUST_PROFILE":"host"})


if __name__=="__main__":
    unittest.main()
