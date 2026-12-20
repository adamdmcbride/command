#!/usr/bin/env python3
"""R-0687 full run summary: one table per suite, then failures, held cases and resets. Also writes F/failures.tsv.
  summary.py F"""
import os, sys, glob, collections
F = sys.argv[1]; plan = [l.strip() for l in open(F + '/plan.tsv') if l.strip()]
if not plan or len(plan) != len(set(plan)):
    sys.exit('Empty plan or duplicate items sharing results. Preserve this run and use a fresh run ID.')
if sys.argv[2:] == ['--check-plan']:
    sys.exit(0)
def rows(p, n=3):
    try: return [l.rstrip('\n').split('\t') for l in open(p) if l.strip()]
    except FileNotFoundError: return []
suites = collections.OrderedDict(); fails = []; held = []; pending = 0
GOOD = {'Pass', 'NotSupported', 'QualityWarning', 'CompatibilityWarning'}
for id in plan:
    d = os.path.join(F, 'items', id); s = id.split('-')[0]; c = suites.setdefault(s, collections.Counter())
    c['items'] += 1; done = os.path.exists(d + '/DONE'); c['items_done'] += done; pending += not done
    kind = open(d + '/kind').read().strip()
    if kind == 'deqp':
        c['listed'] += len(rows(d + '/cases.txt'))
        for f in glob.glob(d + '/part-*.res'):
            for case, st in rows(f):
                c[st] += 1
                if st not in GOOD: fails.append((id, st, case))
        for r in rows(d + '/crashes.tsv'):
            st = r[1].split('(')[0]; c[st] += 1; fails.append((id, r[1], r[2]))
        for r in rows(d + '/held.tsv'): c['HELD'] += 1; held.append((id, r[0]))
    else:
        r = rows(d + '/result')
        if r:
            st = r[0][0].split('(')[0].split()[0] if r[0][0] else '?'
            if kind in ('lane', 'selflock'): st = 'rc0' if r[0][0] == 'rc=0' else 'rcNZ'
            if kind == 'selflock':
                for t in rows(d + '/held.tsv'): c['HELD'] += 1; held.append((id, t[0]))
                for t in rows(d + '/out/results.tsv'):
                    cs = 'Pass' if len(t) > 1 and t[1] == '0' else 'Fail'; c['cl_' + cs] += 1
                    if cs != 'Pass': fails.append((id, 'rc=' + (t[1] if len(t) > 1 else '?'), t[0]))
            c[st] += 1
            if st not in ('Pass', 'done', 'rc0', 'HELD'): fails.append((id, '\t'.join(r[0]), open(d + '/name').read().strip() if os.path.exists(d + '/name') else id))
            if st == 'HELD': held.append((id, open(d + '/name').read().strip()))
print('suite\titems\tdone\tlisted\t' + 'counts')
for s, c in suites.items():
    extra = ' '.join('%s=%d' % (k, v) for k, v in sorted(c.items()) if k not in ('items', 'items_done', 'listed'))
    print('%s\t%d\t%d\t%d\t%s' % (s, c['items'], c['items_done'], c['listed'], extra))
print('\nitems pending: %d' % pending)
print('non-pass results: %d (list: failures.tsv)' % len(fails))
print('HELD for coordinated reset slots: %d (list: held.tsv)' % len(held))
rs = rows(F + '/resets.tsv'); print('V3D resets during the run: %d' % len(rs))
for r in rs: print('  RESET\t' + '\t'.join(r))
open(F + '/failures.tsv', 'w').write(''.join('\t'.join(x) + '\n' for x in fails))
open(F + '/held.tsv', 'w').write(''.join('\t'.join(x) + '\n' for x in held))
