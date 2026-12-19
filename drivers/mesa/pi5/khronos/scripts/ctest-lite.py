#!/usr/bin/env python3
# ctest-lite: runs the tests a CMake build tree registers (CTestTestfile.cmake) on machines that have
# no cmake/ctest, such as the Command OS MacBook. Handles add_test, subdirs and the WORKING_DIRECTORY,
# ENVIRONMENT, WILL_FAIL and DISABLED properties; drops a baked-in qemu cross emulator; runs each
# gtest_discover_tests() binary as one test (its own [PASSED]/[FAILED] counts are reported); replaces the
# `cmake -P launch.cmake <runs> <prog> args` wrapper (KTX) by running <prog> <runs> times.
# Usage: ctest-lite.py <build-dir> [-j N] [-R regex] [-E regex] [--map FROM=TO ...]
import os, re, shlex, subprocess, sys, concurrent.futures as cf

def toks(s):
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c.isspace(): i += 1; continue
        m = re.match(r'\[(=*)\[', s[i:])
        if m:
            end = s.index(']' + m.group(1) + ']', i); out.append(s[i + len(m.group(0)):end]); i = end + len(m.group(1)) + 2; continue
        if c == '"':
            j, buf = i + 1, ''
            while s[j] != '"':
                if s[j] == '\\': buf += s[j + 1]; j += 2
                else: buf += s[j]; j += 1
            out.append(buf); i = j + 1; continue
        j = i
        while j < len(s) and not s[j].isspace(): j += 1
        out.append(s[i:j]); i = j
    return out

def calls(text):
    i = 0
    while True:
        m = re.compile(r'(\w+)\(').search(text, i)
        if not m: return
        depth, j = 1, m.end()
        while depth:
            if text.startswith('[=[', j) or text.startswith('[[', j):
                mm = re.match(r'\[(=*)\[', text[j:]); j = text.index(']' + mm.group(1) + ']', j) + len(mm.group(1)) + 2; continue
            if text[j] == '"':
                j += 1
                while text[j] != '"': j += 2 if text[j] == '\\' else 1
            elif text[j] == '(': depth += 1
            elif text[j] == ')': depth -= 1
            j += 1
        yield m.group(1), text[m.end():j - 1]; i = j

MAPS = []
def remap(x):
    for a, b in MAPS: x = x.replace(a, b)
    return x

def gtest_include(f, tests):
    # A gtest_discover_tests() include file: run the whole binary as one test.
    if not os.path.exists(f): return
    txt = remap(open(f).read())
    for name, args in calls(txt):
        if name != 'gtest_discover_tests_impl': continue
        t = toks(args); kv = dict(zip(t[::2], t[1::2]))
        exe = kv.get('TEST_EXECUTABLE'); prefix = kv.get('TEST_PREFIX', '')
        extra = [x for x in kv.get('TEST_EXTRA_ARGS', '').split(';') if x]
        if exe: tests[prefix + '*'] = {'cmd': [exe] + extra, 'cwd': kv.get('TEST_WORKING_DIR', os.path.dirname(f)), 'env': {}, 'willfail': False, 'disabled': False, 'gtest': True}

def collect(d, tests):
    f = os.path.join(d, 'CTestTestfile.cmake')
    if not os.path.exists(f): return
    for name, args in calls(remap(open(f).read())):
        t = toks(args)
        if name == 'include':
            if t and t[0].endswith('_include.cmake'): gtest_include(t[0], tests)
            continue
        if name == 'add_test':
            cmd = t[1:]
            if os.path.basename(cmd[0]).startswith('qemu-'):  # cross builds bake the emulator in; run natively
                cmd = cmd[1:]
                while cmd and cmd[0] == '-L': cmd = cmd[2:]
            if len(cmd) >= 5 and os.path.basename(cmd[0]) == 'cmake' and cmd[1] == '-P' and cmd[2].endswith('launch.cmake'):
                cmd = ['@repeat', cmd[3]] + cmd[4:]
            tests[t[0]] = {'cmd': cmd, 'cwd': d, 'env': {}, 'willfail': False, 'disabled': False}
        elif name == 'set_tests_properties':
            k = t.index('PROPERTIES'); props = t[k + 1:]
            for tn in t[:k]:
                if tn not in tests: continue
                for p, v in zip(props[::2], props[1::2]):
                    if p == 'WORKING_DIRECTORY': tests[tn]['cwd'] = v
                    elif p == 'ENVIRONMENT': tests[tn]['env'].update(dict(e.split('=', 1) for e in v.split(';') if '=' in e))
                    elif p == 'WILL_FAIL': tests[tn]['willfail'] = v.upper() in ('ON', 'TRUE', '1')
                    elif p == 'DISABLED': tests[tn]['disabled'] = v.upper() in ('ON', 'TRUE', '1')
        elif name == 'subdirs':
            for s in t: collect(s if os.path.isabs(s) else os.path.join(d, s), tests)

def run(item):
    n, t = item
    env = dict(os.environ); env.update(t['env'])
    try:
        if t['cmd'][0] == '@repeat':
            for _ in range(int(t['cmd'][1])):
                p = subprocess.run(t['cmd'][2:], cwd=t['cwd'], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=1500)
                if p.returncode: break
            ok = (p.returncode == 0) != t['willfail']; out = p.stdout.decode(errors='replace')[-3000:]
            return n, ok, out
        p = subprocess.run(t['cmd'], cwd=t['cwd'], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=1500)
        ok = (p.returncode == 0) != t['willfail']; full = p.stdout.decode(errors='replace'); out = full[-3000:]
        if t.get('gtest'):
            m1 = re.search(r'\[  PASSED  \] (\d+) test', full); m2 = re.search(r'\[  FAILED  \] (\d+) test', full)
            n = f"{n} (gtest {m1.group(1) if m1 else 0} passed, {m2.group(1) if m2 else 0} failed)"
    except Exception as e:
        ok, out = False, str(e)
    return n, ok, out

def main():
    a = sys.argv[1:]; d = a[0]
    for i, x in enumerate(a):
        if x == '--map': MAPS.append(tuple(a[i + 1].split('=', 1)))
    j = int(a[a.index('-j') + 1]) if '-j' in a else 2
    inc = re.compile(a[a.index('-R') + 1]) if '-R' in a else None; exc = re.compile(a[a.index('-E') + 1]) if '-E' in a else None
    tests = {}; collect(os.path.abspath(d), tests)
    sel = [(n, t) for n, t in tests.items() if not t['disabled'] and (not inc or inc.search(n)) and not (exc and exc.search(n))]
    fails = []
    with cf.ThreadPoolExecutor(j) as ex:
        for n, ok, out in ex.map(run, sel):
            print(('PASS ' if ok else 'FAIL ') + n, flush=True)
            if not ok: fails.append(n); sys.stderr.write('---- ' + n + '\n' + out + '\n')
    print(f'TOTAL {len(sel) - len(fails)}/{len(sel)} passed')
    sys.exit(1 if fails else 0)

main()
