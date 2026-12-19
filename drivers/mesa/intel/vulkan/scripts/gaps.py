#!/usr/bin/env python3
"""List every gap between a vkdump.json and Khronos/LunarG/Android profile JSONs.
  gaps.py vk.xml dump.json [--profiles DIR] [--only NAME,...] [--json]
Each gap line: PROFILE  CAPABILITY  KIND  WHAT  have=..  need=..
Profiles default to vk14/profiles/*.json. Comparison direction comes from vk.xml limittype."""
import glob
import json
import os
import sys
import xml.etree.ElementTree as ET

args = sys.argv[1:]
vkxml, dumpf = args[0], args[1]
here = os.path.dirname(os.path.abspath(__file__))
pdir = os.path.join(here, '..', 'profiles')
only = None
as_json = '--json' in args
if '--profiles' in args:
    pdir = args[args.index('--profiles') + 1]
if '--only' in args:
    only = set(args[args.index('--only') + 1].split(','))

reg = ET.parse(vkxml).getroot()
alias = {}
structs = {}
for t in reg.find('types'):
    if t.tag != 'type':
        continue
    n = t.get('name')
    if t.get('alias'):
        alias[n] = t.get('alias')
    elif t.get('category') == 'struct':
        structs[n] = {m.find('name').text: (m.find('type').text, m.get('limittype', ''))
                      for m in t.findall('member')}
enumval = {}
for en in reg.findall('enums'):
    for e in en.findall('enum'):
        if e.get('value') is not None:
            v = e.get('value')
            try:
                enumval[e.get('name')] = int(v, 0)
            except ValueError:
                pass
        elif e.get('bitpos') is not None:
            enumval[e.get('name')] = 1 << int(e.get('bitpos'))
for e in reg.iter('enum'):
    if e.get('extends'):
        if e.get('bitpos') is not None:
            enumval[e.get('name')] = 1 << int(e.get('bitpos'))
        elif e.get('offset') is not None:
            extnum = int(e.get('extnumber') or 0)
            if not extnum:
                # find the owning extension number
                pass
            if extnum:
                v = 1000000000 + (extnum - 1) * 1000 + int(e.get('offset'))
                enumval[e.get('name')] = -v if e.get('dir') == '-' else v
        elif e.get('value') is not None:
            try:
                enumval[e.get('name')] = int(e.get('value'), 0)
            except ValueError:
                pass
for x in reg.find('extensions'):
    num = int(x.get('number'))
    for e in x.iter('enum'):
        if e.get('offset') is not None and e.get('extends'):
            n = int(e.get('extnumber') or num)
            v = 1000000000 + (n - 1) * 1000 + int(e.get('offset'))
            enumval[e.get('name')] = -v if e.get('dir') == '-' else v
for e in list(reg.iter('enum')):
    if e.get('alias') and e.get('alias') in enumval:
        enumval[e.get('name')] = enumval[e.get('alias')]

dump = json.load(open(dumpf))
dexts = dict(dump['deviceExtensions'])
iexts = dump.get('instanceExtensions', {})
dexts_only = dict(dexts)
for k, v in iexts.items():
    dexts.setdefault(k, v)
api = dump['apiVersion']

def canon(s):
    while s in alias:
        s = alias[s]
    return s

def find_member(section, sname, member):
    """value of member of struct sname in dump[section]; falls back to any dumped struct
    with that member (promoted structs: VkPhysicalDeviceVulkan1xFeatures and the like)."""
    d = dump[section]
    c = canon(sname)
    for k in (sname, c):
        if k in d and member in d[k]:
            return d[k][member], k
    for k, v in d.items():
        if isinstance(v, dict) and member in v and (k.startswith('VkPhysicalDeviceVulkan') or canon(k) == c):
            return v[member], k
    for k, v in d.items():
        if isinstance(v, dict) and member in v:
            return v[member], k
    return None, None

def tonum(v):
    if isinstance(v, bool):
        return int(v)
    if isinstance(v, str):
        return enumval.get(v)
    if isinstance(v, list) and all(isinstance(x, str) for x in v):
        m = 0
        for x in v:
            m |= enumval.get(x, 0)
        return m
    return v

def cmp_prop(sname, member, have, need, limittype, path):
    """returns None if ok, else a reason"""
    if isinstance(need, dict):
        sub = structs.get(canon(structs.get(canon(sname), {}).get(member, ('', ''))[0]), {})
        for k, v in need.items():
            r = cmp_prop(structs.get(canon(sname), {}).get(member, ('',))[0], k, (have or {}).get(k), v,
                         sub.get(k, ('', ''))[1], path + '.' + k)
            if r:
                return r
        return None
    if have is None:
        return f'{path} not reported'
    lt = (limittype or '').split(',')
    if isinstance(need, list) and need and not all(isinstance(x, str) for x in need):
        if 'range' in lt:
            if not (have[0] <= need[0] and have[1] >= need[1]):
                return f'{path} have={have} need range covering {need}'
            return None
        for i, (h, n) in enumerate(zip(have, need)):
            r = cmp_prop(sname, member, h, n, limittype, f'{path}[{i}]')
            if r:
                return r
        return None
    n = tonum(need)
    h = have
    if isinstance(h, bool):
        h = int(h)
    if 'bitmask' in lt or (isinstance(need, list)):
        if n is None or (h & n) != n:
            return f'{path} have={hex(h)} missing bits {need if isinstance(need, list) else hex(n)} ({hex((n or 0) & ~h)})'
        return None
    if isinstance(need, bool):
        if need and not h:
            return f'{path} have=false need=true'
        return None
    if 'max' in lt or 'bits' in lt:
        if h < n:
            return f'{path} have={have} need>={need}'
    elif 'min' in lt:
        if h > n:
            return f'{path} have={have} need<={need}'
    else:
        if h != n:
            return f'{path} have={have} need={need} (exact)'
    return None

