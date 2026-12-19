# Splits the Khronos WebGL CTS (sdk/tests 00_test_list.txt tree) for one harness version into parts of at most
# N pages, grouped by directory, and prints one line per part: "<name> <include list>" where the include list
# is the harness's comma-separated regex list (each a page path, escaped). Usage: parts.py <tests dir> <1.0.4|2.0.1> [N]
import os, re, sys
root, ver, N = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 80
def vt(v): return tuple(int(x) for x in v.split('.'))
V = vt(ver)
pages = []
def walk(lst):
    d = os.path.dirname(lst)
    for line in open(os.path.join(root, lst)):
        line = line.split('//')[0].strip()
        if not line: continue
        toks = line.split(); name = toks[-1]; ok = True; i = 0
        while i < len(toks) - 1:
            if toks[i] == '--min-version' and V < vt(toks[i + 1]): ok = False
            if toks[i] == '--max-version' and V > vt(toks[i + 1]): ok = False
            i += 2 if toks[i].startswith('--') and toks[i] in ('--min-version', '--max-version') else 1
        if not ok: continue
        p = os.path.normpath(os.path.join(d, name))
        if p.endswith('.txt'): walk(p)
        else: pages.append(p)
walk('00_test_list.txt')
groups = {}
for p in pages:
    parts = p.split('/'); key = '/'.join(parts[:3] if len(parts) > 3 else parts[:2])
    groups.setdefault(key, []).append(p)
for key, ps in groups.items():
    for c in range(0, len(ps), N):
        chunk = ps[c:c + N]; name = key.replace('/', '_') + ('' if len(ps) <= N else '-%02d' % (c // N))
        print(name, len(chunk), ','.join(re.escape(x) + '$' for x in chunk) if len(ps) > N else re.escape(key + '/'))
