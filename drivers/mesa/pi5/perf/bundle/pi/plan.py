#!/usr/bin/env python3
"""R-0687 full run plan on the Pi (no GPU use). Writes F/plan.tsv (item order) and F/items/<id>/{kind,cwd,cmd,env,cases.txt,
held.tsv,display}. Order: Mesa CTS (dEQP-VK vk-default, GL/ES Khronos and AOSP mustpass, dEQP-EGL mustpass), OpenCL CTS full
list, the standards lane's FINAL_TESTS probes, then the Khronos lane's suite parts (suite.sh list).
Official mustpass lists only. GL/ES lists run once each with the first os="any" configuration in their mustpass.xml
(cts-runner repeats the main lists in more surface configurations; android-only configurations are not run).
  plan.py F"""
import os, re, sys, glob, subprocess, xml.etree.ElementTree as ET
F = sys.argv[1]; K = F + '/kit'; H = os.path.expanduser('~')
held = [re.compile(l.strip()) for l in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'held.txt'))
        if l.strip() and not l.startswith('#')]
plan = []
def item(id, kind, cwd, cmd, env, cases=None, display=False, prefix=''):
    if id in plan:
        sys.exit('Duplicate plan item before writing cases: ' + id)
    d = os.path.join(F, 'items', id); os.makedirs(d, exist_ok=True)
    open(d + '/kind', 'w').write(kind + '\n'); open(d + '/cwd', 'w').write(cwd + '\n'); open(d + '/cmd', 'w').write(cmd + '\n')
    open(d + '/env', 'w').write(''.join(e + '\n' for e in env))
    if display: open(d + '/display', 'w').write('x11\n')
    if cases is not None:
        keep, hold = [], []
        for c in cases:
            (hold if any(h.search(prefix + c) for h in held) else keep).append(c)
        open(d + '/cases.txt', 'w').write(''.join(c + '\n' for c in keep))
        open(d + '/held.tsv', 'w').write(''.join(c + '\tHELD\n' for c in hold))
    plan.append(id)
def lines(p): return [l.strip() for l in open(p) if l.strip() and not l.startswith('#')]
vkenv = ['VK_DRIVER_FILES=%s/icd.json' % K, 'LD_LIBRARY_PATH=%s/vkloader' % K, 'MESA_SHADER_CACHE_DISABLE=true', 'HOME=%s/home' % F]
glenv = ['__EGL_VENDOR_LIBRARY_FILENAMES=%s/egl.json' % K, 'LD_LIBRARY_PATH=%s/lib' % K, 'LIBGL_DRIVERS_PATH=%s/lib/dri' % K,
         'GBM_BACKENDS_PATH=%s/lib/gbm' % K, 'MESA_SHADER_CACHE_DISABLE=true', 'HOME=%s/home' % F]
deqp_common = '--deqp-log-images=disable --deqp-log-shader-sources=disable --deqp-watchdog=enable'
# --- dEQP-VK, vk-default mustpass (one item per group file), the Vulkan lane's command line, no display
S = H + '/cts-combined/suite'
for g in lines(S + '/vk-default.txt'):
    name = os.path.basename(g)[:-4]
    env = vkenv + (['V3DV_RT=1'] if name in ('ray-query', 'ray-tracing-pipeline') else [])
    # api.txt and shader-object/api.txt have separate cases, results and DONE markers.
    item('vk-' + g.removeprefix('vk-default/')[:-4].replace('/', '+'), 'deqp', S, './deqp-vk %s --deqp-terminate-on-device-lost=enable' % deqp_common, env, lines(S + '/' + g))
# --- GL / ES / EGL mustpass from the glcts tree's own data
G = H + '/claude-combined/glcts'; MP = G + '/gl_cts/data/mustpass'
def mustpass(xmlpath, prefix, exe, cwd, extra=''):
    seen = set()
    for c in ET.parse(xmlpath).getroot().iter('Configuration'):
        f = c.get('caseListFile')
        if c.get('os') != 'any' or f in seen: continue
        seen.add(f)
        args = re.sub(r'--deqp-watchdog=\S+', '', c.get('commandLine', ''))
        cases = lines(os.path.join(os.path.dirname(xmlpath), f))
        item('%s-%s' % (prefix, f[:-4]), 'deqp', cwd, '%s %s %s %s' % (exe, extra, args, deqp_common), glenv, cases, display=True)
for sub, pre in (('gl/khronos_mustpass/main', 'gl'), ('gl/khronos_mustpass_noctx/main', 'glnoctx'), ('gl/khronos_mustpass_single/main', 'glsingle'),
                 ('gles/khronos_mustpass/main', 'gles'), ('gles/khronos_mustpass_noctx/main', 'glesnoctx'), ('gles/khronos_mustpass_single/main', 'glessingle'),
                 ('gles/aosp_mustpass/main', 'aosp')):
    x = os.path.join(MP, sub, 'mustpass.xml')
    if os.path.exists(x): mustpass(x, pre, './glcts', G, '--deqp-gl-context-type=egl')
