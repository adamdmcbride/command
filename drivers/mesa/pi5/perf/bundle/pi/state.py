#!/usr/bin/env python3
"""R-0687 full run, result bookkeeping by case name (dEQP runs a list in its own package order).
  state.py digest DIR K     part-K.qpa -> part-K.res (case<TAB>status); prints "ended=N victim=<case>"
  state.py remaining DIR    DIR/cases.txt minus every case in part-*.res, crashes.tsv and held.tsv -> remaining.txt;
                            prints the count
Status for a case that began but never ended (crash, device lost, slice timeout) is not written: the caller decides
(crash -> crashes.tsv, slice end -> rerun once, then Timeout)."""
import sys, glob, os, re
cmd, d = sys.argv[1], sys.argv[2]
def names(path, col):
    try: return {l.rstrip('\n').split('\t')[col] for l in open(path) if l.strip()}
    except FileNotFoundError: return set()
if cmd == 'digest':
    k = sys.argv[3]; q = os.path.join(d, 'part-%s.qpa' % k); res = []; cur = None; st = None; victim = ''
    try:
        for line in open(q, errors='replace'):
            if line.startswith('#beginTestCaseResult '): cur = line.split(None, 1)[1].strip(); st = None
            elif cur and st is None and 'StatusCode="' in line:
                m = re.search(r'StatusCode="([^"]+)"', line); st = m.group(1) if m else None
            elif line.startswith('#endTestCaseResult') and cur: res.append((cur, st or 'Unknown')); cur = None
            elif line.startswith('#terminateTestCaseResult') and cur:
                res.append((cur, 'Terminated:' + (line.split(None, 1)[1].strip() if len(line.split()) > 1 else '?'))); cur = None
    except FileNotFoundError: pass
    victim = cur or ''
    with open(os.path.join(d, 'part-%s.res' % k), 'w') as o: o.write(''.join('%s\t%s\n' % r for r in res))
    print('ended=%d victim=%s' % (len(res), victim))
elif cmd == 'remaining':
    seen = set()
    for f in glob.glob(os.path.join(d, 'part-*.res')): seen |= names(f, 0)
    seen |= names(os.path.join(d, 'crashes.tsv'), 2) | names(os.path.join(d, 'held.tsv'), 0)
    left = [c for c in (l.strip() for l in open(os.path.join(d, 'cases.txt'))) if c and c not in seen]
    open(os.path.join(d, 'remaining.txt'), 'w').write(''.join(c + '\n' for c in left)); print(len(left))
