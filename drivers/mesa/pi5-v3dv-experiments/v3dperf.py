#!/usr/bin/env python3
"""Reads the Pi's V3D hardware counters for everything drawn while it runs (any API, no change to the program).

    v3dperf.py SECONDS [--out FILE]

Needs Linux 6.15 or newer (global performance monitor) and read/write on the v3d render node; no root.
Prints one line per counter: the count for each 1,000,000,000 clocks of the chip, then a short summary of where the time goes.
"""
import argparse, ctypes, fcntl, glob, os, signal, sys, time

def ioc(direction, nr, size):
    return (direction << 30) | (size << 16) | (ord('d') << 8) | (0x40 + nr)

RW, W = 3, 1

class GetParam(ctypes.Structure):
    _fields_ = [('param', ctypes.c_uint32), ('pad', ctypes.c_uint32), ('value', ctypes.c_uint64)]
class Create(ctypes.Structure):
    _fields_ = [('id', ctypes.c_uint32), ('n', ctypes.c_uint32), ('counters', ctypes.c_uint8 * 32)]
class GetValues(ctypes.Structure):
    _fields_ = [('id', ctypes.c_uint32), ('pad', ctypes.c_uint32), ('ptr', ctypes.c_uint64)]
class GetCounter(ctypes.Structure):
    _fields_ = [('counter', ctypes.c_uint8), ('name', ctypes.c_char * 64), ('category', ctypes.c_char * 32),
                ('description', ctypes.c_char * 256), ('reserved', ctypes.c_uint8 * 7)]
class SetGlobal(ctypes.Structure):
    _fields_ = [('flags', ctypes.c_uint32), ('id', ctypes.c_uint32)]

def open_v3d():
    for node in sorted(glob.glob('/dev/dri/renderD*')):
        link = os.path.realpath('/sys/class/drm/%s/device/driver' % os.path.basename(node))
        if os.path.basename(link) == 'v3d':
            return os.open(node, os.O_RDWR | os.O_CLOEXEC)
    sys.exit('V3DPERF_FAIL no v3d render node')

class Perf:
    def __init__(self):
        self.fd = open_v3d()
        p = GetParam(13)  # DRM_V3D_PARAM_MAX_PERF_COUNTERS
        fcntl.ioctl(self.fd, ioc(RW, 4, ctypes.sizeof(p)), p)
        self.names = []
        for i in range(p.value):
            c = GetCounter(i)
            fcntl.ioctl(self.fd, ioc(RW, 12, ctypes.sizeof(c)), c)
            self.names.append(c.name.decode())
        self.live = None

    def param(self, i):
        p = GetParam(i)
        fcntl.ioctl(self.fd, ioc(RW, 4, ctypes.sizeof(p)), p)
        return p.value

    def start(self, ids):
        c = Create(0, len(ids))
        for i, v in enumerate(ids):
            c.counters[i] = v
        fcntl.ioctl(self.fd, ioc(RW, 8, ctypes.sizeof(c)), c)
        fcntl.ioctl(self.fd, ioc(W, 13, ctypes.sizeof(SetGlobal)), SetGlobal(0, c.id))
        self.live = c.id

    def stop(self, n):
        values = (ctypes.c_uint64 * n)()
        fcntl.ioctl(self.fd, ioc(RW, 10, ctypes.sizeof(GetValues)), GetValues(self.live, 0, ctypes.addressof(values)))
        self.clear()
        return list(values)

    def clear(self):
        if self.live is None:
            return
        fcntl.ioctl(self.fd, ioc(W, 13, ctypes.sizeof(SetGlobal)), SetGlobal(1, self.live))
        fcntl.ioctl(self.fd, ioc(RW, 9, 4), ctypes.c_uint32(self.live))
        self.live = None

def main():
    a = argparse.ArgumentParser()
    a.add_argument('seconds', type=float)
    a.add_argument('--out')
    a = a.parse_args()
    perf = Perf()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    always = [i for i, n in enumerate(perf.names) if n in ('cycle-count', 'core-active')]
    rest = [i for i in range(len(perf.names)) if i not in always]
    clock = perf.names.index('cycle-count')
    room = 32 - len(always)
    sets = [always + rest[i:i + room] for i in range(0, len(rest), room)]
    total, spent, cycles = {}, {}, {}
    end = time.monotonic() + a.seconds
    k = 0
    try:
        while time.monotonic() < end:
            ids = sets[k % len(sets)]
            k += 1
            perf.start(ids)
            time.sleep(0.15)  # (the counters are 32 bits wide: longer could wrap the ones that add up all the QPUs)
            v = perf.stop(len(ids))
            cyc = v[ids.index(clock)]
            if cyc < 1000000:  # nothing was drawn
                continue
            for i, x in zip(ids, v):
                total[i] = total.get(i, 0) + x
                spent[i] = spent.get(i, 0) + cyc / 1e9
    finally:
        perf.clear()
    if not total:
        sys.exit('V3DPERF_FAIL nothing was drawn')
    rate = {perf.names[i]: total[i] / spent[i] for i in total}
    lines = ['ident core0 %#x %#x %#x hub %#x super_pages %d' % (perf.param(4), perf.param(5), perf.param(6), perf.param(1), perf.param(14))]
    lines += ['V3D %-46s %14.0f per 1e9 clocks' % (perf.names[i], total[i] / spent[i]) for i in sorted(total)]
    lines.append('V3D_SUMMARY ' + ' '.join('%s=%.4g' % (n, rate[n]) for n in (
        'cycle-count', 'CLE-bin-thread-active-cycles', 'CLE-render-thread-active-cycles', 'QPU-active', 'QPU-stalls',
        'QPU-stalls-TMU', 'QPU-stalls-TLB', 'FEP-valid-quads', 'FEP-clipped-quads', 'TLB-quads-written-to-color-buffer',
        'L2T-total-cache-miss', 'core-memory-reads', 'core-memory-writes') if n in rate))
    text = '\n'.join(lines)
    print(text)
    if a.out:
        open(a.out, 'w').write(text + '\n')

main()
