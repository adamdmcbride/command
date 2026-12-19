# One line per game run: fps/frame times from NATIVE_BATTLE_BENCH, hash, pauses (all / in measured window), peak temp.
import re, sys
out, ev, smp, tag = sys.argv[1:5]
L = [l.rstrip('\n') for l in open(out, errors='replace')]
b = [l for l in L if 'NATIVE_BATTLE_BENCH window' in l]
E = [l.split() for l in open(ev)] if ev else []
pauses = [float(e[2]) for e in E if e[0] == 'PAUSE' and len(e) > 2]
abort = any(e[0] == 'ABORT' for e in E)
tmax = 0
for l in open(smp):
    p = l.split()
    if len(p) >= 5: tmax = max(tmax, int(p[4]))
if not b:
    print(f"{tag} FAIL abort={abort} pauses={len(pauses)} tmax={tmax/1000:.0f}C"); sys.exit()
l = b[-1]; t_end = float(l.split()[0])
g = lambda k: (re.search(k + r'=([0-9.]+)', l) or [None, 'nan'])[1]
frames = re.search(r'frames=(\d+)\.\.(\d+)', l); n = int(frames[2]) - int(frames[1]) if frames else 150
win0 = t_end - float(g('mean_ms')) * n / 1000.0
inwin = sum(1 for p in pauses if p >= win0 - 1.0)
h = re.search(r'hash=([0-9a-f]+)', l)
mean = float(g('mean_ms'))
print(f"{tag} fps={1000/mean:.1f} mean={mean} p50={g('median_ms')} p95={g('p95_ms')} p99={g('p99_ms')} max={g('max_ms')} "
      f"draws={g('draw_calls')} hash={h[1] if h else '?'} pauses={len(pauses)} pauses_measured={inwin} tmax={tmax/1000:.0f}C "
      f"{'REJECT' if inwin or abort else 'OK'}")
