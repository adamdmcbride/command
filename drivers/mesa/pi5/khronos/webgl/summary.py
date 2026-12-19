# Summarises Khronos WebGL harness result files (the text the harness POSTs to /finish): counts only pages that
# ran (pages outside a part's include list are reported "skipped" by the harness and ignored here).
# Usage: summary.py <result.txt...>  -> one line per file + TOTAL; -v lists failing/timed-out pages.
import json, re, sys
v = '-v' in sys.argv; files = [a for a in sys.argv[1:] if a != '-v']
T = [0] * 6; bad = []
for f in files:
    c = [0] * 6
    for m in re.finditer(r'^\s*"([^"]+\.html)":(\{[^}]*\})', open(f, errors='replace').read(), re.M):
        r = json.loads(m.group(2))
        if r.get('skipped', 0) and not r.get('successful', 0): continue
        c[0] += 1; ok = r['failed'] == 0 and r['timedOut'] == 0; c[1] += ok
        c[2] += r['successful']; c[3] += r['failed']; c[4] += r['timedOut']; c[5] += r['subtests']
        if not ok: bad.append('%s failed=%d timedOut=%d of %d' % (m.group(1), r['failed'], r['timedOut'], r['subtests']))
    T = [a + b for a, b in zip(T, c)]
    print('%s pages=%d pages_pass=%d subtests_pass=%d fail=%d timeout=%d' % (f.rsplit('/', 1)[-1], c[0], c[1], c[2], c[3], c[4]))
print('TOTAL pages=%d pages_pass=%d subtests=%d pass=%d fail=%d timeout=%d' % (T[0], T[1], T[5], T[2], T[3], T[4]))
if v: print('\n'.join(bad))
