#!/usr/bin/env python3
# lfs-fetch: replaces Git LFS pointer files under <dir> of a checkout with their objects, fetched through
# the repository's LFS batch API (no git-lfs needed). Every object is checked against its pointer's
# sha256 oid and size before the pointer is replaced. Prints "<sha256> <size> <path>" per file.
# Usage: lfs-fetch.py <repo-url> <checkout> <subdir>
import hashlib, json, os, sys, urllib.request

url, root, sub = sys.argv[1], sys.argv[2], sys.argv[3]
ptrs = {}
for d, _, fs in os.walk(os.path.join(root, sub)):
    for f in fs:
        p = os.path.join(d, f)
        with open(p, 'rb') as h: head = h.read(200)
        if head.startswith(b'version https://git-lfs.github.com/spec/v1'):
            kv = dict(l.split(' ', 1) for l in open(p).read().splitlines() if ' ' in l)
            ptrs.setdefault(kv['oid'].split(':', 1)[1], []).append((p, int(kv['size'])))
objs = [{'oid': o, 'size': v[0][1]} for o, v in ptrs.items()]
bad = 0
for i in range(0, len(objs), 50):
    req = urllib.request.Request(url.rstrip('/') + '/info/lfs/objects/batch', method='POST',
        data=json.dumps({'operation': 'download', 'transfers': ['basic'], 'objects': objs[i:i + 50]}).encode(),
        headers={'Accept': 'application/vnd.git-lfs+json', 'Content-Type': 'application/vnd.git-lfs+json'})
    for o in json.load(urllib.request.urlopen(req))['objects']:
        a = o.get('actions', {}).get('download')
        if not a: print('MISSING', o['oid'], o.get('error')); bad += 1; continue
        data = urllib.request.urlopen(urllib.request.Request(a['href'], headers=a.get('header', {}))).read()
        if hashlib.sha256(data).hexdigest() != o['oid'] or len(data) != o['size']:
            print('BADHASH', o['oid']); bad += 1; continue
        for p, _ in ptrs[o['oid']]:
            with open(p + '.lfstmp', 'wb') as h: h.write(data)
            os.replace(p + '.lfstmp', p)
            print(o['oid'], o['size'], os.path.relpath(p, root))
print(f'TOTAL objects {len(objs)} files {sum(len(v) for v in ptrs.values())} bad {bad}')
sys.exit(1 if bad else 0)
