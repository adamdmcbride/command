# For each catalog JSON: how many files it names (res://, or paths relative to the project or the JSON) and their size.
import os, re, sys, json
root = sys.argv[1]
pat = re.compile(r'"((?:res://)?[A-Za-z0-9_./-]+\.(?:glb|gltf|png|jpg|webp|ktx2|dds|scn|tscn|res|tres|bin|json|exr|svg|ogg|wav))"')
for cat in sys.argv[2:]:
    full = os.path.join(root, cat); base = os.path.dirname(full)
    if not os.path.isfile(full): print('NOFILE', cat); continue
    txt = open(full, errors='replace').read(); files = set()
    for m in pat.findall(txt):
        p = m[6:] if m.startswith('res://') else m
        for c in (os.path.join(root, p), os.path.join(base, p)):
            if os.path.isfile(c): files.add(os.path.realpath(c)); break
    size = sum(os.path.getsize(f) for f in files)
    print(f'{size/1e6:9.1f} MB {len(files):6d} files  {cat}')
    with open('/tmp/claude-intel-perf-cat-' + cat.replace('/', '_') + '.txt', 'w') as o:
        for f in sorted(files): o.write(os.path.relpath(f, os.path.realpath(root)) + '\n')
