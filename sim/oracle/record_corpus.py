#!/usr/bin/env python3
# BAR native simulation tooling (GPL v2 or later).
"""Records the corpus again with another oracle (UPSTREAM-SYNC: Recoil master with BAR master).

  record_corpus.py --root DIR [--manifest sim/tests/corpus/manifest.json] [--scenarios DIR]...
                   [--jobs 4] [--only NAME,...] [--timeout 3600] [--nice 10]

Every recording the manifest names (traces*/<name>) is recorded from its scenario
(sim/scenarios/<name>.json, else the first --scenarios folder that has <name>.json) with
run_oracle.py trace into DIR/tmp/sim-oracle/traces*/<name>/, so that corpus_run.py --root DIR
runs it. The oracle, the game and the exported data come from the environment, as
run_oracle.py reads it (BARSIM_ORACLE_ENGINE, BARSIM_ORACLE_DATA, BARSIM_ORACLE_GAME,
BARSIM_DATA_OUT, BARSIM_ORACLE_RUNS, BARSIM_ORACLE_SLOTS, BARSIM_NATIVE_ENGINE); --jobs above 1
needs BARSIM_ORACLE_SLOTS at least as high. Keep --jobs at 1 on a busy machine: engines that
share the CPU deliver the widget's orders after uneven delays, and run_oracle.py refuses such a
recording (exit 3); it is made again up to --retries times. A recording with a
native_scenario.json is skipped (resumable). One line per recording: RECORDED, SKIPPED (done
before), NO_SOURCE (no scenario file), FAILED (the log beside it: <name>.record.log). Exit 0 if
nothing failed.
"""
import argparse
import json
import os
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", required=True)
    parser.add_argument("--manifest", default=os.path.join(ROOT, "sim/tests/corpus/manifest.json"))
    parser.add_argument("--scenarios", action="append", default=[])
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--only", default="")
    parser.add_argument("--timeout", type=int, default=3600)
    parser.add_argument("--nice", type=int, default=10)
    parser.add_argument("--retries", type=int, default=2, help="new tries for a recording with uneven order delays")
    args = parser.parse_args()
    slots = int(os.environ.get("BARSIM_ORACLE_SLOTS") or 1)
    if args.jobs > slots:
        raise SystemExit(f"--jobs {args.jobs} needs BARSIM_ORACLE_SLOTS >= {args.jobs} (now {slots})")
    names = [r["name"] for r in json.load(open(args.manifest))["recordings"]]
    if args.only:
        wanted = set(args.only.split(","))
        names = [n for n in names if n in wanted or n.split("/")[1] in wanted]
    folders = [os.path.join(ROOT, "sim/scenarios")] + [os.path.abspath(d) for d in args.scenarios]
    lock = threading.Lock()
    failed = []

    def say(line):
        with lock:
            print(line, flush=True)

    def record(name):
        dest = os.path.join(args.root, "tmp/sim-oracle", name)
        if os.path.exists(os.path.join(dest, "native_scenario.json")):
            return say(f"SKIPPED {name}")
        short = name.split("/")[1]
        source = next((os.path.join(d, short + ".json") for d in folders if os.path.exists(os.path.join(d, short + ".json"))), None)
        if source is None:
            return say(f"NO_SOURCE {name}")
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        log = dest + ".record.log"
        start = time.time()
        for attempt in range(args.retries + 1):
            with open(log, "w") as f:
                code = subprocess.run(["nice", "-n", str(args.nice), sys.executable, os.path.join(ROOT, "sim/oracle/run_oracle.py"), "trace", source,
                                      "--out", dest, "--timeout", str(args.timeout)], stdout=f, stderr=subprocess.STDOUT, cwd=ROOT).returncode
            if code != 3 or attempt == args.retries:
                break
            say(f"UNEVEN {name} (order delays differ; try {attempt + 2} of {args.retries + 1})")
        ok = code == 0 and os.path.exists(os.path.join(dest, "native_scenario.json"))
        if not ok:
            # (a refused recording is not kept: a resumed run makes it again)
            if os.path.exists(os.path.join(dest, "native_scenario.json")):
                os.remove(os.path.join(dest, "native_scenario.json"))
            with lock:
                failed.append(name)
        say(f"{'RECORDED' if ok else 'FAILED'} {name} {time.time() - start:.0f}s{'' if ok else ' (exit %d, %s)' % (code, log)}")

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        list(pool.map(record, names))
    print(f"RECORD_CORPUS {'PASS' if not failed else 'FAIL'} recordings={len(names)} failed={len(failed)}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
