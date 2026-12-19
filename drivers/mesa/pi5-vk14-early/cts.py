#!/usr/bin/env python3
"""Run a dEQP-VK case list on the Pi in lock-holding chunks, resuming after crashes.
usage: cts.py TAG {base|vk14|command} LIST [chunk=400]   -> ~/vk14lab/results/TAG.tsv and one verdict line.
Waits for no godot and holds $XDG_RUNTIME_DIR/command-game.lock only while a chunk runs."""
import os, sys, subprocess, time, fcntl, re, collections
tag, drv, lst = sys.argv[1:4]
chunk = int(sys.argv[4]) if len(sys.argv) > 4 else 400
H = os.path.expanduser('~/vk14lab'); R = H + '/results'; os.makedirs(R, exist_ok=True)
icd = {'base': '/opt/command-os/mesa27/share/vulkan/icd.d/broadcom_icd.aarch64.json',
       'vk14': '/opt/command-os/mesa-vk14/share/vulkan/icd.d/broadcom_icd.aarch64.json',
       'command': '/opt/command-os/mesa-command/share/vulkan/icd.d/broadcom_icd.aarch64.json'}[drv]
env = dict(os.environ, VK_DRIVER_FILES=icd, VK_ICD_FILENAMES=icd, MESA_SHADER_CACHE_DISABLE='true')
lock = os.path.join(os.environ.get('XDG_RUNTIME_DIR', '/run/user/1000'), 'command-game.lock')
todo = [l.strip() for l in open(lst) if l.strip()]
done = collections.OrderedDict()
pat_case = re.compile(r"^Test case '(.+?)'\.\.$")
pat_stat = re.compile(r"^  (\w+) \((.*)\)$")
def run_chunk(names, n):
    cl = f'{R}/{tag}.cl'; open(cl, 'w').write('\n'.join(names) + '\n')
    while True:
        fd = open(lock, 'a+')
        fcntl.flock(fd, fcntl.LOCK_EX)  # queue behind whoever holds the game lock
        if subprocess.run(['pgrep', '-f', '/godot '], capture_output=True).returncode != 0:
            break
        fcntl.flock(fd, fcntl.LOCK_UN); fd.close(); time.sleep(5)
    try:
        p = subprocess.run([H + '/deqp-vk', f'--deqp-caselist-file={cl}', f'--deqp-log-filename={R}/{tag}.qpa',
                            '--deqp-log-images=disable', '--deqp-log-shader-sources=disable', '--deqp-visibility=hidden'],
                           cwd=H, env=env, capture_output=True, text=True, timeout=1500, errors='replace')
        out = p.stdout
    except subprocess.TimeoutExpired as e:
        out = (e.stdout.decode(errors='replace') if isinstance(e.stdout, bytes) else (e.stdout or '')); out += '\nTIMEOUT'
    finally:
        fcntl.flock(fd, fcntl.LOCK_UN); fd.close()
    cur = None; res = {}
    for line in out.splitlines():
        m = pat_case.match(line)
        if m: cur = m.group(1); continue
        m = pat_stat.match(line)
        if m and cur: res[cur] = m.group(1); cur = None
    return res, cur
pending = list(todo); t0 = time.time(); crashes = 0
while pending:
    batch = pending[:chunk]
    res, started = run_chunk(batch, 0)
    for k, v in res.items(): done[k] = v
    left = [t for t in batch if t not in done]
    if left:
        # first unfinished test is the one that crashed/hung
        done[left[0]] = 'Crash'; crashes += 1; left = left[1:]
    pending = left + pending[chunk:]
with open(f'{R}/{tag}.tsv', 'w') as f:
    for k in todo: f.write(f'{k}\t{done.get(k, "Missing")}\n')
c = collections.Counter(done.get(k, 'Missing') for k in todo)
line = f'{tag} {drv}: total={len(todo)} ' + ' '.join(f'{k}={v}' for k, v in sorted(c.items())) + f' crashes={crashes} secs={int(time.time()-t0)}'
open(f'{R}/{tag}.verdict', 'w').write(line + '\n'); print(line)
