#!/usr/bin/env python3
# cts-state.py OUT_DIR remaining|victim PART_QPA
# Tracks CTS progress by case name, never by position: dEQP runs a case list in its own
# package order, not the order of the list.
#  remaining: write OUT/remaining.txt = cases.txt minus every case with a result in any
#             part-*.qpa and minus every case in crashes.txt; print how many are left.
#  victim:    print the case that was running when PART_QPA ended (begun, never ended), or
#             nothing if every begun case finished.
import sys, glob, os
out, cmd = sys.argv[1], sys.argv[2]
def scan(path):
    done, open_case, ended_run = [], None, None
    for line in open(path, errors='replace'):
        if line.startswith('#beginTestCaseResult '): open_case = line.split(None, 1)[1].strip()
        elif line.startswith('#endTestCaseResult') and open_case: done.append(open_case); open_case = None
        elif line.startswith('#terminateTestCaseResult') and open_case:
            done.append(open_case); ended_run = open_case; open_case = None
    # The run ended on a case still open (crash) or on one dEQP terminated (watchdog timeout).
    return done, open_case or ended_run
if cmd == 'remaining':
    seen = set()
    for f in glob.glob(os.path.join(out, 'part-*.qpa')): seen.update(scan(f)[0])
    try:
        for line in open(os.path.join(out, 'crashes.txt')):
            p = line.rstrip('\n').split('\t')
            if len(p) >= 3: seen.add(p[2])
    except FileNotFoundError: pass
    left = [c for c in (l.strip() for l in open(os.path.join(out, 'cases.txt'))) if c and c not in seen]
    with open(os.path.join(out, 'remaining.txt'), 'w') as o: o.write(''.join(c + '\n' for c in left))
    print(len(left))
elif cmd == 'victim':
    try: print(scan(sys.argv[3])[1] or '')
    except FileNotFoundError: print('')
