#!/usr/bin/env python3
"""XP-3's live test: a stock Recoil 2026.06.08 dedicated server on 127.0.0.1 hosts
BAR with two AIs, a stock headless Recoil client hosts the AIs (a spectator, as in
the recorded AI duels), and the native simulation watches as a second spectator
(lan_watch.py). Passes when the native answers equal the stock client's for every
frame the server compared: the server's own CheckSync compares every frame's
answers of both and says nothing, and every answer it passed on (every 60th frame)
equals ours.

  xp3_live_test.py --dedicated PATH [--headless PATH] [--frames 3000] [--speed 2]
                   [--ai STAI] [--out DIR] [--keep]

Nothing leaves 127.0.0.1: the server's start script binds it to 127.0.0.1, both
clients connect there, and the native client refuses anything but a private
address. The engine processes get private write directories under DIR and run with
LuaSocket and every TCP/UDP permission of Lua switched off. Every process this
starts is stopped at the end (its own process group).

Not in sim/run-tests.sh: it needs a stock spring-dedicated built separately
(Recoil does not build one on macOS without a source-list fix: see
sim/net_crossplay/README.md) and runs in real time (3,000 frames at speed 2: under
a minute of match, plus loading). Standard library only.
"""
import argparse
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "sim", "oracle"))
import demo  # noqa: E402

HEADLESS = os.path.join(ROOT, "tmp/command-engine-2026.06.08-arm64-headless/spring-headless")
DATA_DIR = os.path.join(ROOT, "dist/Beyond All Reason Mac.app/Contents/Resources/data")
DENY_CONFIG = os.path.join(ROOT, "godot/bridge/command_engine_luaui/godot_bridge_widget_config_v1.lua")
GAME = "Beyond All Reason test-30013-3ca00a0"
SETTINGS = ["LuaSocketEnabled = 0", "TCPAllowConnect =", "TCPAllowListen =", "UDPAllowConnect =", "UDPAllowListen =", "ThreadPinPolicy = 0",
            "DemoFromDemo = 0"]


def free_port():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def server_script(port, ai, speed, watcher, mapname):
    return "\n".join([
        "[game]", "{",
        "\t[allyteam0]", "\t{", "\t\tnumallies=0;", "\t}",
        "\t[allyteam1]", "\t{", "\t\tnumallies=0;", "\t}",
        "\t[team0]", "\t{", "\t\tallyteam=0;", "\t\tteamleader=0;", "\t\tside=Cortex;", "\t}",
        "\t[team1]", "\t{", "\t\tallyteam=1;", "\t\tteamleader=0;", "\t\tside=Armada;", "\t}",
        "\t[ai0]", "\t{", "\t\tteam=0;", "\t\thost=0;", f"\t\tname={ai};", f"\t\tshortname={ai};", "\t}",
        "\t[ai1]", "\t{", "\t\tteam=1;", "\t\thost=0;", f"\t\tname={ai};", f"\t\tshortname={ai};", "\t}",
        # the stock client that hosts the Lua AIs, and the native spectator
        "\t[player0]", "\t{", "\t\tname=RecoilHost;", "\t\tteam=0;", "\t\tspectator=1;", "\t}",
        "\t[player1]", "\t{", f"\t\tname={watcher};", "\t\tteam=0;", "\t\tspectator=1;", "\t}",
        "\t[modoptions]", "\t{", "\t\tstartenergy=1000;", "\t\tstartmetal=1000;", "\t\tminimalsetup=1;",
        f"\t\tminspeed={speed};", f"\t\tmaxspeed={speed};", "\t}",
        f"\tgametype={GAME};", f"\tmapname={mapname};",
        "\tishost=1;", "\thostip=127.0.0.1;", f"\thostport={port};", "\tnumplayers=2;", "\tnumteams=2;", "\tnumallyteams=2;", "\tgamestartdelay=1;",
        "}", ""])


def client_script(port, name):
    return "\n".join(["[game]", "{", "\thostip=127.0.0.1;", f"\thostport={port};", f"\tmyplayername={name};", "\tishost=0;", "}", ""])


def start(cmd, log_path, cwd, env=None, stdin=None):
    log = open(log_path, "wb")
    return subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=cwd, env=env, start_new_session=True, stdin=stdin)


