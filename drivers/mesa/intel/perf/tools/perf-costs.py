#!/usr/bin/env python3
"""Iris 5100 cost model for the adaptive render graph (R-0681/R-0683): perf-costs-<kit>.json per driver kit.

Reads the harness results under runs/ (campaign summary.txt files, PGO vkoverhead rounds, game runs) and writes
one JSON per kit. Only real-Iris measurements; every value carries n, min/max (spread), GPU clock and peak
temperature so the graph can tell throttled numbers apart.  usage: perf-costs.py <runs dir> <out dir>
"""
import glob, json, os, re, statistics, sys, time

RUNS, OUT = sys.argv[1], sys.argv[2]
os.makedirs(OUT, exist_ok=True)
KITS = {  # harness driver label -> kit description
    "cf": "installed HasVK/Crocus mesa27-7fb148e3-native-cf (Codex, PGO, the default)",
    "cfnopgo": "CF source rebuilt without PGO (M5, vm-build.sh)",
    "v": "installed mesa27-7fb148e3-native-v (Codex, before PGO)",
    "base": "kit-base: V source rebuilt here (master 8246fd2)",
    "ss": "kit-ss: + Crocus per-batch surface-state cache (0d67cd9)",
    "big": "kit-big: + 60 KB batches / 48 KB state (c5fc223)",
    "memo": "kit-memo: + Crocus shader-lookup memo (2ee8a09)",
    "optg": "compositor's Mesa 26.3.2 (system)",
    "no32": "cf with INTEL_SIMD_DEBUG=fs8,fs16,cs8,cs16,cs32 (no SIMD32 FS)",
}
HW = {"gpu": "Intel Iris 5100 (Haswell GT3, 40 EU, no eDRAM)", "cpu": "i5-4258U 2C/4T", "memory": "LPDDR3 shared, 25.6 GB/s",
      "machine": "MacBookPro11,1 Command OS", "kernel": "7.4.0-rc7-command-hsw13", "clock_mhz_range": [200, 1100]}

def num(x):
    try: return float(x)
    except ValueError: return None

def kind(scene):
    if scene.startswith("cpu-drawcost:"): return "cpu_gl_draw", "ns_per_op"
    for p, k in (("pc-gl-", "paced60_gl"), ("pc-vk-", "paced60_vk"), ("on-gl-", "onscreen_gl"), ("on-vk-", "onscreen_vk"),
                 ("ck-", "clock_test"), ("sgl", "onscreen_uncapped_gl"), ("svk", "onscreen_uncapped_vk"), ("gl", "offscreen_gl"), ("vk", "offscreen_vk")):
        if scene.startswith(p): return k, "gpu_ms_per_frame"
    return "other", "gpu_ms_per_frame"

per_kit = {}
def add(kit, section, rec): per_kit.setdefault(kit, {}).setdefault(section, []).append(rec)

for f in sorted(glob.glob(f"{RUNS}/**/summary.txt", recursive=True)):
    camp = os.path.relpath(os.path.dirname(f), RUNS)
    rows = [l.rstrip("\n").split("\t") for l in open(f)]
    if not rows or rows[0][:2] != ["scene", "driver"]: continue
    h = rows[0]
    for r in rows[1:]:
        if len(r) != len(h): continue
        d = dict(zip(h, r)); med, lo, hi = num(d["fps_med"]), num(d["fps_min"]), num(d["fps_max"])
        if not med: continue
        k, unit = kind(d["scene"])
        if unit == "ns_per_op": v = [1e9 / med, 1e9 / hi, 1e9 / lo]
        else: v = [1000 / med, 1000 / hi, 1000 / lo]
        rec = {"op": d["scene"], "kind": k, "unit": unit, "median": round(v[0], 4), "min": round(v[1], 4), "max": round(v[2], 4),
               "n": int(d["n"]), "rate_median": med, "gpu_mhz_avg": num(d["mhz"]), "gpu_busy": num(d["busy"]),
               "temp_max_c": num(d["tmax"]), "guard_events": int(d["events"]) if d["events"].isdigit() else None,
               "resolution": "1280x720", "campaign": camp}
        for q in ("p50", "p95", "p99"):
            if num(d.get(q, "-")) is not None: rec[f"present_{q}_ms"] = num(d[q])
        add(d["driver"], "operations", rec)

