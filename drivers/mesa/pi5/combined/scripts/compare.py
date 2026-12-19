#!/usr/bin/env python3
# Compare per-case CTS results of two runs. compare.py A_DIR B_DIR [out.tsv]
# A run dir holds part-*.qpa and optional crashes.txt (pos, rc, case). Prints counts and every change.
import sys, glob, re, collections
def load(d):
    r = {}
    for f in sorted(glob.glob(d + '/part-*.qpa')):
        case = None
        for line in open(f, errors='replace'):
            if line.startswith('#beginTestCaseResult '): case = line.split(None, 1)[1].strip()
            m = re.search(r'<Result StatusCode="([A-Za-z]+)"', line)
            if m and case: r[case] = m.group(1); case = None
            if line.startswith('#terminateTestCaseResult') and case:
                r[case] = 'Terminated-' + line.split(None, 1)[1].strip(); case = None
    try:
        for line in open(d + '/crashes.txt'):
            p = line.rstrip('\n').split('\t')
            if len(p) >= 3: r.setdefault(p[2], 'Missing' if p[1] == 'missing' else 'Crash')
    except FileNotFoundError: pass
    return r
a, b = load(sys.argv[1]), load(sys.argv[2])
common = set(a) & set(b)
print('A', sys.argv[1], dict(collections.Counter(a.values())))
print('B', sys.argv[2], dict(collections.Counter(b.values())))
changes = sorted((c, a[c], b[c]) for c in common if a[c] != b[c])
moves = collections.Counter((x, y) for _, x, y in changes)
print('common', len(common), 'changed', len(changes), dict(moves))
for c, x, y in changes: print(f'  {x} -> {y}  {c}')
if len(sys.argv) > 3:
    with open(sys.argv[3], 'w') as o:
        for c in sorted(set(a) | set(b)): o.write(f'{c}\t{a.get(c,"-")}\t{b.get(c,"-")}\n')