def stop(proc, grace=10):
    if proc is None or proc.poll() is not None:
        return
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    deadline = time.time() + grace
    while proc.poll() is None and time.time() < deadline:
        time.sleep(0.2)
    if proc.poll() is None:
        os.killpg(proc.pid, signal.SIGKILL)
        proc.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dedicated", required=True, help="a stock spring-dedicated of Recoil 2026.06.08")
    parser.add_argument("--headless", default=HEADLESS, help="a stock spring-headless of Recoil 2026.06.08 (hosts the AIs)")
    parser.add_argument("--data", default=DATA_DIR)
    parser.add_argument("--runner", default=os.path.join(ROOT, "sim", "build-watch.nosync", "barsim_run"))
    parser.add_argument("--frames", type=int, default=3000)
    parser.add_argument("--speed", type=float, default=2.0, help="the match's speed (start script minspeed = maxspeed)")
    parser.add_argument("--ai", default="STAI", help="the Lua AI of both teams (BAR's LuaAI.lua: STAI, SimpleAI, ...)")
    parser.add_argument("--map", default="Angel Crossing 1.4")
    parser.add_argument("--out", default=os.path.join(tempfile.gettempdir(), "xp3-live"))
    parser.add_argument("--keep", action="store_true", help="keep the engine write directories")
    parser.add_argument("--godot", default="", help="watch with the Godot game instead (a Godot binary; the library in godot/bin, built with "
                        "BARSIM_SYNC_WRITES to be checked): native_recoil_watch_live_test.gd")
    args = parser.parse_args()
    for path in (args.dedicated, args.headless, args.godot or args.runner):
        if not os.access(path, os.X_OK):
            print(f"XP3_LIVE_SKIPPED missing {path}")
            return 2
    if not os.path.isdir(args.data):
        print(f"XP3_LIVE_SKIPPED missing {args.data}")
        return 2

    out = os.path.abspath(args.out)
    shutil.rmtree(out, ignore_errors=True)
    for d in ("server", "host", "watch"):
        os.makedirs(os.path.join(out, d))
    port = free_port()
    watcher = "CommandEngineWatch"
    with open(os.path.join(out, "server", "script.txt"), "w") as f:
        f.write(server_script(port, args.ai, args.speed, watcher, args.map))
    with open(os.path.join(out, "server", "server.cfg"), "w") as f:
        # (a loaded machine: the stock client may be slow to load; the server waits for it)
        f.write("\n".join(SETTINGS + ["ServerRecordDemos = 1", "AutohostPort = 0", "AllowSpectatorJoin = 0", "InitialNetworkTimeout = 600",
                                       "NetworkTimeout = 300", ""]))
    host = os.path.join(out, "host")
    os.makedirs(os.path.join(host, "LuaUI", "Config"))
    shutil.copyfile(DENY_CONFIG, os.path.join(host, "LuaUI", "Config", "BYAR.lua"))
    with open(os.path.join(host, "springsettings.cfg"), "w") as f:
        f.write("\n".join(SETTINGS + ["LuaAutoEnableUserWidgets = 0", "InitialNetworkTimeout = 600", "NetworkTimeout = 300", ""]))
    with open(os.path.join(host, "script.txt"), "w") as f:
        f.write(client_script(port, "RecoilHost"))

    procs = {}
    result = {"port": port, "ai": args.ai, "map": args.map, "speed": args.speed, "framesAsked": args.frames}
    try:
        # the server: its write directory is its own (demos, infolog); the game and
        # the map are read from the data directory
        env = dict(os.environ, SPRING_WRITEDIR=os.path.join(out, "server"))
        procs["server"] = start([args.dedicated, "--config", os.path.join(out, "server", "server.cfg"), "--isolation", "--isolation-dir", args.data,
                                 os.path.join(out, "server", "script.txt")], os.path.join(out, "server", "server.log"), os.path.join(out, "server"), env)
        # the clients only once it listens (it scans the archives first, which can
        # take longer than a stock client waits for its first answer: 30 s)
        infolog = os.path.join(out, "server", "infolog.txt")
        waited = time.time()
        while not (os.path.exists(infolog) and "binding UDP socket" in open(infolog, errors="replace").read()):
            if procs["server"].poll() is not None:
                raise RuntimeError("the server stopped: " + (open(infolog, errors="replace").read()[-2000:] if os.path.exists(infolog) else ""))
            if time.time() - waited > 900:
                raise RuntimeError("the server did not listen within 15 minutes")
            time.sleep(1)
        result["serverListenedAfter"] = round(time.time() - waited, 1)
        # the archives the server has just scanned (same data directory): the stock
        # client need not scan them again, which under load took long enough for
        # it to time out, once to crash
        if os.path.isdir(os.path.join(out, "server", "cache")):
            shutil.copytree(os.path.join(out, "server", "cache"), os.path.join(host, "cache"), dirs_exist_ok=True)
        # the native spectator first: the server waits for every listed player
        if args.godot:
            env_godot = dict(os.environ, HOME=os.path.join(out, "watch"))   # (its user:// files there)
            procs["watch"] = start([args.godot, "--headless", "--path", os.path.join(ROOT, "godot"), "--script", "res://sim_native/native_recoil_watch_live_test.gd",
                                    "--", "--host", "127.0.0.1", "--port", str(port), "--name", watcher, "--frames", str(args.frames)],
                                   os.path.join(out, "watch.out"), out, env_godot)
        else:
            procs["watch"] = start([sys.executable, os.path.join(HERE, "lan_watch.py"), "--server", f"127.0.0.1:{port}", "--name", watcher,
                                    "--frames", str(args.frames), "--out", os.path.join(out, "watch"), "--runner", args.runner],
                                   os.path.join(out, "watch.out"), out)
        procs["host"] = start([args.headless, "--config", os.path.join(host, "springsettings.cfg"), "--write-dir", host, "--isolation",
                               "--isolation-dir", args.data, os.path.join(host, "script.txt")], os.path.join(host, "client.log"), host)
        deadline = time.time() + 1800 + 3 * args.frames / max(args.speed, 0.1) / 30
        while procs["watch"].poll() is None:
            if time.time() > deadline:
                raise RuntimeError("the watch did not finish in time")
            if procs["server"].poll() is not None and procs["watch"].poll() is None:
                time.sleep(15)
                break
            time.sleep(1)
        result["watchExit"] = procs["watch"].wait(timeout=60) if procs["watch"].poll() is None else procs["watch"].returncode
        # the host leaves; with no client left the server ends by itself and
        # closes its demo (NoClientsExit), else it is stopped after a while
        stop(procs.get("host"))
        waited = time.time()
        while procs["server"].poll() is None and time.time() - waited < 200:
            time.sleep(1)
        result["serverEndedByItself"] = procs["server"].poll() is not None
    except Exception as problem:  # noqa: BLE001 (everything is stopped below and said)
        result["error"] = str(problem)
    finally:
        for name in ("watch", "host", "server"):
            stop(procs.get(name))

    # what each side said
    watch_out = open(os.path.join(out, "watch.out"), errors="replace").read() if os.path.exists(os.path.join(out, "watch.out")) else ""
    m = re.search(r"^LAN_WATCH (\{.*\})$", watch_out, re.M)
    result["watch"] = json.loads(m.group(1)) if m else None
    g = re.search(r"^NATIVE_RECOIL_WATCH_LIVE_(PASS|FAIL) (.*)$", watch_out, re.M)
    if args.godot:
        fields = dict(re.findall(r"(\w+)=(\S+)", g.group(2))) if g else {}
        result["watch"] = {"exit": 0 if g and g.group(1) == "PASS" else 1, "frames": int(fields.get("frames", 0)), "desyncFrame": int(fields.get("desync", -1)),
                           "serverDesyncFrame": -1, "echoesCompared": int(fields.get("compared", 0)), "checked": fields.get("checked"),
                           "unitsDrawn": int(fields.get("units_drawn", 0)), "line": g.group(0) if g else None}
        # (its answers are in its own user:// folder)
        found = [os.path.join(d, n) for d, _, names in os.walk(os.path.join(out, "watch")) for n in names if n == "answers.txt"]
        if found:
            shutil.copyfile(found[-1], os.path.join(out, "watch", "answers.txt"))
    server_log = "".join(open(os.path.join(out, "server", n), errors="replace").read() for n in ("server.log", "infolog.txt")
                         if os.path.exists(os.path.join(out, "server", n)))
    result["serverSyncErrors"] = re.findall(r"Sync error for [^\n]*", server_log)[:10]
    result["serverNoResponse"] = len(re.findall(r"No sync response", server_log, re.I))
    result["serverBoundTo"] = re.findall(r"binding UDP socket to IPv\d-address (\S+)", server_log)[:2]
    # the server's own demo: every answer it passed on, of both clients
    demos = sorted(os.path.join(d, n) for d, _, names in os.walk(os.path.join(out, "server")) for n in names if n.endswith(".sdfz"))
    answers = {}
    if demos:
        try:
            for player, frame, checksum, _ in demo.sync_responses(demo.load(demos[-1])):
                answers.setdefault(frame, {})[player] = checksum
        except demo.DemoError as problem:
            result["serverDemoError"] = str(problem)
    ours = {}
    answers_path = os.path.join(out, "watch", "answers.txt")
    if os.path.exists(answers_path):
        for line in open(answers_path):
            p = line.split()
            if len(p) == 2 and not line.startswith("#"):
                ours[int(p[0])] = int(p[1], 16)
    both = [f for f in sorted(answers) if 0 in answers[f] and f in ours]
    result["serverDemo"] = demos[-1] if demos else None
    result["echoedFramesBothClients"] = len(both)
    result["echoedDiffer"] = [f for f in both if answers[f][0] != ours[f]][:10]
    result["ourAnswers"] = len(ours)
    w = result.get("watch") or {}
    ok = (not result.get("error") and w.get("exit") == 0 and w.get("frames", 0) >= min(args.frames, 1) and w.get("desyncFrame", 0) < 0 and
          w.get("serverDesyncFrame", 0) < 0 and not result["serverSyncErrors"] and not result["echoedDiffer"] and
          # the stock client's answers reached us (echoed by the server) or are in the server's demo next to ours
          (w.get("echoesCompared", 0) > 0 or len(both) > 0) and
          result["serverBoundTo"] != [] and all(a == "127.0.0.1" for a in result["serverBoundTo"]))
    if w.get("echoesCompared", 0) == 0 and not both:
        result["note"] = "no answer of the stock client reached the comparison (did it connect? host/infolog.txt)"
    result["pass"] = ok
    with open(os.path.join(out, "result.json"), "w") as f:
        json.dump(result, f, indent=1)
    print(("XP3_LIVE_PASS " if ok else "XP3_LIVE_FAIL ") + json.dumps(result))
    if not args.keep:
        for d in ("host",):
            for sub in ("cache", "temp"):
                shutil.rmtree(os.path.join(out, d, sub), ignore_errors=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
