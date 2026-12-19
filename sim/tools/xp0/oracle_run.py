#!/usr/bin/env python3
"""XP-0: one timed headless Recoil run.
oracle_run.py OUTDIR (live SCENARIO.json | demo FILE.sdfz) FRAMES THREADS(1|default) [--demo]
Writes OUTDIR/{engine.log,time.txt,frames.txt,counts.txt,load.txt,result.json} and the demo if asked."""
import fcntl, json, os, re, shutil, signal, subprocess, sys, time
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.join(ROOT, "sim/oracle"))
import run_oracle as ro
HERE = os.path.dirname(os.path.abspath(__file__))
WIDGET = os.path.join(HERE, "xp0_timer.lua")

def load1():
    return float(re.search(r"load averages?: ([\d.]+)", subprocess.run(["uptime"], capture_output=True, text=True).stdout).group(1))

def main():
    out, kind, src, frames, threads = os.path.abspath(sys.argv[1]), sys.argv[2], os.path.abspath(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
    want_demo = "--demo" in sys.argv
    if os.path.exists(out): shutil.rmtree(out)
    os.makedirs(os.path.join(out, "LuaUI/Widgets")); os.makedirs(os.path.join(out, "LuaUI/Config"))
    shutil.copyfile(WIDGET, os.path.join(out, "LuaUI/Widgets/xp0_timer.lua"))
    config = open(ro.DENY_CONFIG, encoding="utf-8").read()
    config, n = re.subn(r"order\s*=\s*\{", 'order = {\n\t\t["XP0 Timer"] = 1,', config, count=1)
    assert n == 1
    open(os.path.join(out, "LuaUI/Config/BYAR.lua"), "w").write(config)
    settings = ["LuaSocketEnabled = 0", "TCPAllowConnect =", "TCPAllowListen =", "UDPAllowConnect =", "UDPAllowListen =",
                "LuaAutoEnableUserWidgets = 1", "ServerRecordDemos = 0", "DemoFromDemo = 0", "ThreadPinPolicy = 0",
                f"Xp0Frames = {frames}", f"Xp0CheatFrame = {45 if kind == 'live' else -1}"]
    if threads == "1": settings.append("WorkerThreadCount = 1")
    open(os.path.join(out, "springsettings.cfg"), "w").write("\n".join(settings) + "\n")
    if kind == "live":
        scenario = json.load(open(src))
        script = ro.match_startscript(out, scenario)
        text = open(script).read()
        if want_demo:
            text = re.sub(r"(?mi)^\s*recorddemo\s*=[^;]*;[^\n]*\n", "", text)
            text = re.sub(r"(?i)(\[game\]\s*\{\n)", r"\1\trecorddemo=1;\n", text, count=1)
        open(script, "w").write(text)
    else:
        script = os.path.join(out, "replayed.sdfz"); shutil.copyfile(src, script)
    args = ["/usr/bin/time", "-l", "-o", os.path.join(out, "time.txt"), ro.ENGINE, "--config", os.path.join(out, "springsettings.cfg"),
            "--write-dir", out, "--isolation", "--isolation-dir", ro.DATA_DIR, "--only-local", script]
    os.makedirs(ro.RUNS, exist_ok=True)
    loads = []
    with open(os.path.join(ro.RUNS, "engine.lock"), "w") as lock, open(os.path.join(out, "engine.log"), "wb") as log:
        # the engine lock is shared with other agents' oracle runs: take it only
        # when it is free and the load is below 40 (6 hours at most)
        give_up = time.time() + 6 * 3600
        while True:
            l = load1()
            if l < 40.0 or os.environ.get("XP0_SMOKE"):
                try:
                    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB); break
                except BlockingIOError:
                    pass
            if time.time() > give_up: raise SystemExit("no quiet moment with the engine lock free")
            time.sleep(5)
        t0 = time.time(); loads.append((0.0, load1()))
        proc = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT, cwd=out, start_new_session=True)
        open(os.path.join(out, "pid.txt"), "w").write(str(proc.pid))
        deadline = t0 + 7200; fin = None; last = t0
        while proc.poll() is None:
            if fin is None and os.path.exists(os.path.join(out, "xp0_out/done.txt")): fin = time.time()
            if (fin and time.time() > fin + 30) or time.time() > deadline: break
            if time.time() - last >= 10: loads.append((round(time.time() - t0, 1), load1())); last = time.time()
            time.sleep(0.5)
        if proc.poll() is None:
            os.killpg(proc.pid, signal.SIGTERM)
            try: proc.wait(timeout=15)
            except subprocess.TimeoutExpired: os.killpg(proc.pid, signal.SIGKILL); proc.wait()
        wall = time.time() - t0
    loads.append((round(wall, 1), load1()))
    with open(os.path.join(out, "load.txt"), "w") as f:
        for t, l in loads: f.write(f"{t} {l}\n")
    for name in ("frames.txt", "counts.txt", "done.txt"):
        p = os.path.join(out, "xp0_out", name)
        if os.path.exists(p): shutil.move(p, os.path.join(out, name))
    demos = sorted(os.path.join(d, n) for d, _, ns in os.walk(os.path.join(out, "demos")) for n in ns if n.endswith(".sdfz"))
    if demos: shutil.copyfile(demos[-1], os.path.join(out, "recording.sdfz"))
    # keep only what is summarised: drop the engine's caches and other output
    for name in os.listdir(out):
        if name not in ("engine.log", "time.txt", "frames.txt", "counts.txt", "done.txt", "load.txt", "recording.sdfz", "pid.txt", "springsettings.cfg"):
            p = os.path.join(out, name)
            shutil.rmtree(p) if os.path.isdir(p) and not os.path.islink(p) else os.remove(p)
    json.dump({"wall": wall, "ok": os.path.exists(os.path.join(out, "done.txt")), "engine_exit": proc.returncode, "loads": loads}, open(os.path.join(out, "result.json"), "w"))
    print(json.dumps({"out": out, "wall": round(wall, 1), "ok": os.path.exists(os.path.join(out, "done.txt")), "load_max": max(l for _, l in loads)}))

main()
