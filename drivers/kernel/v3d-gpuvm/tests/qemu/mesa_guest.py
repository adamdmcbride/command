"""Build and check the isolated Mesa allocation test for the V3D mock."""
import argparse
import gzip
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import run as r
import verify_mesa

ELF = "906ba952bb798253753df4fc2a184f8f2dd1f2c713d7936707cfbd5d630b2e88"
SOURCE = "0e0923de9052b0c9637fe325f63dc41c1a79754cf99a9090e83ef529dddc397e"
PASS = "PASS MESA_EVICT v3d-mock=3.0.0 legacy=1 deferred=8 enospc=2 recovery=1 wait=1 evicted=1 retry=1 sentinel=1 closes=15 quiet=1"
BIND = 'Command lab: VM_BIND failed or invalid response for BO '
ALLOC = 'Failed to allocate device memory for BO'


def accepted(log, rc):
    if rc != 0 or r.FAULT.search(log) or re.search(
            r'\*ERROR\*|MMU flush timeout|v3d-mock:|\[drm[^]]*\].*(?:error|fail|timeout|warn)',
            log, re.I):
        return False
    expected = ['Kernel command line: '+r.cmdline('on'), r.REGISTERED,
                f'GPUVM6_BOOT release={r.RELEASE} arch=aarch64 page=4096', 'GPUVM6_MODE on',
                'GPUVM6_PARENT v3d-gpuvm-test', 'GPUVM6_EXEC /dev/dri/renderD128 226:128',
                BIND, ALLOC, BIND, PASS, 'GPUVM6_EXIT code=0', 'GPUVM6_PASS', 'GPUVM6_POWEROFF', 'reboot: Power down']
    lines = re.sub(r'^\[\s*\d+\.\d+\] ', '', log, flags=re.M).splitlines()
    for i, line in enumerate(lines):
        if re.fullmatch(re.escape(BIND)+r'[1-9][0-9]{0,9}', line) and int(line[len(BIND):]) < 2**32:
            lines[i] = BIND
        elif line.startswith('Command lab:'):
            return False
    if expected[5] not in lines or expected[10] not in lines:
        return False
    if lines[lines.index(expected[5]):lines.index(expected[10])] != expected[5:10]:
        return False
    prefixes = ('Command lab:', 'Failed to allocate', 'Kernel command line:', 'GPUVM6_', 'PASS', 'FAIL', 'reboot:', '[drm]')
    return bool(lines) and lines[-1] == expected[-1] and [
        x for x in lines if x.startswith(prefixes)] == expected


def build(mesa, zig, out):
    # Only test scaffolding comes from the C unit test. The device probe,
    # allocator and release logic come from the exact patched Mesa sources.
    verify_mesa.stage(mesa, out)
    src = (out / "mesa_vm_bind_test.c").read_text()

    def part(start, end):
        pos = src.index(start)
        return src[pos:src.index(end, pos)]

    types = (part("struct phy {", "#define DRM_IOCTL_V3D_WAIT_BO")
             + part("struct v3dv_device {", "static const char *req;")
             + part("static void init(", "static bool hit;"))
    types = types.replace("struct list_head time_list, sizes;",
                          "struct list_head time_list, *size_list; unsigned size_list_size, max_cache_size;")
    types = types.replace("struct list_head time_list, size_list;",
                          "struct list_head time_list, size_list; time_t free_time;")
    types = types.replace("static struct v3dv_bo slot;", "static struct v3dv_bo slots[3];")
    path = "src/broadcom/vulkan/v3dv_bo.c"
    bo = r.read(mesa / path, verify_mesa.PINS[path]).decode()
    start = bo.index("static struct v3dv_bo *\nbo_from_cache(")
    end = bo.index("static bool\nbo_free(", start)
    (out / "lifetime.inc").write_text(bo[start:end] + bo[bo.index("static void\nfree_stale_bos("):])
    (out / "types.inc").write_text(types)
    shutil.copyfile(mesa / "include/drm-uapi/v3d_drm.h", out / "v3d_drm.h")
    shutil.copyfile(HERE / "guest.c", out / "guest.c")
    env = dict(os.environ, TMPDIR=str(out), HOME=str(out),
               ZIG_LOCAL_CACHE_DIR=str(out / "local"), ZIG_GLOBAL_CACHE_DIR=str(out / "global"))
    drm = zig.parent / "lib/libc/include/any-linux-any/drm"
    r.require(subprocess.check_output([zig, "version"], env=env).strip() == b"0.17.1", "Zig version")
    subprocess.run([zig, "cc", "-target", "aarch64-linux-musl", "-static", "-Os", "-s",
                    "-std=c11", "-Wall", "-Wextra", "-Werror", "-UNDEBUG",
                    "-DUSE_V3D_SIMULATOR=0", "-I", drm, "guest.c", "-o", "tester"],
                   cwd=out, env=env, check=True)
    return r.read(out / "tester", ELF)