E = H + '/claude-perf/deqp-egl'
mustpass(os.path.join(MP, 'egl/aosp_mustpass/main/mustpass.xml'), 'egl', './deqp-egl', E)
# --- OpenCL CTS: the OpenCL lane's cts-full.sh "safe" mode (CTS main, every CSV part but the hang-risk ones, conversions
# in two halves). It takes ~/claude-gpu.lock itself, one part per turn (<= 19 min, timeout -k 10), so it is a "selflock" item.
# Its "reset" parts (Half Ops, C11 Atomics, Basic, Workgroups) are held for reset slots.
n = 0
item('cl-safe', 'selflock', H + '/claude-opencl', '%s/cts-full.sh %s/kit-cl %s/items/cl-safe/out safe' % (os.path.dirname(os.path.abspath(__file__)), K, F), [])
open(os.path.join(F, 'items', 'cl-safe', 'held.tsv'), 'w').write(''.join('cl:%s\tHELD (cts-full.sh reset part)\n' % t for t in ('Half Ops', 'C11 Atomics', 'Basic', 'Workgroups')))
# --- Vulkan lane tools (claude/pi5-vk14 tools/), run against the bundled V3DV from the newest ~/claude-vk14/v* kit dir that
# has them (VK14_TOOLDIR overrides); outputs go to this run's item dir, nothing is written into the lane's dir. tools/lost and the FFV1 decode are reset-slot only and never run here.
V = os.environ.get('VK14_TOOLDIR') or next((d for d in sorted(glob.glob(H + '/claude-vk14/v[0-9]*'), key=lambda x: int(re.sub(r'\D', '', os.path.basename(x)) or 0), reverse=True)
                                          if os.path.exists(d + '/memtypes')), H + '/claude-vk14/v133')
vktools = 'memtypes rtpipe2 tesslast rtbuild q2rtx minmax fp64 misc texoff pstats hostptr ycbcrarr'
item('vk14-tools', 'lane', V, 'for t in %s; do [ -x ./$t ] || { echo "MISSING $t in $PWD"; continue; }; timeout 300 env VKT_GPU=1 ./$t %s/lib/libvulkan_broadcom.so ./spv > %s/items/vk14-tools/$t.out 2>&1; echo "TOOL $t rc=$? fails=$(grep -c "^FAIL" %s/items/vk14-tools/$t.out) $(tail -n 1 %s/items/vk14-tools/$t.out)"; grep "^FAIL" %s/items/vk14-tools/$t.out | head -5; done' % (vktools, K, F, F, F, F), vkenv)
# --- standards lane FINAL_TESTS (A probes and fault injection, B EGL probes, D VA-API); dEQP-EGL is the mustpass item above
ST = H + '/claude-standards'
stenv = ['KIT=%s/kit' % K, 'LD_LIBRARY_PATH=%s/kit' % K, '__EGL_VENDOR_LIBRARY_FILENAMES=%s/kit/egl.json' % K,
         'MESA_SHADER_CACHE_DISABLE=true', 'HOME=%s/home' % F]
probes = 'esreg esext3 esext4 esext5 esext6 srgbov esext f32probe yuvt2 snorm memobj mvprobe msrtt msinterp clock sepxfb tesscount tessmulti'
item('std-A-probes', 'lane', ST, 'for b in %s; do echo "== $b"; [ -x bin/$b ] || { echo "MISSING bin/$b"; continue; }; timeout 150 bin/$b; echo "rc=$?"; done' % probes, stenv)
item('std-A-fault', 'lane', ST, 'for s in CL:1 CL:3 CL:8 tile_alloc:1 tile_alloc:4 TSDA:1 TSDA:4 query:1 resource:2 resource:12 resource:40; do echo "== V3D_FAIL_BO=$s"; V3D_FAIL_BO=$s timeout 120 bin/esreg; echo "rc=$?"; done', stenv)
item('std-B-egl', 'lane', ST, 'timeout 300 bin/eglcs surfaceless; echo "rc=$?"; timeout 300 bin/extlist2; echo "rc=$?"', stenv)
item('std-C-eglcs-screen', 'lane', ST, '/usr/local/bin/command-kde-run --wait env XDG_RUNTIME_DIR=%s/rt WAYLAND_DISPLAY=/run/command-kde/kde02 timeout 300 bin/eglcs wayland; echo "rc=$?"' % F, stenv)
item('std-D-va1080', 'lane', ST, './pi-va.sh 1920x1080 120 main 30; echo "rc=$?"', stenv)
item('std-D-va4k', 'lane', ST, 'f=$(awk "/^CmaFree/{print \\$2}" /proc/meminfo); if [ "$f" -lt 256000 ]; then echo "SKIP 4K Main10: CmaFree ${f} kB < 250 MB"; else ./pi-va.sh 3840x2160 60 main10 30; echo "rc=$?"; fi', stenv)
item('std-D-vagi', 'lane', ST, './va-gi.sh; echo "rc=$?"; ./va-msp.sh; echo "rc=$?"', stenv)
# --- Khronos lane suites, cheapest first
try:
    parts = subprocess.run([H + '/claude-khronos/env/suite.sh', 'list'], capture_output=True, text=True, timeout=600).stdout.split()
except Exception as e: parts = []; print('KHR list failed:', e)
khenv = glenv[:4] + ['VK_DRIVER_FILES=%s/icd.json' % K, 'OCL_ICD_VENDORS=%s/icd' % K, 'RUSTICL_ENABLE=v3d']
khenv[1] = 'LD_LIBRARY_PATH=%s/kit-cl:%s/lib' % (K, K)
for p in parts: item('khr-' + p, 'khr', H + '/claude-khronos/env', p, khenv)
open(F + '/plan.tsv', 'w').write(''.join(i + '\n' for i in plan))
tot = sum(len(lines(os.path.join(F, 'items', i, 'cases.txt'))) for i in plan if os.path.exists(os.path.join(F, 'items', i, 'cases.txt')))
hld = sum(len(lines(os.path.join(F, 'items', i, 'held.tsv'))) for i in plan if os.path.exists(os.path.join(F, 'items', i, 'held.tsv')))
print('PLAN items=%d deqp_cases=%d held=%d cl=%d khr=%d' % (len(plan), tot, hld, n, len(parts)))
