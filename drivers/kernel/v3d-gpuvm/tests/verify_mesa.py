"""Offline lab checks for patched Mesa 5040b58efe5f. No GPU or Mesa build needed."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

PINS = {
    "include/drm-uapi/v3d_drm.h": "415eba3c706e919d5cd02a1fdb01ba029c991b4ff46f4fe7ecd4fa1a5630825a",
    "src/broadcom/vulkan/v3dv_bo.c": "792f7b7e49e24b715a6ddf8d2964a3f36770ed0adda7151a0252e9ccfd02a44d",
    "src/broadcom/vulkan/v3dv_device.c": "eec50a1debd813d98861fbd68e6aaa75f97e57404d9aa0098b934a9339813f4b",
    "src/broadcom/vulkan/v3dv_device.h": "a3bcc2500f18257dffd2d21411c1feb4ae6e3f092fb6c4c16f14d8437ed7d5a1",
}


def stage(root, tmp):
    sources = {}
    for path, digest in PINS.items():
        data = (root / path).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit(f"Unexpected patched source SHA-256 for {path}")
        sources[Path(path).name] = data.decode("utf-8")

    def fragment(file, start, end):
        text = sources[file]
        pos = text.index(start)
        return text[pos:text.index(end, pos)]

    uapi = sources["v3d_drm.h"]
    wire = "".join(line for line in uapi.splitlines(True) if line.startswith(
        ("#define DRM_IOCTL_V3D_VM_BIND ", "#define DRM_V3D_VM_BIND ")))
    for name in ("struct drm_v3d_wait_bo", "struct drm_v3d_create_bo", "struct drm_v3d_vm_bind",
                 "enum drm_v3d_param", "struct drm_v3d_get_param"):
        wire += fragment("v3d_drm.h", name + " {", "};") + "};\n"
    (tmp / "wire.inc").write_text(wire)
    (tmp / "device.inc").write_text(fragment(
        "v3dv_device.h", "   int fd;\n   bool command_defer_bind;", "#if USE_V3D_SIMULATOR"))
    (tmp / "probe.inc").write_text(fragment(
        "v3dv_device.c", "   device->command_defer_bind = false;",
        "   /* Initialize sparse array for refcounting imported BOs */"))
    cache = fragment("v3dv_bo.c", "static void\nbo_remove_from_cache(", "static struct v3dv_bo *\nbo_from_cache(")
    cache += fragment("v3dv_bo.c", "static bool\nbo_free(", "static void\nbo_cache_free_all(")
    cache += fragment("v3dv_bo.c", "bool\nv3dv_bo_wait(", "bool\nv3dv_bo_map(")
    (tmp / "cache.inc").write_text(cache)
    (tmp / "allocator.inc").write_text(fragment(
        "v3dv_bo.c", "static bool\ncommand_bind_private(", "bool\nv3dv_bo_map_unsynchronized("))
    fixture = Path(__file__).with_name("mesa_vm_bind_test.c")
    shutil.copyfile(fixture, tmp / fixture.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    root = parser.parse_args().source
    cc = shutil.which("cc") or shutil.which("clang")
    if not cc:
        raise SystemExit("Need cc or clang")
    with tempfile.TemporaryDirectory(prefix="v3dv-test-") as directory:
        tmp = Path(directory).resolve()
        stage(root, tmp)
        env = dict(os.environ, TMPDIR=str(tmp), CLANG_MODULE_CACHE_PATH=str(tmp / "modules"))
        for simulator in (0, 1):
            binary = tmp / f"test-{simulator}"
            subprocess.run([cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                            f"-DUSE_V3D_SIMULATOR={simulator}", "mesa_vm_bind_test.c",
                            "-o", str(binary)], cwd=tmp, env=env, check=True, timeout=60)
            subprocess.run([str(binary)], cwd=tmp, env=env, check=True, timeout=5)


if __name__ == "__main__":
    main()
