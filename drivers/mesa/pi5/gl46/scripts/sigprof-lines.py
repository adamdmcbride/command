#!/usr/bin/env python3
"""Self samples per source line for functions matching a pattern (sigprof.c output).
usage: sigprof-lines.py samples.txt REGEX [top]"""
import bisect, collections, re, subprocess, sys
maps, leaf = set(), []
for line in open(sys.argv[1], errors='replace'):
    if line.startswith('M '):
        p = line.split()
        if len(p) < 6 or 'x' not in p[2]:
            continue
        lo, hi = (int(x, 16) for x in p[1].split('-'))
        maps.add((lo, hi, int(p[3], 16), p[6] if len(p) > 6 else p[-1]))
    elif line.startswith('S'):
        f = [x for x in line.split()[1:] if not x.startswith('R')]
        try:
            if len(f) > 2:
                leaf.append(int(f[2], 16))  # [0..1]: handler and trampoline
        except ValueError:
            pass
maps = sorted(maps); starts = [m[0] for m in maps]
def locate(a):
    i = bisect.bisect_right(starts, a) - 1
    if i < 0 or a >= maps[i][1]:
        return None
    lo, hi, off, path = maps[i]
    return path, a - lo + off
need = collections.defaultdict(set)
for a in leaf:
    r = locate(a)
    if r:
        need[r[0]].add(r[1])
where = {}
for path, offs in need.items():
    offs = sorted(offs)
    out = subprocess.run(['addr2line', '-f', '-C', '-e', path] + ['%x' % o for o in offs],
                         capture_output=True, text=True).stdout.split('\n')
    for k, o in enumerate(offs):
        fn = out[2 * k] if 2 * k < len(out) else '??'
        fl = out[2 * k + 1] if 2 * k + 1 < len(out) else '??'
        where[(path, o)] = (fn, fl.split('/')[-1].split(' ')[0])
pat = re.compile(sys.argv[2]); top = int(sys.argv[3]) if len(sys.argv) > 3 else 30
c = collections.Counter()
for a in leaf:
    r = locate(a)
    w = where.get(r) if r else None
    if w and pat.search(w[0]):
        c['%s %s' % w] += 1
n = len(leaf) or 1
print('LEAF SAMPLES', len(leaf))
for k, v in c.most_common(top):
    print('%6.2f%% %s' % (100.0 * v / n, k))
