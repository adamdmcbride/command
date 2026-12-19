#!/usr/bin/env python3
"""Extension gap list for the GL lane.

    ext-gap.py extensions_table.h glcaps.txt [reasons.tsv]

Reference set: every row of Mesa's own src/mesa/main/extensions_table.h (the
tree being built) that applies to the API and version a context of this
build reaches. That is everything the Mesa state tracker can offer, a
superset of what radeonsi, iris, llvmpipe or zink expose. For each API
(core = GLC, compatibility = GLL, ES 2/3 = ES2; ES 1 is not probed) it
prints one GAP line per extension that the build's best context of that
API does not list, with the reason from reasons.tsv if one is recorded.

reasons.tsv: <extension>\t<api or *>\t<reason>. Lines starting # are notes.
"""
import re
import sys


def table(path):
    rows = []
    pat = re.compile(r'^EXT\(\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*(\d+)\)')
    for line in open(path):
        m = pat.match(line)
        if m:
            name, cap, gll, glc, es1, es2, year = m.groups()
            rows.append((name, cap, {'compat': gll, 'core': glc, 'es': es2}))
    return rows


def caps(path):
    best = {}  # api -> (tag, version int)
    exts = {}
    for line in open(path):
        f = line.split()
        if len(f) >= 3 and f[0] == 'EXTCOUNT':
            tag = f[1]
            api = 'es' if tag.startswith('ES') else 'compat' if tag.startswith('COMPAT') else 'core'
            best.setdefault(api, (tag, int(tag[-2:])))
        elif len(f) >= 3 and f[0] == 'EXT':
            exts.setdefault(f[1], set()).add(f[2])
    return best, exts


def main():
    rows = table(sys.argv[1])
    best, exts = caps(sys.argv[2])
    reasons = {}
    if len(sys.argv) > 3:
        for line in open(sys.argv[3]):
            if not line.strip() or line.startswith('#'):
                continue
            f = line.rstrip('\n').split('\t')
            if len(f) >= 3:
                reasons[(f[0], f[1])] = f[2]
    total = {}
    for api in ('core', 'compat', 'es'):
        if api not in best:
            print(f'NOCONTEXT {api}')
            continue
        tag, ver = best[api]
        have = exts.get(tag, set())
        for name, cap, col in rows:
            v = col[api]
            if v == 'x':
                continue
            if v not in ('GLL', 'GLC', 'ES2') and ver < int(v):
                continue
            ext = 'GL_' + name
            if ext in have:
                continue
            why = reasons.get((ext, api)) or reasons.get((ext, '*')) or 'TODO'
            total[api] = total.get(api, 0) + 1
            print(f'GAP {api} {tag} {ext} cap={cap} reason={why}')
    for api in ('core', 'compat', 'es'):
        if api in best:
            print(f'GAPCOUNT {api} {best[api][0]} {total.get(api, 0)} '
                  f'(exposed {len(exts.get(best[api][0], ()))})')


main()