def depends_ok(dep):
    for alt in dep.split(','):
        alt = alt.strip()
        if '::' in alt:
            s, m = alt.split('::')
            v, _ = find_member('features', s, m)
            if v:
                return True
        elif alt.startswith('VK_VERSION_'):
            mj, mn = alt[len('VK_VERSION_'):].split('_')
            if api >= ((int(mj) << 22) | (int(mn) << 12)):
                return True
        elif alt in dexts:
            return True
    return False

def check_cap(cap):
    gaps = []
    if 'depends' in cap and not depends_ok(cap['depends']):
        return gaps, True
    for e, ver in cap.get('extensions', {}).items():
        if e not in dexts:
            gaps.append(('extension', e, 'missing'))
        elif dexts[e] < ver:
            gaps.append(('extension', e, f'specVersion {dexts[e]} < {ver}'))
    for s, mem in cap.get('features', {}).items():
        for m, want in mem.items():
            if not want:
                continue
            v, where = find_member('features', s, m)
            if not v:
                gaps.append(('feature', f'{s}::{m}', 'not reported' if v is None else 'false'))
    for s, mem in cap.get('properties', {}).items():
        sd = structs.get(canon(s), {})
        for m, want in mem.items():
            if isinstance(want, dict):
                have = dump['properties'].get(s, dump['properties'].get(canon(s), {})).get(m)
                sub = structs.get(canon(sd.get(m, ('', ''))[0]), {})
                for k, w in want.items():
                    r = cmp_prop(sd.get(m, ('',))[0], k, (have or {}).get(k), w, sub.get(k, ('', ''))[1], f'{s}.{m}.{k}')
                    if r:
                        gaps.append(('limit', f'{s}.{m}.{k}', r.split(' ', 1)[1] if ' ' in r else r))
                continue
            have, where = find_member('properties', s, m)
            r = cmp_prop(s, m, have, want, sd.get(m, ('', ''))[1], f'{s}.{m}')
            if r:
                gaps.append(('property', f'{s}.{m}', r.split(' ', 1)[1] if ' ' in r else r))
    for f, fp in cap.get('formats', {}).items():
        have = dump['formats'].get(f)
        for sname, tilings in fp.items():
            for til, bits in tilings.items():
                n = tonum(bits) or 0
                h = (have or {}).get(til, 0)
                if (h & n) != n:
                    miss = [b for b in bits if not (h & enumval.get(b, 0))]
                    gaps.append(('format', f'{f}.{til}', 'missing ' + ' '.join(x.replace('VK_FORMAT_FEATURE_', '') for x in miss)))
    return gaps, False

known = {}
kf = os.path.join(here, '..', 'known-gaps.tsv')
if os.path.exists(kf):
    for line in open(kf):
        if line.strip() and not line.startswith('#'):
            k, why = line.rstrip('\n').split('\t', 1)
            known[k] = why
files = sorted(glob.glob(os.path.join(pdir, '*.json')))
allprof = {}
for fn in files:
    d = json.load(open(fn))
    for pname, prof in d['profiles'].items():
        allprof[pname] = (prof, d['capabilities'])
def parents(pname):
    out = []
    for q in allprof[pname][0].get('profiles', []):
        out += parents(q) + [q]
    # the LunarG minimum requirements for 1.N include 1.0 .. 1.N-1
    if pname.startswith('VP_LUNARG_minimum_requirements_1_'):
        n = int(pname[-1])
        out += [f'VP_LUNARG_minimum_requirements_1_{i}' for i in range(n)]
    return out
report = []
for fn in files:
    d = json.load(open(fn))
    caps = d['capabilities']
    for pname, prof in d['profiles'].items():
        if only and pname not in only:
            continue
        pg = []
        for c in prof['capabilities']:
            if isinstance(c, list):
                best = None
                for alt in c:
                    g, _ = check_cap(caps[alt])
                    if best is None or len(g) < len(best[1]):
                        best = (alt, g)
                for g in best[1]:
                    pg.append((best[0] + ' (best of ' + str(len(c)) + ')',) + g)
            else:
                g, skipped = check_cap(caps[c])
                for x in g:
                    pg.append((c,) + x)
        report.append((pname, prof.get('api-version'), pg, parents(pname)))

if as_json:
    json.dump([{'profile': p, 'api': a, 'gaps': g, 'includes': inc} for p, a, g, inc in report], sys.stdout, indent=1)
    sys.exit(0)
own = {p: g for p, a, g, inc in report}
tot = open_ = 0
for pname, av, pg, inc in report:
    inherited = sum(len(own.get(q, [])) for q in inc)
    nk = sum(1 for g in pg if g[2] in known)
    print(f'== {pname} (api {av}): {len(pg)} own gaps ({len(pg) - nk} open, {nk} hardware/platform), +{inherited} from {",".join(inc) or "none"}')
    for g in pg:
        why = known.get(g[2])
        print('  ' + '  '.join(g) + (f'   [BLOCKED: {why}]' if why else ''))
    tot += len(pg); open_ += len(pg) - nk
print(f'TOTAL gaps={tot} open={open_} blocked={tot - open_} device api={dump["apiVersionString"]} device extensions={len(dexts_only)}')