# PGO A/B: vkoverhead (HasVK CPU cost per Vulkan operation), rounds with a .ok marker only
pgo = {}
for ok in glob.glob(f"{RUNS}/pgo/r*-*.ok"):
    m = re.match(r"r(\d+)-(.+)\.ok$", os.path.basename(ok)); drv = m[2]
    out = f"{RUNS}/pgo/r{m[1]}-{drv}/ovh-vkoverhead.out"
    if not os.path.isfile(out): continue
    for l in open(out):
        p = l.split()
        if len(p) == 3 and p[0].isdigit() and num(p[2]): pgo.setdefault(drv, {}).setdefault(p[1], []).append(float(p[2]))
for drv, tests in pgo.items():
    for t, rates in sorted(tests.items()):
        ns = sorted(1e6 / r for r in rates)   # vkoverhead rates are thousands of ops/s (wall time)
        add(drv, "pgo_vkoverhead", {"op": t, "unit": "ns_per_op_cpu", "median": round(statistics.median(ns), 2),
            "min": round(ns[0], 2), "max": round(ns[-1], 2), "n": len(ns)})

# Command's battle benchmark (pi_bench4.gd), per renderer; the default kit (cf) drives both
G = re.compile(r"(\w+)=([0-9.]+)")
for out in sorted(glob.glob(f"{RUNS}/game/r*-*/game-*.out")):
    mode = re.search(r"game-(\w+)\.out$", out)[1]
    line = [l for l in open(out, errors="replace") if "NATIVE_BATTLE_BENCH window" in l]
    if not line: continue
    l = line[-1]; kv = dict((k, float(v)) for k, v in G.findall(l))
    ev = out[:-4] + ".ev"; pauses = sum(1 for e in open(ev) if e.startswith("PAUSE")) if os.path.isfile(ev) else None
    h = re.search(r"hash=([0-9a-f]+)", l)
    add("cf", "game_frames", {"driver": {"hasvk": "HasVK, project default path (nothing forced)", "crocus": "Crocus GL"}.get(mode, mode),
        "round": os.path.basename(os.path.dirname(out)), "resolution": "1280x720", "unit": "ms",
        **{k: kv.get(k) for k in ("mean_ms", "median_ms", "p95_ms", "p99_ms", "max_ms", "render_cpu_ms", "render_gpu_ms",
                                   "sim_step_ms", "publish_and_client_ms", "draw_calls", "units")},
        "hash": h[1] if h else None, "guard_pauses": pauses})

stamp = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
for kit, sections in sorted(per_kit.items()):
    doc = {"schema": "command.perf_costs.v1", "kit": kit, "kit_description": KITS.get(kit, kit), "hardware": HW,
           "generated_utc": stamp, "source": "R-0674 Intel MacBook driver performance lane (components/intel/mesa/perf)",
           "notes": ["gpu_ms_per_frame = 1000 / fps for whole glmark2/vkmark scenes (GPU-bound offscreen unless kind says paced/onscreen)",
                     "median/min/max are over n repeats; gpu_mhz_avg and temp_max_c show clock and heat (chip is heat-limited)",
                     "ns_per_op = CPU cost per draw (GL, drawcost) or per Vulkan operation (vkoverhead, wall time)"],
           **sections}
    with open(f"{OUT}/perf-costs-{kit}.json", "w") as o: json.dump(doc, o, indent=1)
    print(kit, {s: len(v) for s, v in sections.items()})

# Adaptive-graph files (GRAPH_CAPS_FORMAT.md, Command-OS ecae337): one machine line, then sample/fail lines.
# Only job/impl names from Command-Engine studio/binding/*_jobs.h may appear; today that is only `upscale`
# (off, fsr1, fsr2, metalfx_temporal), and none of these whole-scene costs measure an upscale pass, so the
# files carry capabilities only until a matching job exists. Extra lines come from <out>/graph-extra-<kit>-<drv>.txt
# (hand-checked sample/fail lines, e.g. a default-path failure).
DEV = "Intel(R) Iris(R) Graphics 5100 (HSW GT3)"
APIS = {"cf": ["hasvk", "crocus"], "base": ["hasvk", "crocus"], "v": ["hasvk"], "cfnopgo": ["hasvk"],
        "ss": ["crocus"], "big": ["crocus"], "memo": ["crocus"]}
