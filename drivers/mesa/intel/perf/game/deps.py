# Read-only dependency closure for a Godot project: prints files, directory references and sizes.
import os, re, sys
root = sys.argv[1]; starts = sys.argv[2:]
pat = re.compile(r'res://([^"\'\s\)\]\}%,]+)')
seen, dirs, missing = set(), {}, set()
todo = list(starts)
pg = open(os.path.join(root, 'project.godot'), errors='replace').read()
todo += pat.findall(pg) + ['project.godot']
for f in os.listdir(root):
    if f.endswith('.gdextension'): todo.append(f)
while todo:
    p = todo.pop().rstrip('/').lstrip('*')
    if p in seen: continue
    seen.add(p); full = os.path.join(root, p)
    if os.path.isdir(full):
        dirs[p] = dirs.get(p, 0); continue
    if not os.path.isfile(full):
        missing.add(p); continue
    if os.path.isfile(full + '.import'): seen.add(p + '.import')
    if os.path.isfile(full + '.uid'): seen.add(p + '.uid')
    ext = p.rsplit('.', 1)[-1]
    if ext in ('gd', 'tscn', 'tres', 'gdshader', 'gdshaderinc', 'godot', 'gdextension', 'json', 'cfg', 'material'):
        try: txt = open(full, errors='replace').read()
        except Exception: continue
        if ext == 'json' and os.path.getsize(full) > 4_000_000: continue
        for m in pat.findall(txt): todo.append(m)
        if ext == 'gdextension':
            for m in re.findall(r'"res://([^"]+x86_64[^"]*)"', txt): todo.append(m)
files = sorted(s for s in seen if os.path.isfile(os.path.join(root, s)))
tot = sum(os.path.getsize(os.path.join(root, f)) for f in files)
def dsize(d):
    t = 0
    for a, _, fs in os.walk(os.path.join(root, d)):
        for f in fs: t += os.path.getsize(os.path.join(a, f))
    return t
print(f'FILES {len(files)} {tot/1e6:.1f} MB')
for d in sorted(dirs): print(f'DIR {dsize(d)/1e6:.1f} MB {d}')
print('MISSING', len(missing)); [print('  M', m) for m in sorted(missing)[:40]]
with open('/dev/stdout', 'w') as o: pass
for f in files: print('F', f)
