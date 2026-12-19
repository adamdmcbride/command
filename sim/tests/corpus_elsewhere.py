#!/usr/bin/env python3
"""The corpus on a machine that is not the Mac (Windows, Linux): every recording of
manifest.json through barsim_run, each trace against the manifest's, byte for byte.
(corpus_run.py reads traces through a named pipe and scenarios at the Mac's own paths;
this one needs neither.)

  corpus_elsewhere.py RUNNER ROOT [--modes plain,lua,gp,lua-gp] [--threads 1,4]
                      [--jobs N] [--only TEXT]

ROOT holds tmp/sim-oracle's scenarios and sim/data.nosync as in a checkout. A scenario
whose digest is not the manifest's, or an input's, is INPUT, not compared. The scenarios
are read with the Mac's folder replaced by ROOT (a copy in a temporary folder).
Prints CORPUS_ELSEWHERE_PASS, or _FAIL after a CHANGED line each. Standard library only.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MODES = {"plain": [], "lua": ["--lua=all"], "gp": ["--group-paths"], "lua-gp": ["--lua=all", "--group-paths"]}
JITTER = "--thread-jitter=7"


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def run(runner, scenario, mode, threads, folder):
    handle, trace = tempfile.mkstemp(dir=folder, suffix=".jsonl")
    os.close(handle)
    try:
        args = [runner, scenario, trace] + MODES[mode] + ["--threads=%d" % threads] + ([JITTER] if threads > 1 else [])
        done = subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        said = done.stderr.decode("utf-8", "replace").strip().splitlines()
        return done.returncode, os.path.getsize(trace), sha256_file(trace), said[-1][:200] if said else ""
    finally:
        os.remove(trace)


def main():
    a = argparse.ArgumentParser()
    a.add_argument("runner")
    a.add_argument("root")
    a.add_argument("--modes", default="plain,lua,gp,lua-gp")
    a.add_argument("--threads", default="1,4")
    a.add_argument("--jobs", type=int, default=4)
    a.add_argument("--only", default="")
    a = a.parse_args()
    a.runner = os.path.abspath(a.runner)
    root = os.path.abspath(a.root).replace("\\", "/")
    with open(os.path.join(HERE, "corpus/manifest.json"), encoding="utf-8") as f:
        recordings = [r for r in json.load(f)["recordings"] if a.only in r["name"]]
    counts = {"OK": 0, "CHANGED": 0, "MISSING": 0, "INPUT": 0}
    digests = {}

    def say(word, *what):
        counts[word] += 1
        if word != "OK":
            print(word, *what, flush=True)

    with tempfile.TemporaryDirectory() as folder, concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        waiting = []
        for at, r in enumerate(recordings):
            path = os.path.join(root, r["path"])
            if not os.path.isfile(path):
                say("MISSING", r["name"])
                continue
            wrong = [] if sha256_file(path) == r["sha256"] else [r["path"]]
            for name, want in r["inputs"].items():
                if name not in digests:
                    there = os.path.join(root, name)
                    digests[name] = sha256_file(there) if os.path.isfile(there) else "missing"
                if digests[name] != want:
                    wrong.append(name)
            if wrong:
                say("INPUT", r["name"], *wrong)
                continue
            with open(path, encoding="utf-8") as f:
                text = re.sub(r'"/[^"]*?/(sim/(?:data\.nosync|oracle|lua)[^"]*|sim)"', lambda m: '"%s/%s"' % (root, m.group(1)), f.read())
            # (beside the original: a scenario's relative paths are its folder's)
            copy = "%s/%s" % (os.path.dirname(path).replace("\\", "/"), "elsewhere_%d.json" % os.getpid())
            with open(copy, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
            waiting.append((r, copy))
        try:
            jobs = {}
            for r, copy in waiting:
                for mode in a.modes.split(","):
                    for threads in a.threads.split(","):
                        if mode in r["modes"]:
                            jobs[pool.submit(run, a.runner, copy, mode, int(threads), folder)] = (r, mode, threads)
            for done in concurrent.futures.as_completed(jobs):
                r, mode, threads = jobs[done]
                code, size, trace, said = done.result()
                want = r["modes"][mode]
                if code == want["exit"] and trace == want["trace"]:
                    say("OK")
                else:
                    say("CHANGED", r["name"], mode, "t" + threads, "exit %d want %d" % (code, want["exit"]), "bytes %d want %d" % (size, want["bytes"]), said)
        finally:
            for _, copy in waiting:
                if os.path.exists(copy):
                    os.remove(copy)
    bad = counts["CHANGED"] + counts["MISSING"] + counts["INPUT"] + (0 if counts["OK"] else 1)
    print("CORPUS_ELSEWHERE_%s recordings=%d %s" % ("FAIL" if bad else "PASS", len(recordings), " ".join("%s=%d" % (k.lower(), v) for k, v in counts.items())))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
