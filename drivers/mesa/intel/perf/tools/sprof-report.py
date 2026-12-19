#!/usr/bin/env python3
"""Turn an sprof dump into self and inclusive CPU time per function.
usage: sprof-report.py <dump> [--top N] [--dso SUBSTR]
Resolves addresses with addr2line -f -C against the mapped files (needs symbol tables)."""
import collections, subprocess, sys

args = sys.argv[1:]
top = int(args[args.index('--top') + 1]) if '--top' in args else 40
dsof = args[args.index('--dso') + 1] if '--dso' in args else None
callers = args[args.index('--callers') + 1] if '--callers' in args else None
path = args[0]
samples, maps, tids = [], [], []
for line in open(path):
    if line.startswith('S') and not line.startswith('SPROF'):
        p = line.split()
        samples.append([int(x, 16) for x in p[1:]])
        tids.append(p[0][1:])
    elif line.startswith('M '):
        p = line[2:].split()
        if len(p) >= 6 and p[5].startswith('/'):
            lo, hi = (int(x, 16) for x in p[0].split('-'))
            maps.append((lo, hi, int(p[2], 16), p[5]))
maps.sort()
base = {}
for lo, hi, off, f in maps:  # load bias = lowest mapping start - its file offset
    base.setdefault(f, lo - off)

def where(a):
    for lo, hi, off, f in maps:
        if lo <= a < hi:
            return f, a - base[f]
    return '?', a

addrs = collections.defaultdict(set)
for s in samples:
    for a in s:
        f, o = where(a)
        addrs[f].add(o)
names = {}
for f, offs in addrs.items():
    if f == '?':
        continue
    offs = sorted(offs)
    try:
        out = subprocess.run(['addr2line', '-f', '-C', '-e', f] + [hex(o) for o in offs],
                             capture_output=True, text=True, timeout=600).stdout.split('\n')
    except Exception:
        out = []
    short = f.rsplit('/', 1)[-1]
    for i, o in enumerate(offs):
        fn = out[2 * i] if 2 * i < len(out) else '??'
        names[(f, o)] = f'{short}:{fn if fn != "??" else hex(o)}'

def name(a):
    f, o = where(a)
    return names.get((f, o), f'{f.rsplit("/", 1)[-1]}:{hex(o)}')

self_c, incl_c = collections.Counter(), collections.Counter()
chains = collections.Counter()
for s in samples:
    ns = [name(a) for a in s]
    if callers and callers in ns[0]:
        chains[' < '.join(n.split(':', 1)[-1] for n in ns[1:6])] += 1
    if dsof and not any(dsof in n for n in ns):
        continue
    self_c[ns[0]] += 1
    for n in set(ns[1:] + ns[:1]):  # return addresses point after the call; good enough for function names
        incl_c[n] += 1
total = len(samples)
print(f'samples {total} threads', dict(collections.Counter(tids).most_common(6)))
print('== self')
for n, c in self_c.most_common(top):
    print(f'{100 * c / total:6.2f}% {n}')
if callers:
    print(f'== callers of {callers}')
    for n, c in chains.most_common(top):
        print(f'{100 * c / total:6.2f}% {n}')
print('== inclusive')
for n, c in incl_c.most_common(top):
    print(f'{100 * c / total:6.2f}% {n}')
