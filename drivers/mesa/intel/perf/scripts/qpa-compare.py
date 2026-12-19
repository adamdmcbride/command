#!/usr/bin/env python3
"""Compare dEQP/KHR CTS .qpa results: qpa-compare.py before.qpa after.qpa -> totals and every case whose status changed."""
import collections, re, sys
def load(p):
    r, name = {}, None
    for line in open(p, errors='replace'):
        if line.startswith('#beginTestCaseResult '): name = line.split(' ', 1)[1].strip()
        elif name and '<Result StatusCode="' in line:
            r[name] = re.search(r'StatusCode="([^"]+)"', line).group(1); name = None
        elif line.startswith('#terminateTestCaseResult') and name: r[name] = 'Crash:' + line.split(' ', 1)[1].strip(); name = None
    return r
a, b = load(sys.argv[1]), load(sys.argv[2])
for t, r in (('before', a), ('after', b)):
    print(t, len(r), dict(collections.Counter(r.values())))
ch = [(n, a.get(n), b.get(n)) for n in sorted(set(a) | set(b)) if a.get(n) != b.get(n)]
print('changed', len(ch))
for n, x, y in ch[:200]: print(f'  {n}: {x} -> {y}')
