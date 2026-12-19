#!/usr/bin/env python3
"""qpa-rest.py LIST REST SUMMARY QPA... — resume bookkeeping for a dEQP/glcts caselist run over many parts.
Writes REST = LIST minus every case that has a result in any QPA, minus a case that began but never ended (that
one is counted as Crash and skipped, so one crash or hang cannot stall the run). SUMMARY gets status counts,
then BAD <status> <case> lines. Prints the number of cases left."""
import re, sys, collections
lst, rest, summ, qpas = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:]
want = [l.strip() for l in open(lst) if l.strip() and not l.startswith('#')]
status = {}
for q in qpas:
    cur = None
    try: f = open(q, errors='replace')
    except OSError: continue
    for line in f:
        if line.startswith('#beginTestCaseResult '): cur = line.split(None, 1)[1].strip(); status.setdefault(cur, 'Crash')
        elif line.startswith('#terminateTestCaseResult') and cur: status[cur] = 'Crash:' + line.split(None, 1)[1].strip() if ' ' in line.strip() else 'Crash'; cur = None
        elif cur and '<Result StatusCode="' in line: status[cur] = re.search(r'StatusCode="([^"]+)"', line)[1]
        elif line.startswith('#endTestCaseResult'): cur = None
import os
skip = os.path.splitext(rest)[0] + '.skip'   # NAME.skip beside NAME.rest: <status>\t<case>\t<note> (conf-glcts.sh)
if os.path.exists(skip):
    for l in open(skip):
        p = l.rstrip('\n').split('\t')
        if len(p) >= 2 and p[1] and p[1] not in status: status[p[1]] = p[0]
left = [c for c in want if c not in status]
open(rest, 'w').write(''.join(c + '\n' for c in left))
cnt = collections.Counter(status.get(c, 'NotRun') for c in want)
with open(summ, 'w') as o:
    for k, v in sorted(cnt.items()): o.write(f'CTS {k} {v}\n')
    for c in want:
        s = status.get(c)
        if s and s not in ('Pass', 'NotSupported', 'QualityWarning', 'CompatibilityWarning'): o.write(f'BAD {s} {c}\n')
print(len(left))
