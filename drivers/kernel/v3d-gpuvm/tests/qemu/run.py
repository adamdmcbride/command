"""Diskless QEMU-only r26 GPUVM v4 smoke. Never execute either guest ELF on the host."""
import argparse
import gzip
import hashlib
import json
import re
import shutil
import struct
import subprocess
from pathlib import Path

RELEASE = "7.4.0-rc6-command-pi5-r26"
PINS = {
    "init": "75cea1bd77237cb90b126300333b4154d2585b083ddb918134f699de5bffdd60",
    "tester": "ac86a4ccf6a20ee5c219af537a04217a042dda651bed52ffe4868c8936cb5c77",
    "main_patch": "6cc5b4bdd94b9d6e57194d865b5eb64ddd64c3a7ce703099373d8a7790f28cd5",
    "mock_patch": "81109d9d2e4b93c352db2e25f3f5dc51e5ef29b914acca04e718633e07032658",
}
PASS = ('PASS v3d-mock mock_checks=1 legacy=32 gpuvm=1'
        ' baseline_deferred=32 races=8 contenders=4 enospc=24 enomem_retry=1'
        ' pm=1 bytes=65536 v3=1 close_timeout=1 drain_retry=1'
        ' pm_retry=1 insert_retry=1 prime_alias=1 vma_retention=1 multi_retire=1 quiescent=1')
BASE = "console=ttyAMA0 earlycon=pl011,0x09000000 rdinit=/init panic=-1"
OPTIONS = {"main": "", "off": "", "on": " v3d.gpuvm_mock=1",
           "regfail": " v3d.gpuvm_mock=1 v3d.gpuvm_mock_fail_register=1"}
REGISTERED = "[drm] Initialized v3d-mock 3.0.0 for v3d-gpuvm-test on minor 0"
INJECTED = "v3d-mock: init failed: -125"
# Only the failed insert reaches v3d_bo_create_finish()'s drm_err.
# The close and drain fault paths return a status without logging this error.
INSTALL_TIMEOUT = "[drm] *ERROR* MMU flush timeout"
FAULT = re.compile(r"WARNING:|Oops:|BUG:|Kernel panic|Call trace:|Internal error|"
                   r"kernel NULL pointer|soft lockup|hung task|refcount_t:|^FAIL ", re.M)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def require(ok, message):
    if not ok:
        raise ValueError(message)


def read(path, digest):
    require(path.is_file() and not path.is_symlink(), "regular file required")
    data = path.read_bytes()
    require(sha(data) == digest, "hash mismatch: " + path.name)
    return data


def elf(data):
    require(data[:6] == b'\x7fELF\x02\x01' and
            struct.unpack_from('<HH', data, 16) == (2, 183), 'expected ARM64 ET_EXEC')
    offset = struct.unpack_from('<Q', data, 32)[0]
    size, count = struct.unpack_from('<HH', data, 54)
    require(size == 56 and count and offset + size*count <= len(data), 'ELF headers')
    types = {struct.unpack_from('<I', data, offset+size*i)[0] for i in range(count)}
    require(1 in types and not types.intersection({2, 3}), 'static ELF required')


def pack(init, tester):
    """Deterministic newc. dev/console is only an archive entry."""
    out = bytearray()
    rows = [(name, 0o40755, b'') for name in ('dev', 'sys', 'proc', 'tmp')]
    rows += [('dev/console', 0o20600, b''), ('init', 0o100755, init),
             ('tester', 0o100755, tester), ('TRAILER!!!', 0, b'')]
    for i, (name, mode, data) in enumerate(rows, 1):
        major, minor = (5, 1) if name == 'dev/console' else (0, 0)
        fields = [i, mode, 0, 0, 2 if mode == 0o40755 else 1, 0,
                  len(data), 0, 0, major, minor, len(name)+1, 0]
        out.extend(('070701'+''.join('%08x' % f for f in fields)+name+'\0').encode())
        out.extend(bytes(-len(out) % 4))
        out.extend(data)
        out.extend(bytes(-len(out) % 4))
    out.extend(bytes(-len(out) % 512))
    return gzip.compress(bytes(out), mtime=0)


def cmdline(mode):
    return BASE + OPTIONS[mode] + " -- " + mode


def command(mode):
    return ['qemu-system-aarch64', '-no-user-config', '-machine', 'virt,gic-version=2',
            '-cpu', 'cortex-a76', '-accel', 'tcg,thread=multi', '-smp', '2', '-m', '1536',
            '-nodefaults', '-display', 'none', '-serial', 'stdio', '-monitor', 'none',
            '-no-reboot', '-nic', 'none', '-kernel', 'Image', '-initrd', 'initrd.gz',
            '-append', cmdline(mode)]