def check(log, rc):
    r.require(accepted(log, rc), "Mesa guest failed")
    bad = [log.replace(PASS, value) for value in ("", r.PASS, PASS + " extra", PASS + "\n" + PASS)]
    bad.extend([log.replace(BIND, ""), log.replace(ALLOC, ""), log + "\n" + r.INSTALL_TIMEOUT,
                log.replace(ALLOC, ALLOC + "\n" + ALLOC), log.replace(PASS, "WARNING: trap\n" + PASS)])
    bad.extend([log.replace(BIND, BIND+"0"), log.replace(BIND, BIND+"4294967296"),
                log.replace(ALLOC, "Command lab: unexpected"), log.replace(BIND, "", 1),
                log.replace(PASS, "unexpected output\n"+PASS)])
    for token in PASS.split()[1:]:
        bad.append(log.replace(PASS, PASS.replace(" "+token, "", 1)))
    r.require(not any(accepted(row, 0) for row in bad) and not accepted(log, 1), "false pass")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("action", choices=("build", "replay", "boot"))
    p.add_argument("work", type=Path, help="new external build folder, or previous build for replay/boot")
    p.add_argument("--mesa", type=Path, help="patched Mesa tree")
    p.add_argument("--zig", type=Path)
    p.add_argument("--init", type=Path, help="init built by build.sh")
    p.add_argument("--guest", type=Path, help="recorded or new guest output directory")
    p.add_argument("--image", type=Path, help="verified mock Image.gz for boot")
    a = p.parse_args()
    r.read(HERE / "guest.c", SOURCE)
    if a.action == "build":
        if not a.zig or not a.mesa:
            p.error("build needs --zig and --mesa")
        build(a.mesa.resolve(), a.zig.resolve(), r.destination(HERE.parents[4], a.work))
        print("Built", ELF)
        return

    if not a.init or not a.guest or (a.action == "boot" and not a.image):
        p.error("supply --init and --guest, plus --image for a fresh boot")
    proof = json.loads((HERE / "verified.json").read_text())
    r.require(proof["pins"] == r.PINS and proof["release"] == r.RELEASE, "kernel receipt")
    r.read(HERE / "run.py", proof["runner"])
    r.read(HERE.parents[1] / "kernel.patch", r.PINS["main_patch"])
    r.read(HERE.parent / "qemu.patch", r.PINS["mock_patch"])
    tester = r.read(a.work / "tester", ELF)
    init = r.read(a.init, r.PINS["init"])
    r.elf(tester)
    r.elf(init)
    bundle = r.pack(init, tester)
    image = proof["images"]["mock"]
    cmd = r.command("on")
    d = a.guest
    if a.action == "boot":
        binary = Path(shutil.which(cmd[0]) or "").resolve(strict=True)
        r.read(binary, proof["qemu"])
        raw = gzip.decompress(r.read(a.image, image["image_gz"]))
        r.require(r.sha(raw) == image["image"], "wrong mock kernel")
        d = r.destination(HERE.parents[4], d)
        (d / "Image").write_bytes(raw)
        (d / "initrd.gz").write_bytes(bundle)
        inputs = dict(command=cmd, qemu=proof["qemu"], image=image, initrd=r.sha(bundle),
                      init=r.PINS["init"], tester=ELF, source=SOURCE)
        (d / "inputs.json").write_text(json.dumps(inputs, indent=2))
        with (d / "console.log").open("xb") as output:
            rc = subprocess.run([binary, *cmd[1:]], cwd=d, stdin=subprocess.DEVNULL,
                                env={"HOME": str(d), "TMPDIR": str(d)}, stdout=output,
                                stderr=subprocess.STDOUT, timeout=95).returncode
        log = (d / "console.log").read_bytes()
        result = dict(qemu=rc, accepted=accepted(log.decode(), rc), log=r.sha(log))
        (d / "result.json").write_text(json.dumps(result, indent=2))

    inputs = json.loads((d / "inputs.json").read_text())
    r.require(inputs["command"] == cmd and inputs["qemu"] == proof["qemu"] and
              inputs["image"] == image and inputs["init"] == r.PINS["init"] and
              inputs["tester"] == ELF and inputs["source"] == SOURCE, "boot inputs")
    r.read(d / "Image", image["image"])
    archive = r.read(d / "initrd.gz", inputs["initrd"])
    r.require(gzip.decompress(archive) == gzip.decompress(bundle), "guest archive")
    log = (d / "console.log").read_bytes()
    result = json.loads((d / "result.json").read_text())
    r.require(result == dict(qemu=0, accepted=True, log=r.sha(log)), "exit or log mismatch")
    check(log.decode(), result["qemu"])
    print(PASS, r.sha(log))


if __name__ == "__main__":
    main()
