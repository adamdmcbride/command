#!/usr/bin/env python3
"""Summarise sigprof.c output: self and inclusive sample counts per function.
usage: sigprof-report.py samples.txt [top]"""
import bisect, collections, subprocess, sys

maps, samples, rss = set(), [], []
for line in open(sys.argv[1], errors='replace'):
    if line.startswith('M '):
        p = line.split()
        if len(p) < 6 or 'x' not in p[2]:
            continue
        lo, hi = (int(x, 16) for x in p[1].split('-'))
        maps.add((lo, hi, int(p[3], 16), p[6] if len(p) > 6 else p[-1]))
    elif line.startswith('S'):
        f = line.split()[1:]
        if f and f[0].startswith('R'):
            rss.append(int(f[0][1:]))
            f = f[1:]
        else:
            rss.append(None)
        try:
            samples.append([int(x, 16) for x in f])
        except ValueError:
            rss.pop()  # a line cut short by a kill
maps = sorted(maps)
starts = [m[0] for m in maps]

def locate(a):
    i = bisect.bisect_right(starts, a) - 1
    if i < 0 or a >= maps[i][1]:
        return None
    lo, hi, off, path = maps[i]
    return path, a - lo + off

need = collections.defaultdict(set)
for s in samples:
    for a in s:
        r = locate(a)
        if r:
            need[r[0]].add(r[1])
names = {}
for path, offs in need.items():
    offs = sorted(offs)
    try:
        out = subprocess.run(['addr2line', '-f', '-C', '-e', path] + ['%x' % o for o in offs],
                             capture_output=True, text=True).stdout.split('\n')
    except OSError:
        out = []
    for k, o in enumerate(offs):
        fn = out[2 * k] if 2 * k < len(out) else '??'
        names[(path, o)] = fn if fn != '??' else '%s+%x' % (path.split('/')[-1], o)

def name(a):
    r = locate(a)
    return names.get(r, '??') if r else '??'

top = int(sys.argv[2]) if len(sys.argv) > 2 else 40
selfc, incl = collections.Counter(), collections.Counter()
for s in samples:
    # backtrace()[0..1] are the handler and the signal trampoline
    frames = [name(a) for a in s[2:]] or ['??']
    selfc[frames[0]] += 1
    for f in set(frames):
        incl[f] += 1
n = len(samples) or 1
print('SAMPLES', len(samples))
print('-- self')
for f, c in selfc.most_common(top):
    print('%6.2f%% %s' % (100.0 * c / n, f))
print('-- inclusive')
for f, c in incl.most_common(top):
    print('%6.2f%% %s' % (100.0 * c / n, f))
# memory: resident growth between consecutive samples, charged to the
# functions on the later sample's stack (inclusive)
if any(r is not None for r in rss):
    known = [r for r in rss if r is not None]
    print('RSS peak %d MB, last %d MB' % (max(known) // 1024, known[-1] // 1024))
    grow = collections.Counter()
    total = 0
    for k in range(1, len(samples)):
        if rss[k] is None or rss[k - 1] is None or rss[k] <= rss[k - 1]:
            continue
        d = rss[k] - rss[k - 1]
        total += d
        for f in set(name(a) for a in samples[k][2:]):
            grow[f] += d
    print('-- resident growth (inclusive, MB of %d MB grown)' % (total // 1024))
    for f, c in grow.most_common(top):
        print('%8d %s' % (c // 1024, f))
