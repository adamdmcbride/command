#!/usr/bin/env python3
"""Compare two shader-db result files from Crocus/elk (lines '<file> - <STAGE> <mode> shader: N inst, L loops,
C cycles, S:F spills:fills, X sends, ...'). Totals and affected-only totals per metric, helped/hurt counts,
programs lost/gained (present in one file only), split by backend (scalar FS/CS vs vec4 VS/GS/TCS/TES).
usage: sdb-compare.py before.txt after.txt [--top N]
"""
import re, sys, collections

PAT = re.compile(r'^(\S+) - (\S+) (\S+) shader: (\d+) inst, (\d+) loops, (\d+) cycles, (\d+):(\d+) spills:fills, (\d+) sends')
METRICS = ['inst', 'loops', 'cycles', 'spills', 'fills', 'sends']


def load(p):
    d = {}
    seen = collections.Counter()
    for line in open(p, errors='replace'):
        m = PAT.match(line)
        if not m:
            continue
        f, stage, mode = m.group(1), m.group(2), m.group(3)
        base = (f, stage, mode)
        seen[base] += 1
        d[base + (seen[base],)] = dict(zip(METRICS, map(int, m.groups()[3:])))
    return d


def backend(key):
    return 'vec4' if key[2] == 'vec4' else 'scalar'


a, b = load(sys.argv[1]), load(sys.argv[2])
top = int(sys.argv[sys.argv.index('--top') + 1]) if '--top' in sys.argv else 0
common = sorted(set(a) & set(b))
print(f'programs: before {len(a)} after {len(b)} common {len(common)} lost {len(set(a) - set(b))} gained {len(set(b) - set(a))}')
for be in ('scalar', 'vec4', 'all'):
    keys = [k for k in common if be == 'all' or backend(k) == be]
    print(f'== {be}: {len(keys)} programs')
    for m in METRICS:
        ta = sum(a[k][m] for k in keys); tb = sum(b[k][m] for k in keys)
        aff = [k for k in keys if a[k][m] != b[k][m]]
        aa = sum(a[k][m] for k in aff); ab = sum(b[k][m] for k in aff)
        helped = sum(1 for k in aff if b[k][m] < a[k][m]); hurt = len(aff) - helped
        pct = lambda x, y: f'{(y - x) / x * 100:+.2f}%' if x else ('n/a' if y == 0 else '+inf')
        print(f'  {m:7s} total {ta} -> {tb} ({pct(ta, tb)})  affected {aa} -> {ab} ({pct(aa, ab)})  helped {helped} hurt {hurt}')
if top:
    keys = sorted(common, key=lambda k: b[k]['cycles'] - a[k]['cycles'])
    print(f'== top {top} cycle wins / losses')
    for k in keys[:top] + keys[-top:]:
        print('  ', k[0].split('shaders/')[-1], k[1], k[2], a[k]['cycles'], '->', b[k]['cycles'], 'inst', a[k]['inst'], '->', b[k]['inst'])