def accepted(log, rc, mode):
    if mode not in OPTIONS or rc != 0 or FAULT.search(log):
        return False
    expected = ['Kernel command line: '+cmdline(mode)]
    if mode == 'on':
        expected.append(REGISTERED)
    if mode == 'regfail':
        expected.append(INJECTED)
    expected += [f'GPUVM6_BOOT release={RELEASE} arch=aarch64 page=4096', 'GPUVM6_MODE '+mode]
    if mode == 'on':
        expected += ['GPUVM6_PARENT v3d-gpuvm-test', 'GPUVM6_EXEC /dev/dri/renderD128 226:128',
                     INSTALL_TIMEOUT, PASS, 'GPUVM6_EXIT code=0', 'GPUVM6_PASS']
    else:
        expected.append('GPUVM6_FAIL missing_node code=2')
    expected += ['GPUVM6_POWEROFF', 'reboot: Power down']
    lines = re.sub(r'^\[\s*\d+\.\d+\] ', '', log, flags=re.M).splitlines()
    for i, line in enumerate(lines):
        if '*ERROR*' in line or 'MMU flush timeout' in line:
            if line.strip() not in (INSTALL_TIMEOUT, 'v3d-gpuvm-test: '+INSTALL_TIMEOUT):
                return False
            lines[i] = INSTALL_TIMEOUT
    prefixes = (INSTALL_TIMEOUT, 'Kernel command line:', 'GPUVM6_', 'PASS ', 'FAIL ', 'reboot:',
                'v3d-mock:', '[drm] Initialized v3d-mock')
    return bool(lines) and lines[-1] == expected[-1] and [
        x for x in lines if x.startswith(prefixes)] == expected


def destination(root, target):
    root = root.resolve(strict=True)
    require(root.is_dir() and root in Path(__file__).resolve().parents, 'source root must contain runner')
    base = target.parent.resolve(strict=True)
    require(target.name not in ('', '.', '..') and base != root and root not in base.parents,
            'scratch must be outside source root')
    require(not any((d/'.git').exists() for d in [base, *base.parents]), 'scratch inside checkout')
    dest = base/target.name
    dest.mkdir(mode=0o700, exist_ok=False)
    return dest


def main():
    parser = argparse.ArgumentParser(allow_abbrev=False)
    for key in [*PINS, 'image', 'source_root', 'scratch']:
        parser.add_argument('--'+key.replace('_', '-'), required=True, type=Path)
    parser.add_argument('--image-sha', required=True)
    parser.add_argument('--mode', required=True, choices=OPTIONS)
    a = parser.parse_args()
    blobs = {k: read(getattr(a, k), pin) for k, pin in PINS.items()}
    image = gzip.decompress(read(a.image, a.image_sha))
    require(image[56:60] == b'ARM\x64', 'expected Linux ARM64 Image.gz')
    for token in (b'v3d.gpuvm_mock', b'v3d.gpuvm_mock_fail_register', b'v3d-gpuvm-test',
                  b'v3d-mock', b'QEMU V3D GPUVM UAPI test'):
        require((token+b'\0' in image) == (a.mode != 'main'), 'wrong image for requested mode')
    elf(blobs['init'])
    elf(blobs['tester'])
    bundle = pack(blobs['init'], blobs['tester'])
    cmd = command(a.mode)
    binary = shutil.which(cmd[0])
    require(binary, 'QEMU missing from PATH')
    binary = Path(binary).resolve(strict=True)
    meta = dict(pins=PINS, release=RELEASE, mode=a.mode, image_gz=a.image_sha, image=sha(image),
                initrd=sha(bundle), runner=sha(Path(__file__).read_bytes()),
                qemu=sha(binary.read_bytes()), command=cmd)
    d = destination(a.source_root, a.scratch)
    (d/'inputs.json').write_text(json.dumps(meta, indent=2))
    (d/'Image').write_bytes(image)
    (d/'initrd.gz').write_bytes(bundle)
    log = d/'console.log'
    with log.open('xb') as f:
        try:
            rc = subprocess.run([str(binary), *cmd[1:]], cwd=d, stdin=subprocess.DEVNULL,
                                env={'HOME': str(d), 'TMPDIR': str(d)},
                                stdout=f, stderr=subprocess.STDOUT, timeout=95).returncode
        except subprocess.TimeoutExpired:
            rc = 'timeout'
    ok = accepted(log.read_text(errors='replace'), rc, a.mode)
    report = dict(mode=a.mode, accepted=ok, qemu=rc, log=sha(log.read_bytes()))
    (d/'result.json').write_text(json.dumps(report, indent=2))
    print(json.dumps(report))
    raise SystemExit(0 if ok else 1)


if __name__ == '__main__':
    main()
