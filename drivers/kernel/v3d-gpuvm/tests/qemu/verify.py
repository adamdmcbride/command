"""Offline only. Synthetic marker checks, static binaries and immutable input pins."""
import argparse
import gzip
import sys
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import run as r


def fixture(mode):
    lines = ['[    0.000000] Kernel command line: '+r.cmdline(mode)]
    if mode == 'on':
        lines.append('[    0.720000] [drm] Initialized v3d-mock 3.0.0 for v3d-gpuvm-test on minor 0')
    if mode == 'regfail':
        lines.append('[    0.720000] v3d-mock: init failed: -125')
    lines += ['GPUVM6_BOOT release=7.4.0-rc6-command-pi5-r26 arch=aarch64 page=4096',
              'GPUVM6_MODE '+mode]
    if mode == 'on':
        lines += ['GPUVM6_PARENT v3d-gpuvm-test', 'GPUVM6_EXEC /dev/dri/renderD128 226:128',
                  '[    1.555555]  v3d-gpuvm-test: [drm] *ERROR* MMU flush timeout',
                  r.PASS, 'GPUVM6_EXIT code=0', 'GPUVM6_PASS']
    else:
        lines += ['GPUVM6_FAIL missing_node code=2']
    return '\n'.join(lines + ['GPUVM6_POWEROFF', '[    6.010000] reboot: Power down', ''])


def rejected(func, *args):
    try:
        func(*args)
    except (ValueError, FileExistsError):
        return
    raise RuntimeError('unexpected acceptance: '+func.__name__)


def main():
    parser = argparse.ArgumentParser(allow_abbrev=False)
    for k in [*r.PINS, 'source_root', 'scratch', 'tester_source', 'header']:
        parser.add_argument('--'+k.replace('_', '-'), required=True, type=Path)
    args = parser.parse_args()
    b = {k: r.read(getattr(args, k), h) for k,h in r.PINS.items()}
    r.read(args.tester_source, 'da9af5c62857f668fd3119db711e200222c7aacd50f892867173fad86afb4a2e')
    r.read(args.header, 'e8ad5438af02dcddadf01c865723ed7524bdf9199aabdc75a91c1028d3ebf4a2')
    r.read(Path(__file__).with_name('init.c'), '6daceec76db9cd5cf4faae56b3735e6e64a246f84bcd5046b3f5f6ecf1fa9794')
    r.require(r.sha((r.PASS+'\n').encode()) ==
              '580dcaf7f136c26a73b7af2dae00437ad73ae290c3217b46b91d4b66650d60e6', 'pass-line pin')
    for k in ('init', 'tester'):
        r.elf(b[k])
        rejected(r.read, getattr(args,k), '0'*64)
        rejected(r.elf, bytes(len(b[k])))
    bundle = r.pack(b['init'], b['tester'])
    data = gzip.decompress(bundle)
    r.require(bundle == r.pack(b['init'], b['tester']) and
              all(data.count(b[k]) == 1 for k in ('init','tester')), 'initramfs contents')
    d = r.destination(args.source_root, args.scratch)
    rejected(r.destination, args.source_root, d)
    rejected(r.destination, args.source_root, Path(__file__).resolve())
    count = 0
    for mode in r.OPTIONS:
        cmd = r.command(mode)
        r.require(cmd[0]=='qemu-system-aarch64' and cmd[cmd.index('-nic')+1]=='none'
                  and '-nodefaults' in cmd and '-no-user-config' in cmd
                  and not set(cmd).intersection({'-drive','-blockdev','-netdev','-device','-fsdev'}),
                  'diskless offline command')
        s = fixture(mode)
        r.require(r.accepted(s,0,mode), mode)
        bad = [fixture(m) for m in r.OPTIONS if m != mode]
        for line in s.splitlines():
            bad.extend([s.replace(line,''),s.replace(line,line+'\n'+line)])
        bad += [x+'\n'+s for x in ['WARNING: bad','Call trace:', 'Oops:', 'FAIL round=0',
                                    'GPUVM6_FAIL signal code=11','v3d-mock: init failed: -22']]
        if mode == 'on':
            bad += [s.replace(x,y) for x,y in [('3.0.0','2.0.0'),('races=8','races=0'),
                     ('enospc=24','enospc=32'),('226:128','226:129'),('code=0','code=1')]]
            timeout = 'v3d-gpuvm-test: [drm] *ERROR* MMU flush timeout'
            bad += [s.replace(timeout, t) for t in (
                'other: '+r.INSTALL_TIMEOUT, timeout+' extra',
                '[drm] *ERROR* mock: deferred PTE install without active PM reference',
                timeout+'\n'+r.INSTALL_TIMEOUT)]
            bad += [s.replace(timeout, '').replace(r.PASS, r.PASS+'\n'+timeout)]
            for token in r.PASS.split()[2:]:
                key, value = token.split('=')
                changed = r.PASS.split()
                changed[changed.index(token)] = key+'='+str(int(value)+1)
                bad.append(s.replace(r.PASS, ' '.join(changed)))
                bad.append(s.replace(r.PASS, r.PASS.replace(' '+token, '', 1)))
            bad += [s.replace(r.PASS, r.PASS+' pm=1'), s.replace('3.0.0', '1.0.0')]
        if mode == 'regfail':
            bad += [s.replace('-125','-12')]
        if mode != 'on':
            bad.append(r.INSTALL_TIMEOUT+'\n'+s)
        bad.append('[drm] *ERROR* unexpected\n'+s)
        for x in bad:
            r.require(not r.accepted(x,0,mode), 'false pass '+mode)
        for rc in ('timeout',1):
            r.require(not r.accepted(s,rc,mode), 'process failure')
        count += len(bad)+2
    print('STATIC ONLY: 4 synthetic modes,', count, 'rejected logs/exits, initrd',r.sha(bundle))


if __name__ == '__main__':
    main()
