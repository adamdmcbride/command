"""Apply the stable Pi source set only during kit.sh's Pi step."""
import hashlib
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
FORK = "13c17c4d7f4fdf66e2e5888fff2754c79e7f0b2e"
PATCHES = {
    "overwrite": "fd5590903e66a4eb51b32fecbacc2debf99edc4bd162cee96bb09d72d1f6debd",
    "guard": "d212785170a3047b707d9551cd8cc64cdf7d8b5a8b43db1348cc17056402f487",
    "rows": "eb031d3135f6ac72235ff94347e30d95533dedad89ed8362c09efe953a5e3e24",
    "marker": "4cbcce4d109b15c963569e0730e17c1dd74fb27c6f3f1ce58be6b45c1f0852a4",
    "transparent": "4be329640cf66f9f8563748a0f950364c203c5af47cb10e477ad80ac961d1e80",
    "audio_shutdown": "98a3af4bca91fd429bbd8aefa2a744b6470eff3bff4a240b2ea73d353263485b",
    "allocator": "d92c23c210d9255847553f154d2b5ed9c00f8626c098cd318ca207c4d261aec0",
}
TARGET = {
    "servers/rendering/renderer_rd/storage_rd/material_storage.cpp": "b232578a412b4ea882d8e236d7424804dafd42b0",
    "servers/rendering/renderer_rd/storage_rd/material_storage.h": "e32fb6f74a1d587126d770e19b435b81753dbf60",
    "servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp": "f6f4b789b2bd87072fbabc82acfb965e7c5582de",
    "servers/rendering/renderer_rd/effects/copy_effects.cpp": "45e0fd854e3742b81b43e45432b83dd5787b594b",
    "servers/rendering/renderer_rd/effects/copy_effects.h": "07e2d7b2e64adcba3208f0aec059afe9eb87d15c",
    "drivers/vulkan/rendering_device_driver_vulkan.cpp": "5e37a3dec416c38369a2de07303d8358e5f8f294",
    "servers/rendering/rendering_device.cpp": "58b8ad1c30c1df8405ffae2e749c2cf1978c6032",
    "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.cpp": "b664b5e3d0574e1bb12ac37ccf9a8b971ac9c5cf",
    "servers/rendering/renderer_viewport.cpp": "f847ed2960cb5499fd1868a9e0f34bcd8f553437",
    "servers/audio/audio_server.cpp": "afcc2c19d940d0b69110ad957d815572a9d04898",
}


def require(condition, reason):
    if not condition:
        raise SystemExit("Pi kit refused " + reason)


def sources(root):
    return {name: (root/name).read_bytes() for name in TARGET}


def variants():
    require(subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip() == FORK, "fork revision")
    base = {name: subprocess.check_output(["git", "show", FORK + ":" + name]) for name in TARGET}
    result = {"base": base}
    with tempfile.TemporaryDirectory() as d:
        for name, data in base.items():
            path = Path(d)/name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        for name, expected in PATCHES.items():
            data = (HERE/(name+".patch")).read_bytes()
            require(hashlib.sha256(data).hexdigest() == expected, name+" patch digest")
            extra = ["--unidiff-zero"] if name in ("audio_shutdown", "transparent", "allocator") else []
            subprocess.run(["git", "apply", "--no-index", *extra, "-"], input=data, cwd=d,
                           env={"PATH": os.environ["PATH"], "GIT_CEILING_DIRECTORIES": str(Path(d).parent)}, check=True)
        result["pi"] = sources(Path(d))
    for name, data in result["pi"].items():
        oid = hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()
        require(oid == TARGET[name], name+" effective blob")
    return result


def change(action):
    states = variants()
    root = Path.cwd()
    for name in TARGET:
        path = root/name
        require(path.resolve() == path and path.is_file() and path.stat().st_nlink == 1, name)
    before = sources(root)
    old = next((k for k, v in states.items() if v == before), None)
    require(old is not None, "mixed or modified source files")
    if action == "verify":
        return old
    if action == "apply":
        goal = "pi"
    else:
        require(action in states and old == "pi", "restore with changed inputs")
        goal = action
    changed = []
    try:
        for name, data in states[goal].items():
            if before[name] != data:
                path = root/name
                require(path.read_bytes() == before[name], name+" changed")
                changed.append(name)
                path.write_bytes(data)
        require(sources(root) == states[goal], "postcondition")
    except BaseException:
        for name in changed:
            (root/name).write_bytes(before[name])
        raise
    return old


KIT_RECIPE = ["kit.sh", "pi_overlay.py", "pipeline_overlay.py", "pipeline_cache.patch", "screen-copy.patch", "effect-provider.patch", "shadow-raster.patch", "gather.patch", "present.patch", "sgsr1.patch", "lean-taa.patch",
              "same-worker.patch", "streaming-prepass.patch", "texture-placeholder.patch", "glyph-atlas.patch", "pi-wrappers.sh", "config.py", "SCsub", "register_types.cpp",
              "register_types.h", "adapter_count.h", *(name+".patch" for name in PATCHES)]


def kit_digest(kit, wrappers):
    # Match compiler targets even when build_all generates wrappers at a new path.
    cpus = [re.findall(rb"(?<!\S)-mcpu=(\S+)", (wrappers/name).read_bytes())
            for name in ("clang", "clang++")]
    require(cpus[0] == cpus[1] and cpus[0] in ([b"generic"], [b"cortex_a76-ccpp"]),
            "unknown or mixed Pi wrapper targets")
    h = hashlib.sha256(b"pi-kit-v1\0" + cpus[0][0] + b"\0")
    for folder, names in ((HERE, KIT_RECIPE), (kit, ("engine.a", "flags", "zlib.h", "zconf.h"))):
        for name in names:
            path = folder/name
            require(path.is_file() and not path.is_symlink() and path.stat().st_size, str(path))
            digest = hashlib.sha256()
            with path.open("rb") as src:
                for block in iter(lambda: src.read(1048576), b""):
                    digest.update(block)
            h.update(name.encode() + b"\0" + digest.digest())
    return h.hexdigest() + "\n"


def kit_receipt(action, kit, wrappers):
    receipt = kit/"pi-kit.sha256"
    if action == "record-kit":
        require(change("verify") == "pi", "Pi overlay is not active")
        value = kit_digest(kit, wrappers)
        with receipt.open("x", encoding="ascii") as out:
            out.write(value)
    else:
        require(action == "check-kit" and receipt.is_file() and not receipt.is_symlink()
                and receipt.read_bytes() == kit_digest(kit, wrappers).encode(),
                "missing or stale Pi kit, rebuild with kit.sh pi and matching wrappers")


if __name__ == "__main__":
    if sys.argv[1] in ("record-kit", "check-kit"):
        action, kit, wrappers = sys.argv[1:]
        kit_receipt(action, Path(kit), Path(wrappers))
    else:
        print(change(sys.argv[1]))
