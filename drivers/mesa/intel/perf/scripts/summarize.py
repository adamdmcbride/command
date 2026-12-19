#!/usr/bin/env python3
"""Summarise a campaign directory: <root>/r<round>-<driver>/<scene>.{out,smp,ev} and mh/*.csv.

Per scene and driver: median FPS over rounds with min-max, CPU seconds, mean actual GPU MHz,
GPU busy (1 - RC6 time / wall), peak package temperature, guard events and throttle count,
FPS per 100 MHz, and frame-time p50/p95/p99 from MangoHud logs for on-screen scenes.
The last columns compare each driver with the first driver named in the first round.
"""
import os, re, sys, statistics as st, glob, csv

root = sys.argv[1]
runs = {}
order = []
for d in sorted(glob.glob(os.path.join(root, 'r*-*'))):
    if not os.path.isdir(d):
        continue
    m = re.match(r'r(\d+)-(.+)$', os.path.basename(d))
    rnd, drv = int(m.group(1)), m.group(2)
    if drv not in order:
        order.append(drv)
    for out in glob.glob(os.path.join(d, '*.out')):
        sc = os.path.basename(out)[:-4]
        txt = open(out, errors='replace').read()
        fps = [float(x) for x in re.findall(r'FPS: ([0-9.]+)', txt)]
        t = re.search(r'TIME ([0-9.]+) ([0-9.]+)\n\S+ \S+\n(\d+)m([0-9.]+)s (\d+)m([0-9.]+)s', txt)
        thr = re.search(r'THROTTLE (-?\d+)', txt)
        rc = re.search(r'RC (\d+)', txt)
        cpu = (60 * int(t.group(3)) + float(t.group(4)) + 60 * int(t.group(5)) + float(t.group(6))) if t else None
        rec = {'fps': fps[-1] if fps else None, 'cpu': cpu,
               'wall': (float(t.group(1)) - float(t.group(2))) if t else None, 'thr': int(thr.group(1)) if thr else None,
               'rc': int(rc.group(1)) if rc else None}
        smp = out[:-4] + '.smp'
        rows = []
        if os.path.exists(smp):
            for line in open(smp):
                p = line.split()
                if len(p) == 5:
                    rows.append([int(x) for x in p])
        if len(rows) > 2:
            dt = (rows[-1][0] - rows[0][0]) / 1000.0
            rec['mhz'] = st.mean(r[2] for r in rows)
            rec['busy'] = max(0.0, 1 - (rows[-1][3] - rows[0][3]) / dt) if dt > 0 else None
            rec['tmax'] = max(r[4] for r in rows) / 1000
        ev = out[:-4] + '.ev'
        rec['ev'] = open(ev).read().split() if os.path.exists(ev) else []
        mh = sorted(glob.glob(os.path.join(d, 'mh', '*.csv')))
        dc = re.findall(r'^(\w+) ([0-9.]+) ([0-9]+) spread', txt, re.M)
        dc += [(n, 0, r) for n, r in re.findall(r'^\d+ (\w+) (\d+)$', txt, re.M)]
        if dc:  # drawcost: one pseudo-scene per case, 'fps' = draws per second
            for name, ns, dps in dc:
                r2 = dict(rec); r2['fps'] = float(dps)
                runs.setdefault(f'{sc}:{name}', {}).setdefault(drv, []).append(r2)
            continue
        runs.setdefault(sc, {}).setdefault(drv, []).append(rec)
    # per-frame present timestamps (tools/framelog), first tenth dropped as warm-up
    for fr in glob.glob(os.path.join(d, '*.frames')):
        sc = os.path.basename(fr)[:-7]
        ts = [int(x) for x in open(fr).read().split()]
        ft = [(b - a) / 1e6 for a, b in zip(ts, ts[1:])]
        ft = ft[len(ft) // 10:]
        if ft and sc in runs and drv in runs[sc]:
            r = runs[sc][drv][-1]
            r['miss'] = sum(1 for x in ft if x > 1.5 * 1000 / 60) if sc.startswith('pc-') else None
            ft.sort()
            q = lambda p: ft[min(len(ft) - 1, int(p * len(ft)))]
            r['p50'], r['p95'], r['p99'] = q(.5), q(.95), q(.99)

def med(xs):
    xs = [x for x in xs if x is not None]
    return st.median(xs) if xs else None


def f(x, p=1):
    return '-' if x is None else f'{x:.{p}f}'


print('scene\tdriver\tn\tfps_med\tfps_min\tfps_max\tcpu_s\tmhz\tbusy\ttmax\tfps/100MHz\tp50\tp95\tp99\tmiss\tevents\tthrottle\tvs_' + (order[0] if order else ''))
for sc in sorted(runs):
    base = None
    for drv in order:
        rs = runs[sc].get(drv, [])
        if not rs:
            continue
        fps = [r['fps'] for r in rs if r['fps']]
        m = med(fps)
        if drv == order[0]:
            base = m
        mhz = med([r.get('mhz') for r in rs])
        ev = sum(len(r['ev']) for r in rs)
        thr = sum(r['thr'] or 0 for r in rs)
        rel = (m / base - 1) * 100 if (m and base) else None
        print('\t'.join([sc, drv, str(len(rs)), f(m), f(min(fps) if fps else None), f(max(fps) if fps else None),
                         f(med([r['cpu'] for r in rs]), 2), f(mhz, 0), f(med([r.get('busy') for r in rs]), 2),
                         f(max([r.get('tmax') or 0 for r in rs]), 0), f(m / mhz * 100 if (m and mhz) else None, 2),
                         f(med([r.get('p50') for r in rs]), 2), f(med([r.get('p95') for r in rs]), 2),
                         f(med([r.get('p99') for r in rs]), 2), f(med([r.get('miss') for r in rs]), 0), str(ev), str(thr),
                         ('-' if rel is None else f'{rel:+.2f}%')]))
