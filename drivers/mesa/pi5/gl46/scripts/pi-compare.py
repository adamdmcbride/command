#!/usr/bin/env python3
# Compare a pi-cts.sh run (OUT/cts-LIST/part-*.qpa) with a reference results table
# (case<TAB>status...; the parent's cmp-next-*.tsv, last column = Pi5-next).
#   pi-compare.py OUT/cts-LIST REF.tsv
# Prints counts, then every case whose status changed (worse first).
import glob, re, sys
run, ref = sys.argv[1], sys.argv[2]
got = {}
for f in sorted(glob.glob(run + '/part-*.qpa')):
    name = None
    for line in open(f, errors='replace'):
        m = re.match(r'#beginTestCaseResult (\S+)', line)
        if m: name = m.group(1); continue
        m = re.search(r'<Result StatusCode="([^"]+)"', line)
        if m and name: got[name] = m.group(1); name = None
        if line.startswith('#terminateTestCaseResult') and name:
            got[name] = 'Crash:' + line.split()[-1]; name = None
base = {}
for line in open(ref):
    p = line.rstrip('\n').split('\t')
    if len(p) >= 2: base[p[0]] = p[-1]
rank = {'Pass': 0, 'NotSupported': 1, 'CompatibilityWarning': 1, 'QualityWarning': 1}
worse, better, same = [], [], 0
for c, s in got.items():
    b = base.get(c)
    if b is None or b == s: same += 1; continue
    (worse if rank.get(s, 3) > rank.get(b, 3) else better).append((c, b, s))
from collections import Counter
print('RESULTS', dict(Counter(got.values())), 'cases', len(got), 'unchanged', same)
for c, b, s in sorted(worse): print('WORSE', c, b, '->', s)
for c, b, s in sorted(better): print('BETTER', c, b, '->', s)
