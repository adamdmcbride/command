"""Set COMMAND_FORK_SOURCE to a clean 13c17c4d7 tree. Only temporary copies are changed."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pipeline_overlay as overlay


class PipelineOverlay(unittest.TestCase):
    def test_patch_digest(self):
        self.assertEqual(hashlib.sha256((HERE / "present.patch").read_bytes().replace(b"\r\n", b"\n")).hexdigest(), overlay.PRESENT_PATCH)
        self.assertEqual(hashlib.sha256((HERE / "gather.patch").read_bytes().replace(b"\r\n", b"\n")).hexdigest(), overlay.GATHER_PATCH)
        self.assertEqual(hashlib.sha256((HERE / "shadow-raster.patch").read_bytes().replace(b"\r\n", b"\n")).hexdigest(), overlay.SHADOW_PATCH)
        self.assertEqual(hashlib.sha256((HERE / "effect-provider.patch").read_bytes().replace(b"\r\n", b"\n")).hexdigest(), overlay.EFFECT_PATCH)
        self.assertEqual(hashlib.sha256((HERE / "screen-copy.patch").read_bytes().replace(b"\r\n", b"\n")).hexdigest(), overlay.COPY_PATCH)
        self.assertEqual(hashlib.sha256((HERE / "sgsr1.patch").read_bytes().replace(b"\r\n", b"\n")).hexdigest(), overlay.SGSR_PATCH)
        self.assertEqual(hashlib.sha256((HERE / "lean-taa.patch").read_bytes().replace(b"\r\n", b"\n")).hexdigest(), overlay.LEAN_TAA_PATCH)
        data = (HERE / "pipeline_cache.patch").read_bytes().replace(b"\r\n", b"\n")
        self.assertEqual(hashlib.sha256(data).hexdigest(), overlay.PATCH)
        data = (HERE / "same-worker.patch").read_bytes().replace(b"\r\n", b"\n")
        self.assertEqual(hashlib.sha256(data).hexdigest(), overlay.LOADER_PATCH)

        data = (HERE / "texture-placeholder.patch").read_bytes().replace(b"\r\n", b"\n")
        self.assertEqual(hashlib.sha256(data).hexdigest(), overlay.PLACEHOLDER_PATCH)
        data = (HERE / "glyph-atlas.patch").read_bytes().replace(b"\r\n", b"\n")
        self.assertEqual(hashlib.sha256(data).hexdigest(), overlay.GLYPH_PATCH)
        self.assertEqual(hashlib.sha256((HERE / "transparent.patch").read_bytes()).hexdigest(), overlay.ALPHA_PATCH)
        self.assertEqual(hashlib.sha256((HERE / "mac-frame.patch").read_bytes()).hexdigest(), overlay.MAC_FRAME_PATCH)

    @unittest.skipUnless(os.environ.get("COMMAND_FORK_SOURCE"), "supply pinned fork")
    def test_kit(self):
        source = Path(os.environ["COMMAND_FORK_SOURCE"]).resolve()
        script = (HERE / "tests/kit-13c17.txt").read_text()
        engine = script[script.index("engine() ("):script.index("mac() {")]
        platforms = script.split('ALL="', 1)[1].split('"', 1)[0].split()
        for platform in platforms:
            patches = {"windows": ["windows"], "pi": ["guard", "rows", "marker", "transparent"]}.get(platform, [])
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                names = overlay.FILES + overlay.ALPHA_FILES + (overlay.PREPASS_FILE, overlay.PLACEHOLDER_FILE, overlay.GLYPH_FILE, overlay.MOTION_FILE, overlay.MAC_FRAME_FILE) + overlay.COPY_FILES + (overlay.PRESENT_FILE, overlay.CLUSTER_FILE) + overlay.COMPILER_FILES + overlay.SGSR_FILES
                added = [root / name for name, _ in overlay.SGSR_NEW]
                files = [root / name for name in names]
                for f, name in zip(files, names):
                    f.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(source / name, f)
                for name in patches:
                    subprocess.run(["git", "-c", "core.autocrlf=false", "apply", "--no-index", "--unidiff-zero", "-"],
                                   input=(HERE / (name + ".patch")).read_bytes().replace(b"\r\n", b"\n"), cwd=root, check=True)
                if platform == "pi":
                    subprocess.run(["git", "apply", "--no-index", "--include=" + overlay.PREPASS_FILE, "-"],
                                   input=(HERE / "overwrite.patch").read_bytes(), cwd=root, check=True)
                original = [f.read_bytes() for f in files]
                key = platform if patches else "base"
                stub = engine[:engine.index("  nice scons")] + '  cp servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp prepass_copy\n  cp servers/rendering/renderer_viewport.cpp viewport_copy\n  cp servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.cpp buffer_copy\n  cp scene/resources/texture_rd.cpp placeholder_copy\n  cp servers/rendering/renderer_rd/storage_rd/mesh_storage.cpp motion_copy\n  cp core/io/resource_loader.cpp loader_copy\n  cp drivers/vulkan/rendering_device_driver_vulkan.cpp captured\n  exit "$CODE"\n)\n'
                pins_after = overlay.copy_digests(overlay.PINS[key][1])
                screen_pins = overlay.SCREEN_DIGESTS if platform == "mac" else {}
                if platform == "mac":
                    pins_after = (overlay.PRESENT_DRIVER, overlay.PRESENT_RD, overlay.PRESENT_HEADER) + tuple(screen_pins.get(d, d) for d in pins_after[3:])
                for code in (0, 17):
                    result = subprocess.run([shutil.which("bash") or "bash", "-eu", "-c",
                                             'HERE=$1; OFF=""; TELL=()\n' + stub + 'engine "$2"', "test", HERE.as_posix(), platform],
                                            env=dict(os.environ, CODE=str(code)), cwd=root)
                    self.assertEqual(result.returncode, code)
                    self.assertEqual(hashlib.sha256((root / "captured").read_bytes()).hexdigest(), pins_after[0])
                    self.assertEqual(hashlib.sha256((root / "loader_copy").read_bytes()).hexdigest(), overlay.LOADER_FIXED)
                    alpha = overlay.ALPHA_FIXED if platform in ("mac", "pi") else overlay.ALPHA_PLAIN
                    captured = tuple(hashlib.sha256((root / f).read_bytes()).hexdigest()
                                     for f in ("buffer_copy", "viewport_copy"))
                    scaled = tuple(overlay.SGSR_DIGESTS.get(d, d) for d in overlay.copy_digests(alpha))
                    self.assertEqual(captured, tuple(overlay.LEAN_TAA_DIGESTS[d] for d in scaled))
                    self.assertIn(b"p_use_taa = p_use_taa && (!RD::get_singleton() || !OneMode::lean());", (root / "viewport_copy").read_bytes())
                    self.assertIn(b"use_taa = p_config->get_use_taa() && can_be_storage;", (root / "buffer_copy").read_bytes())
                    pins = overlay.PREPASS_PINS["pi" if platform == "pi" else "base"]
                    self.assertEqual(hashlib.sha256(original[names.index(overlay.PREPASS_FILE)]).hexdigest(), pins[0])
                    before = overlay.COPY_DIGESTS[pins[1]]
                    self.assertEqual(hashlib.sha256((root / "prepass_copy").read_bytes()).hexdigest(), screen_pins.get(before, before))
                    self.assertEqual(hashlib.sha256(original[names.index(overlay.PLACEHOLDER_FILE)]).hexdigest(), overlay.PLACEHOLDER_BASE)
                    self.assertEqual(hashlib.sha256((root / "placeholder_copy").read_bytes()).hexdigest(),
                                     overlay.PLACEHOLDER_FIXED)
                    self.assertEqual(hashlib.sha256(original[names.index(overlay.GLYPH_FILE)]).hexdigest(), overlay.GLYPH_BASE)
                    self.assertEqual(hashlib.sha256(original[names.index(overlay.MOTION_FILE)]).hexdigest(), overlay.MOTION_FIXED)
                    moved = (root / "motion_copy").read_bytes()
                    self.assertEqual(hashlib.sha256(moved).hexdigest(), overlay.MOTION_FIXED)
                    body = moved.split(b"void MeshStorage::_multimesh_enable_motion_vectors(", 1)[1].split(b"\n}", 1)[0]
                    offset = body.index(b"multimesh->buffer = new_buffer;")
                    for dim in (b"2d", b"3d"):
                        self.assertIn(b"multimesh->uniform_set_" + dim + b" = RID();", body[offset:])
                    self.assertEqual([f.read_bytes() for f in files], original)
                files[0].write_bytes(original[0] + b"// drift\n")
                def run(*args):
                    return subprocess.run([sys.executable, "-I", "-B", str(HERE / "pipeline_overlay.py"), *args],
                                          cwd=root, capture_output=True)
                self.assertNotEqual(run("apply", platform).returncode, 0)
                self.assertEqual(files[1].read_bytes(), original[1])
                files[0].write_bytes(original[0])
                if platform == "mac":
                    for i in range(2, len(files)):
                        files[i].write_bytes(original[i] + b"// drift")
                        before = [f.read_bytes() for f in files]
                        self.assertNotEqual(run("apply", platform).returncode, 0)
                        self.assertEqual([f.read_bytes() for f in files], before)
                        files[i].write_bytes(original[i])
                files[len(overlay.FILES) - 1].write_bytes(original[len(overlay.FILES) - 1] + b"// loader drift")
                self.assertNotEqual(run("apply", platform).returncode, 0)
                self.assertEqual([p.read_bytes() for p in files[:2]], original[:2])
                files[len(overlay.FILES) - 1].write_bytes(original[len(overlay.FILES) - 1])
                self.assertEqual(run("apply", platform).returncode, 0)
                applied = [p.read_bytes() for p in files]
                screen = overlay.PRESENT_FIXED if platform == "mac" else overlay.PRESENT_BASE
                self.assertEqual(hashlib.sha256(applied[names.index(overlay.PRESENT_FILE)]).hexdigest(), screen)
                cluster = overlay.CLUSTER_FIXED if platform == "mac" else overlay.CLUSTER_BASE
                self.assertEqual(hashlib.sha256(applied[names.index(overlay.CLUSTER_FILE)]).hexdigest(), cluster)
                self.assertEqual(hashlib.sha256(applied[names.index(overlay.GLYPH_FILE)]).hexdigest(), overlay.GLYPH_FIXED)
                timer = hashlib.sha256(applied[names.index(overlay.MAC_FRAME_FILE)]).hexdigest()
                self.assertEqual(timer, overlay.MAC_FRAME_FIXED if platform == "mac" else overlay.MAC_FRAME_BASE)
                self.assertEqual(tuple(hashlib.sha256(b).hexdigest() for b in applied[:len(overlay.FILES)]),
                                 pins_after + (overlay.LOADER_FIXED,))
                for name, digest in zip(overlay.COPY_FILES, overlay.COPY_BASE):
                    before = overlay.COPY_DIGESTS[digest]
                    before = screen_pins.get(before, before)
                    self.assertEqual(hashlib.sha256(applied[names.index(name)]).hexdigest(), overlay.SGSR_DIGESTS.get(before, before))
                compiler = overlay.COMPILER_FIXED if platform == "mac" else overlay.COMPILER_BASE
                self.assertEqual(tuple(hashlib.sha256(applied[names.index(f)]).hexdigest() for f in overlay.COMPILER_FILES), compiler)
                self.assertEqual(tuple(hashlib.sha256(p.read_bytes()).hexdigest() for p in added),
                                 tuple(digest for _, digest in overlay.SGSR_NEW))
                self.assertEqual(tuple(hashlib.sha256(applied[names.index(f)]).hexdigest() for f in overlay.SGSR_FILES), overlay.SGSR_FIXED)
                self.assertNotEqual(run("apply", platform).returncode, 0)
                if platform == "mac":
                    for i in range(2, len(files)):
                        files[i].write_bytes(original[i] if original[i] != applied[i] else applied[i] + b"// drift")
                        before = [f.read_bytes() for f in files]
                        self.assertNotEqual(run("restore", "mac").returncode, 0)
                        self.assertEqual([f.read_bytes() for f in files], before)
                        files[i].write_bytes(applied[i])
                    key = "mac"
                files[len(overlay.FILES) - 1].write_bytes(applied[len(overlay.FILES) - 1] + b"// external edit")
                self.assertNotEqual(run("restore", key).returncode, 0)
                self.assertEqual([p.read_bytes() for p in files[:2]], applied[:2])
                files[len(overlay.FILES) - 1].write_bytes(applied[len(overlay.FILES) - 1])
                files[1].write_bytes(files[1].read_bytes() + b"// edit\n")
                before = [f.read_bytes() for f in files]
                self.assertNotEqual(run("restore", key).returncode, 0)
                self.assertEqual([f.read_bytes() for f in files], before)
                files[1].write_bytes(applied[1])
                added[0].write_bytes(added[0].read_bytes() + b"// edit\n")
                before = [f.read_bytes() for f in files + added]
                self.assertNotEqual(run("restore", key).returncode, 0)
                self.assertEqual([f.read_bytes() for f in files + added], before)
                added[0].write_bytes(before[len(files)][:-len(b"// edit\n")])
                self.assertEqual(run("restore", key).returncode, 0)
                self.assertEqual([f.read_bytes() for f in files], original)
                self.assertFalse(any(p.exists() for p in added))
                self.assertFalse(any((root / d).exists() for d in overlay.SGSR_DIRS))


if __name__ == "__main__":
    unittest.main()
