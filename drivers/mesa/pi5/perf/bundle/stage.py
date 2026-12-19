#!/usr/bin/env python3
"""R-0687 bundle staging (runs on the M3, reads git only, builds nothing).
For every lane in LANES order, reads components/mesa/pi5/<lane>/FINAL_SERIES from branch claude/pi5-<lane> as committed,
takes each numbered entry's patch file from the same commit, and writes OUT/patches/NNN-<lane>-<file>, OUT/order.tsv
(n, lane, name, file) and OUT/staged.tsv (every entry with its decision). Leaves out entries listed in SKIP, entries whose
line says PENDING (a lane's own "not tested on the Pi yet" mark, e.g. hw24-delta until its o5 run passes), and byte-identical
duplicates of an earlier patch. A lane without FINAL_SERIES is recorded and skipped.
  stage.py REPO OUT SKIPFILE"""
import os, re, subprocess, sys, hashlib
repo, out, skipf = sys.argv[1:4]
LANES = os.environ.get('LANES', 'vk14 perf standards gl46 vkvideo opencl hw khronos').split()
# PIN="vk14=17b2afa standards=210e7e1 ..." freezes a lane at a commit instead of its branch head (R-0687 freeze)
PIN = dict(x.split('=', 1) for x in os.environ.get('PIN', '').split())
def git(*a, binary=False):
    r = subprocess.run(['git', '-C', repo] + list(a), capture_output=True)
    return (r.returncode, r.stdout if binary else r.stdout.decode('utf-8', 'replace'))
skip = {}
for l in open(skipf):
    if l.strip() and not l.startswith('#'):
        p = l.rstrip('\n').split('\t'); skip[(p[0], p[1])] = p[2] if len(p) > 2 else 'skip list'
os.makedirs(os.path.join(out, 'patches'), exist_ok=True)
order, staged, lanes, seen = [], [], [], {}
n = 0
for lane in LANES:
    ref = PIN.get(lane, 'claude/pi5-' + lane)
    rc, sha = git('rev-parse', '--verify', '-q', ref)
    if rc: lanes.append((lane, '-', 'NO_BRANCH')); continue
    sha = sha.strip(); d = 'components/mesa/pi5/%s/' % lane
    rc, fs = git('show', '%s:%sFINAL_SERIES' % (sha, d))
    if rc: lanes.append((lane, sha[:12], 'NO_FINAL_SERIES')); continue
    lanes.append((lane, sha[:12], 'FINAL_SERIES'))
    rc, tree = git('ls-tree', '-r', '--name-only', sha, d); tree = tree.split()
    for line in fs.splitlines():
        if not re.match(r'^\s*\d', line): continue   # numbered entries ("1 | x.patch", "1  x.patch", "0001-x.patch sha")
        m = re.search(r'(\S+\.patch)\b', line)
        if not m: continue
        name = m.group(1)
        why = skip.get((lane, name))
        if not why and re.search(r'\bPENDING\b', line): why = 'marked PENDING in FINAL_SERIES (not Pi-tested yet)'
        path = None
        for cand in (d + name, d + 'patches/' + name):
            if cand in tree: path = cand; break
        if not path:
            hits = [t for t in tree if t.endswith('/' + os.path.basename(name))]
            path = hits[0] if len(hits) == 1 else None
        if why: staged.append((lane, name, path or '-', 'SKIPPED ' + why)); continue
        if not path: staged.append((lane, name, '-', 'MISSING file not found in ' + ref)); continue
        rc, data = git('show', '%s:%s' % (sha, path), binary=True)
        h = hashlib.sha256(data).hexdigest()
        if h in seen: staged.append((lane, name, path, 'DUPLICATE of ' + seen[h])); continue
        n += 1; seen[h] = '%s/%s' % (lane, name)
        f = '%03d-%s-%s' % (n, lane, os.path.basename(name))
        open(os.path.join(out, 'patches', f), 'wb').write(data)
        order.append((n, lane, name, f)); staged.append((lane, name, path, 'STAGED %03d sha256=%s' % (n, h[:16])))
with open(os.path.join(out, 'order.tsv'), 'w') as o:
    for r in order: o.write('%d\t%s\t%s\t%s\n' % r)
with open(os.path.join(out, 'staged.tsv'), 'w') as o:
    for r in lanes: o.write('LANE\t%s\t%s\t%s\n' % r)
    for r in staged: o.write('\t'.join(r) + '\n')
print('STAGE lanes=%d with_series=%d staged=%d skipped=%d' % (len(lanes), sum(1 for l in lanes if l[2] == 'FINAL_SERIES'), len(order), len(staged) - len(order)))
