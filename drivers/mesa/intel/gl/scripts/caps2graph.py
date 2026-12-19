#!/usr/bin/env python3
"""caps-dump.sh raw text -> caps-<kit>.graph (GRAPH_CAPS_FORMAT.md, claude/pi5-driver-source) + caps-<kit>.json.

  caps2graph.py RAW KIT W H PASSED_TOKENS_FILE OUTDIR

The .graph machine line carries only approved tokens whose conformance part passed on this kit
(PASSED_TOKENS_FILE: one token per line, each with the run that proved it); everything the
drivers report goes to the JSON, with the limits that would make the graph drop a pass.
"""
import json, re, sys

raw, kit, w, h, passed_f, outdir = sys.argv[1:7]
text = open(raw).read()
sec = {}
for m in re.finditer(r'^== ([^\n]+)\n(.*?)(?=^== |\Z)', text, re.S | re.M):
    sec[m.group(1).strip()] = m.group(2)

def grab(pat, s, d=None):
    m = re.search(pat, s, re.M)
    return m.group(1).strip() if m else d

egl = sec.get('EGL surfaceless', '')
j = {'kit': kit, 'device': 'Intel Iris 5100 (Haswell GT3, Gen7.5, 8086:0a2e), MacBookPro11,1',
     'egl': {'version': grab(r'^EGL version string: (.*)', egl),
             'extensions': sorted(set(re.findall(r'EGL_[A-Za-z0-9_]+', (re.search(r'^EGL extensions string:\n(.*?)\n(?=\S)', egl, re.S | re.M) or re.search('', '')).group(1) or '' or '')))}}
for api, key in (('glcore', 'OpenGL core profile'), ('glcompat', 'OpenGL compatibility profile'), ('gles', 'OpenGL ES profile')):
    v = grab(r'^%s version: (.*)' % key, egl)
    sl = grab(r'^%s shading language version: (.*)' % key, egl)
    ext_block = re.search(r'^%s extensions:\n(.*?)(?:\n\n|\n\S)' % key, egl, re.S | re.M)
    exts = sorted(set(re.findall(r'GL_[A-Za-z0-9_]+', ext_block.group(1)))) if ext_block else []
    j[api] = {'version': v, 'glsl': sl, 'extensions': exts}
for api in ('glcore', 'glcompat', 'gles3'):
    lim = {}
    for m in re.finditer(r'^\s+(GL_[A-Z0-9_]+)\s*=\s*(.+)$', sec.get('limits ' + api, ''), re.M):
        lim[m.group(1)] = m.group(2).strip()
    j.setdefault('limits', {})[api] = lim
cl = sec.get('clinfo', '')
j['opencl'] = {k: grab(r'^\s+%s\s+(.*)' % re.escape(k), cl) for k in (
    'Platform Version', 'Device Name', 'Device Version', 'Device OpenCL C Version', 'Driver Version',
    'Max compute units', 'Max clock frequency', 'Address bits', 'Global memory size', 'Max memory allocation',
    'Local memory size', 'Max work group size', 'Double-precision Floating-point support',
    'Generic address space support', 'Shared Virtual Memory (SVM) capabilities')}
j['opencl']['extensions'] = sorted(set(re.findall(r'\bcl_[a-z0-9_]+', grab(r'Device Extensions\s+(.*)', cl, '') or '')))
va = sec.get('vainfo', '')
j['video'] = {'driver': grab(r'Driver version: (.*)', va),
              'profiles': sorted(set(re.findall(r'^\s*(VAProfile\w+)\s*[:/]\s*(VAEntrypoint\w+)', va, re.M)))}
passed = [l.split()[0] for l in open(passed_f) if l.strip() and not l.startswith('#')]
j['graph_tokens'] = passed
# Limits that would make the graph skip or fall back on this GPU; each is a driver limit to remove.
lim = j['limits']['glcore']
def li(n):
    try: return int(lim.get(n, '0').split()[0])
    except ValueError: return 0
j['graph_limits'] = [
    'sampled images per stage %d (GL_MAX_TEXTURE_IMAGE_UNITS); passes needing 48+ skip' % li('GL_MAX_TEXTURE_IMAGE_UNITS'),
    'no native float16 ALU on Gen7.5 (half is converted to/from fp32): token float16 not claimed',
    'OpenCL generic address space: %s (tagged 32-bit generic pointers in series-cl14, testing)' % j['opencl'].get('Generic address space support'),
    'OpenCL SVM/USM: none (aliasing PPGTT, 31-bit shared GTT; needs HSW full PPGTT, owner kernel decision): cl_usm_device, cl_usm_shared, cl_sycl not possible today',
    'OpenCL C version reported %s with OpenCL 3.1 device (3.0 features gated per device)' % j['opencl'].get('Device OpenCL C Version'),
    'max single CL allocation %s of 2 GiB GTT' % j['opencl'].get('Max memory allocation'),
]
# Core requirements of the API come straight from the dump (GRAPH_CAPS_FORMAT.md 3a); feature
# tokens wait for their CTS group (PASSED_TOKENS_FILE).
core = []
glv = j['glcore']['version'] or ''
if glv[:3] >= '4.3':
    core += ['gl_compute', 'gl_storage_images']
n = li('GL_MAX_TEXTURE_IMAGE_UNITS')
core += ['gl_sampled_images_%d' % t for t in (16, 32, 48, 64, 96, 128) if n >= t]
esv = j['gles']['version'] or ''
if 'ES 3.1' in esv or 'ES 3.2' in esv:
    core += ['gles_compute', 'gles_storage_images']
passed = core + [t for t in passed if t not in core]
j['graph_tokens'] = passed
key = 'Intel(R) Iris(R) Graphics 5100 (HSW GT3) | %s | %sx%s' % (kit, w, h)
lines = ['machine key="%s" api=vulkan has=%s' % (key, ','.join(passed))]
open('%s/caps-%s.graph' % (outdir, kit), 'w').write('\n'.join(lines) + '\n')
json.dump(j, open('%s/caps-%s.json' % (outdir, kit), 'w'), indent=1, sort_keys=True)
print('wrote', outdir + '/caps-%s.graph' % kit, len(passed), 'tokens;', 'GL', j['glcore']['version'], 'ES', j['gles']['version'], 'CL', j['opencl']['Device Version'])