HAS = {  # from vulkaninfo on the cf HasVK (2026-12-19): Vulkan 1.4.371, 128 sampled / 64 storage images per stage,
         # timelineSemaphore yes, shaderFloat16 no, descriptorIndexing no.  Crocus: GL 4.6 core with compute.
    "hasvk": ("vulkan", "compute,storage_images,sampled_images_48,timeline_semaphore"),
    "crocus": ("vulkan", "gl_compute,gl_storage_images")}  # GL 4.3 core requirements, from the driver alone  # spec 383e527: api is always vulkan, other APIs prefixed
for kit in sorted(set(per_kit) | set(APIS)):
    for drv in APIS.get(kit, []):
        api, has = HAS[drv]
        # HasVK tokens: the Intel Vulkan lane's caps.py (claude/intel-vk 6bac789) on a vkdump of this exact library,
        # taken inside run.lock (runs/vkdump). EVIDENCE rule: a feature token needs the driver to report it AND its
        # CTS group to pass on this kit; no Vulkan CTS ran on these kits, so only compute, storage_images and the
        # sampled_images thresholds (vkdump alone) can appear.
        hf = f"{RUNS}/vkdump/has-{kit}.txt"
        if drv == "hasvk":
            if not os.path.isfile(hf): continue
            has = open(hf).read().strip()
        desks = sorted({open(f).read().split()[0].split("=")[1] for f in glob.glob(f"{RUNS}/**/desk.txt", recursive=True)} or {"hyprland"})
        desk = desks[0] if len(desks) == 1 else "mixed"   # never mix: a mixed set must be split before use
        lines = [f'machine key="{DEV} | {kit}-{drv}-{desk} | 1280x720" api={api} has={has}']
        extra = f"{OUT}/graph-extra-{kit}-{drv}.txt"
        if os.path.isfile(extra): lines += [l.rstrip("\n") for l in open(extra) if l.strip() and not l.startswith("#")]
        with open(f"{OUT}/perf-costs-{kit}-{drv}.graph", "w") as o: o.write("\n".join(lines) + "\n")

# Start-time driver choice (graph owners' shape, kept in this lane until Codex agrees): driver_jobs.graph, with
# `sample driver <hasvk|crocus> gpu= cpu=` from accepted (no pause in measured frames) battle-bench runs, 3 or more.
import collections
acc = collections.defaultdict(list)
for out in sorted(glob.glob(f"{RUNS}/game/r*-*/game-*.out")):
    mode = re.search(r"game-(\w+)\.out$", out)[1]
    v = f"{RUNS}/game.verdict"
    tag = f"{os.path.basename(os.path.dirname(out)).split('-')[0]} {mode} "
    okline = [l for l in open(v)] if os.path.isfile(v) else []
    if not any(l.startswith(tag) and l.rstrip().endswith(" OK") for l in okline): continue
    l = [x for x in open(out, errors="replace") if "NATIVE_BATTLE_BENCH window" in x][-1]
    kv = dict((k, float(x)) for k, x in G.findall(l)); acc[mode].append(kv)
launch = sorted({open(f).read().split()[0].split("=")[1] for f in glob.glob(f"{RUNS}/game/r*-*/launch-*.txt")} or {"none"})
gdesk = sorted({open(f).read().split()[0].split("=")[1] for f in glob.glob(f"{RUNS}/game/r*-*/desk.txt")} or {"none"})
jobs = [f'machine key="{DEV} | cf-{"-".join(gdesk)}-{"-".join(launch)} | 1280x720" api=vulkan has=compute'] if "none" not in launch else []
jobs += ['job driver title="Driver path" when=start unseen=never default=system', "impl system for=driver",
        "impl hasvk for=driver ours needs=compute", "impl crocus for=driver ours needs=gl_compute",
        "picture driver system score=100", "picture driver hasvk score=100", "picture driver crocus score=100"]
for mode, runs in sorted(acc.items()):
    if len(runs) < 3: continue
    fr = sorted(r["mean_ms"] for r in runs); gpu = sorted(r.get("render_gpu_ms", 0) for r in runs)
    cpu = sorted(r.get("render_cpu_ms", 0) for r in runs)
    med = lambda a: statistics.median(a)
    # gpu= is the whole frame time (what the player waits for); cpu= the render-thread CPU time; noise = spread
    c = f" cpu={med(cpu):.2f}" if med(cpu) > 0 else ""   # Godot reports 0 when render timing is off: then leave it out
    jobs.append(f"sample driver {mode} gpu={med(fr):.2f}{c} noise={(fr[-1]-fr[0])/2:.2f}")
with open(f"{OUT}/driver_jobs.graph", "w") as o: o.write("\n".join(jobs) + "\n")
