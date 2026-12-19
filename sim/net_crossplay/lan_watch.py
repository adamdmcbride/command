#!/usr/bin/env python3
"""Watches a live match of a stock Recoil 2026.06.08 dedicated server on a private
network with the native simulation (cross-play step XP-3, sim/net_crossplay/README.md).

  lan_watch.py --server 127.0.0.1:8452 [--name NAME] [--password PW] [--frames N]
               [--out DIR] [--runner PATH] [--forward]

Starts `barsim_run --watch-recoil` (a build with BARSIM_CROSSPLAY_LAN and
BARSIM_SYNC_WRITES, sim/build-watch.nosync by default), which connects as a
spectator. Once the server has sent the start script, the received stream is a
Recoil demo still being written (DIR/live.sdf); this script makes the native
scenario from it exactly as for a recorded demo (sim/oracle/demo.py scenario) and
hands it to the runner, which then plays the match frame by frame as the server
sends it, answers every frame with its own sync checksum and compares it with the
checksums the server passes on.

Only numeric loopback or private addresses are taken (the runner checks it again,
in C++, before anything is sent). Standard library only.

Exit code: 0 when the watch ended without a difference (and had frames), 1 on a
difference or a broken watch, 2 on bad arguments.
Writes DIR/scenario.json, DIR/trace.jsonl (the runner's trace), DIR/answers.txt
(our answer per frame, the echoes compared, what the server said), DIR/watch.log.
"""
import argparse
import ipaddress
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "sim", "oracle"))
import demo  # noqa: E402

DEFAULT_RUNNER = os.path.join(ROOT, "sim", "build-watch.nosync", "barsim_run")


def private_address(host):
    """Rule 1: a numeric loopback or private address (never a name)."""
    try:
        address = ipaddress.ip_address(host)
    except ValueError:
        return False
    if address.version == 4:
        return any(address in ipaddress.ip_network(n) for n in ("127.0.0.0/8", "10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "169.254.0.0/16"))
    return address == ipaddress.ip_address("::1") or address in ipaddress.ip_network("fc00::/7") or address in ipaddress.ip_network("fe80::/10")


def parse_server(text):
    m = re.fullmatch(r"\[([0-9A-Fa-f:]+)\]:(\d+)|([0-9.]+):(\d+)", text)
    if not m:
        raise SystemExit(f"--server: HOST:PORT with a numeric address, not {text!r}")
    host, port = (m.group(1), m.group(2)) if m.group(1) else (m.group(3), m.group(4))
    if not private_address(host):
        raise SystemExit(f"refused: {host} is not a loopback or private address (cross-play is private LAN only)")
    if not 0 < int(port) < 65536:
        raise SystemExit("--server: bad port")
    return host, int(port)


def watch(args):
    host, port = parse_server(args.server)
    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    demo_path = os.path.join(out, "live.sdf")
    for name in ("live.sdf", "scenario.json", "answers.txt", "trace.jsonl"):
        if os.path.exists(os.path.join(out, name)):
            os.remove(os.path.join(out, name))
    target = f"[{host}]:{port}" if ":" in host else f"{host}:{port}"
    who = args.name + (("," + args.password) if args.password else "")
    cmd = [args.runner, f"--watch-recoil={target},{who}", f"--watch-demo={demo_path}", f"--watch-log={os.path.join(out, 'answers.txt')}",
           "--recoil-exact"]
    if args.frames:
        cmd.append(f"--watch-frames={args.frames}")
    cmd += args.runner_arg
    cmd += ["-", os.path.join(out, "trace.jsonl")]
    log = open(os.path.join(out, "watch.log"), "w", encoding="utf-8")
    log.write(" ".join(cmd) + "\n")
    log.flush()
    started = time.time()
    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=1)
    summary = {}

    def read_err():
        for line in proc.stderr:
            log.write(line)
            log.flush()
            if line.startswith("BARSIM_WATCH "):
                summary.update({k: v.strip('"') for k, v in re.findall(r'(\w+)=("[^"]*"|\S+)', line)})
            if args.verbose or line.startswith(("BARSIM_WATCH", "barsim_run")):
                sys.stderr.write(line)

    err_thread = threading.Thread(target=read_err, daemon=True)
    err_thread.start()
    scenario_made = False
    for line in proc.stdout:
        log.write("stdout: " + line)
        log.flush()
        if line.startswith("BARSIM_WATCH_DEMO ") and not scenario_made:
            path = line.split()[1]
            try:
                scenario, problems, dropped = demo.build_scenario(demo.load(path))
            except demo.DemoError as problem:
                print(f"lan_watch: the server's match cannot be watched: {problem}", file=sys.stderr)
                proc.stdin.write("\n")
                proc.stdin.flush()
                break
            for p in problems:
                print("lan_watch: WARNING " + p, file=sys.stderr)
            scenario["about"] = f"live match of {target}: " + scenario["about"]
            scenario_path = os.path.join(out, "scenario.json")
            with open(scenario_path, "w", encoding="utf-8") as f:
                json.dump(scenario, f, indent=1)
            proc.stdin.write(scenario_path + "\n")
            proc.stdin.flush()
            scenario_made = True
            print(f"lan_watch: scenario {scenario_path} ({scenario['about']})", file=sys.stderr)
        elif args.forward:
            sys.stdout.write(line)
            sys.stdout.flush()
    code = proc.wait()
    err_thread.join(timeout=5)
    frames = int(summary.get("frames", 0))
    result = {"server": target, "exit": code, "seconds": round(time.time() - started, 1), "frames": frames,
              "answered": int(summary.get("answered", 0)), "echoesCompared": int(summary.get("echoes_compared", 0)),
              "desyncFrame": int(summary.get("desync_frame", -1)), "serverDesyncFrame": int(summary.get("server_desync_frame", -1)),
              "stop": summary.get("stop", ""), "out": out}
    with open(os.path.join(out, "result.json"), "w", encoding="utf-8") as f:
        json.dump(result, f, indent=1)
    print("LAN_WATCH " + json.dumps(result))
    ok = code == 0 and frames > 0 and result["desyncFrame"] < 0 and result["serverDesyncFrame"] < 0
    return 0 if ok else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--server", required=True, help="HOST:PORT of a stock Recoil server (numeric, loopback or private)")
    parser.add_argument("--name", default="CommandEngineWatch", help="the spectator's player name (as the start script lists it)")
    parser.add_argument("--password", default="")
    parser.add_argument("--frames", type=int, default=0, help="stop after this many frames (0: until the match ends)")
    parser.add_argument("--out", default=os.path.join(tempfile.gettempdir(), "lan-watch"))
    parser.add_argument("--runner", default=DEFAULT_RUNNER)
    parser.add_argument("--runner-arg", action="append", default=[], help="another argument for barsim_run")
    parser.add_argument("--forward", action="store_true", help="pass the runner's standard output on")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()
    if not os.access(args.runner, os.X_OK):
        print(f"lan_watch: no runner at {args.runner} (cmake -DBARSIM_SYNC_WRITES=ON -DBARSIM_CROSSPLAY_LAN=ON)", file=sys.stderr)
        return 2
    return watch(args)


if __name__ == "__main__":
    sys.exit(main())
