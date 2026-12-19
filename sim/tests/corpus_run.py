#!/usr/bin/env python3
"""Runs the recordings and compares them with the corpus manifest (gate G-self, and G-ref on request).

  corpus_run.py [--runner LABEL=PATH[@T,T...]]... [--threads 1,4] [--modes plain,lua,gp,lua-gp]
                [--jobs N] [--only NAME,...] [--quick] [--ref] [--update] [--log FILE]
                [--manifest FILE] [--root DIR]

The manifest (sim/tests/corpus/manifest.json) lists every recording
(tmp/sim-oracle/traces*/<name>/native_scenario.json): its SHA-256, the digests of the
files it names (definitions, maps), and per mode the runner's exit code, the trace's
length and SHA-256 and the state hash of its last frame. A mode is a set of runner
options (plain; --lua=all; --group-paths; both). Every recording is run in every mode
by every runner at every thread count (a count above 1 gets --thread-jitter=7); all
of them must give the manifest's trace, byte for byte. Traces are hashed while they
are written (a pipe), so nothing large is kept on disk.

--runner     LABEL=PATH, repeatable; @1,4 after the path limits that runner's thread
             counts (an x86_64 build under Rosetta: x86=path@1). Default
             arm64=sim/build.nosync/barsim_run.
--quick      every third recording of each directory (traces, traces-ai, ...)
--ref        also the comparison with Recoil's trace (sim/oracle/compare_traces.py) on the
             first runner at its first thread count, in plain and lua modes: its text's
             digest must be the manifest's (G-ref; with --update: written)
--update     writes the manifest from this run; refused unless every runner and thread
             count gave the same trace. Review the diff by hand.
--log        one line per finished recording and mode; a second run with the same
             runners and options skips what the log has (resumable)

One line per recording and mode: OK, CHANGED (what and where), MISSING, INPUT (a file it
reads differs from the manifest), NEW (on disk, not in the manifest; not a failure).
Exit 0 if nothing changed, 1 otherwise, 2 for a usage error. Without recordings
(no tmp/sim-oracle, or no recording in it) it prints CORPUS_RUN_SKIPPED <reason> and exits 0, a skip
and not a pass (sim/run-tests.sh lists it in its summary); with --require or
COMMAND_TESTS_REQUIRE_CORPUS=1 it prints CORPUS_RUN_FAIL and exits 1 instead. Standard library only.
"""
import argparse
import hashlib
import json
import os
import re
import stat
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MODES = {"plain": [], "lua": ["--lua=all"], "gp": ["--group-paths"], "lua-gp": ["--lua=all", "--group-paths"]}
REF_MODES = ("plain", "lua")
JITTER = "--thread-jitter=7"
SCHEMA = "command.corpus.v1"


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def hash_version(root):
    """STATE_HASH_VERSION of the tree the runner was built from."""
    try:
        text = open(os.path.join(root, "sim/core/include/barsim/state_hash.h"), encoding="utf-8").read()
    except OSError:
        return None
    m = re.search(r"constexpr\s+uint32_t\s+STATE_HASH_VERSION\s*=\s*(\d+)", text)
    return int(m.group(1)) if m else None


def input_key(path):
    """A file a scenario names, by its place in the data tree (machine-independent)."""
    i = path.find("/sim/data.nosync/")
    return "sim/data.nosync/" + path[i + len("/sim/data.nosync/"):] if i >= 0 else path


def scenario_inputs(scenario):
    """Regular files named by absolute path in a scenario (directories are read too, not hashed)."""
    try:
        data = json.load(open(scenario, encoding="utf-8"))
    except (OSError, ValueError):
        return []
    found = set()

    def walk(v):
        if isinstance(v, dict):
            for x in v.values():
                walk(x)
        elif isinstance(v, list):
            for x in v:
                walk(x)
        elif isinstance(v, str) and v.startswith("/") and len(v) < 4096 and os.path.isfile(v):
            found.add(v)
    walk(data)
    return sorted(found)


def find_recordings(root):
    base = os.path.join(root, "tmp/sim-oracle")
    out = []
    if not os.path.isdir(base):
        return None
    for d in sorted(os.listdir(base)):
        if not d.startswith("traces"):
            continue
        dd = os.path.join(base, d)
        if not os.path.isdir(dd):
            continue
        for name in sorted(os.listdir(dd)):
            p = os.path.join(dd, name, "native_scenario.json")
            if os.path.isfile(p):
                out.append(os.path.relpath(p, root))
    # (a tmp/sim-oracle with other exports but not one recording is a machine without the
    # corpus, as one without tmp/sim-oracle: the M5's seeded worktrees, 2026-12-04; a set
    # with some recordings and not others still fails as missing)
    return out or None


def rec_name(rel):
    """tmp/sim-oracle/traces-ai/stai_duel/native_scenario.json -> traces-ai/stai_duel"""
    parts = rel.split("/")
    return parts[-3] + "/" + parts[-2]


def quick_subset(paths):
    by_kind = {}
    for p in paths:
        by_kind.setdefault(rec_name(p).split("/")[0], []).append(p)
    keep = set()
    for items in by_kind.values():
        keep.update(items[::3])
    return [p for p in paths if p in keep]


class Stream:
    """Reads a trace from a pipe: SHA-256, length, header frames, last frame's state hash."""
    MARK = b'"hash":"'

    def __init__(self, path):
        self.path, self.sha, self.n, self.last_hash, self.frames = path, hashlib.sha256(), 0, None, None
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        carry, head = b"", b""
        with open(self.path, "rb") as f:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                self.sha.update(chunk)
                self.n += len(chunk)
                if self.frames is None and len(head) < 4096:
                    head += chunk[:4096]
                    m = re.match(rb'\{[^\n]*?"frames":(\d+)', head)
                    if m:
                        self.frames = int(m.group(1))
                data = carry + chunk
                i = data.rfind(self.MARK)
                if i >= 0:
                    j = data.find(b'"', i + len(self.MARK))
                    if j > 0:
                        self.last_hash = data[i + len(self.MARK):j].decode("ascii", "replace")
                    else:
                        # (cut by the chunk's end: what follows completes it)
                        carry = data[i:]
                        continue
                carry = data[-64:]


def run_one(runner, scenario, mode, threads, tmp, keep_trace=None):
    """One run of barsim_run. Returns {exit, bytes, trace, hash, frames}."""
    args = MODES[mode] + ["--threads=%d" % threads] + ([JITTER] if threads > 1 else [])
    fd, fifo = tempfile.mkstemp(dir=tmp, prefix="corpus-", suffix=".jsonl")
    os.close(fd)
    os.remove(fifo)
    if keep_trace:
        out = keep_trace
    else:
        os.mkfifo(fifo)
        out = fifo
    stream = None
    try:
        if not keep_trace:
            stream = Stream(fifo)
        proc = subprocess.run([runner, scenario, out] + args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        if stream is not None:
            # (a runner that ended before opening the trace leaves the reader waiting: release it)
            if stream.thread.is_alive():
                try:
                    w = os.open(fifo, os.O_WRONLY | os.O_NONBLOCK)
                    os.close(w)
                except OSError:
                    pass
            stream.thread.join()
        else:
            stream = Stream.__new__(Stream)
            stream.sha, stream.n, stream.last_hash, stream.frames = hashlib.sha256(), 0, None, None
            if os.path.exists(out):
                Stream.__init__(stream, out)
                stream.thread.join()
        err = proc.stderr.decode("utf-8", "replace").strip().splitlines()
        return {"exit": proc.returncode, "bytes": stream.n, "trace": stream.sha.hexdigest(),
                "hash": stream.last_hash, "frames": stream.frames, "stderr": err[-1][:200] if err else ""}
    finally:
        if os.path.exists(fifo):
            os.remove(fifo)


def compare_text(root, trace, oracle):
    # (the comparison tool of this checkout: --root may hold only recordings and data)
    proc = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "sim/oracle/compare_traces.py"), trace, oracle],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = proc.stdout
    rng = ""
    m = re.search(rb"synced random stream: ([^\n;]*)", text)
    if m:
        rng = m.group(1).decode("utf-8", "replace")
    return {"digest": hashlib.sha256(text).hexdigest(), "exit": proc.returncode, "rng": rng}


def parse_runners(specs, threads, root):
    out = []
    for spec in specs or ["arm64=" + os.path.join(root, "sim/build.nosync/barsim_run")]:
        if "=" not in spec:
            raise SystemExit("--runner LABEL=PATH[@T,...]: " + spec)
        label, path = spec.split("=", 1)
        ts = threads
        if "@" in path:
            path, t = path.rsplit("@", 1)
            ts = [int(x) for x in t.split(",") if x]
        path = os.path.abspath(path)
        if not os.access(path, os.X_OK):
            raise SystemExit("not a runner: " + path)
        out.append((label, path, ts))
    return out


def fmt_exp(e):
    return "exit %s bytes %s trace %s hash %s" % (e.get("exit"), e.get("bytes"), (e.get("trace") or "-")[:16], e.get("hash"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", default=ROOT)
    ap.add_argument("--manifest")
    ap.add_argument("--runner", action="append")
    ap.add_argument("--threads", default="1,4")
    ap.add_argument("--modes")
    ap.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 4))
    ap.add_argument("--only")
    ap.add_argument("--quick", action="store_true")
    ap.add_argument("--ref", action="store_true")
    ap.add_argument("--update", action="store_true")
    ap.add_argument("--log")
    ap.add_argument("--require", action="store_true", help="no recordings is a failure, not a skip (also COMMAND_TESTS_REQUIRE_CORPUS=1)")
    ap.add_argument("--tmp", default=None, help="where pipes and --ref traces go (default: the system's)")
    ap.add_argument("--commit", help="the commit the runners were built from (written by --update)")
    args = ap.parse_args()

    root = os.path.abspath(args.root)
    manifest_path = args.manifest or os.path.join(root, "sim/tests/corpus/manifest.json")
    found = find_recordings(root)
    if found is None:
        if args.require or os.environ.get("COMMAND_TESTS_REQUIRE_CORPUS") == "1":
            print("CORPUS_RUN_FAIL no_recordings (tmp/sim-oracle), and the corpus was required (--require / COMMAND_TESTS_REQUIRE_CORPUS=1)")
            return 1
        print("CORPUS_RUN_SKIPPED no_recordings (tmp/sim-oracle has no recording on this machine)")
        return 0
    manifest = None
    if os.path.exists(manifest_path):
        manifest = json.load(open(manifest_path, encoding="utf-8"))
        if manifest.get("schema") != SCHEMA:
            print("CORPUS_RUN_FAIL manifest schema %r, expected %r" % (manifest.get("schema"), SCHEMA))
            return 2
    elif not args.update:
        print("CORPUS_RUN_FAIL no manifest at %s (make one with --update)" % manifest_path)
        return 2
    threads = [int(x) for x in args.threads.split(",") if x]
    runners = parse_runners(args.runner, threads, root)
    modes = args.modes.split(",") if args.modes else (list(manifest["modes"]) if manifest else list(MODES))
    for m in modes:
        if m not in MODES:
            print("unknown mode %s (known: %s)" % (m, ",".join(MODES)))
            return 2
    configs = [(label, path, t) for label, path, ts in runners for t in ts]
    tag = ",".join("%s:%s@%s" % (label, sha256_file(path)[:12], "/".join(map(str, ts))) for label, path, ts in runners)

    status = []  # (kind, line)
    listed = {r["path"]: r for r in manifest["recordings"]} if manifest else {}
    paths = sorted(set(found) | set(listed))
    if args.only:
        keys = args.only.split(",")
        paths = [p for p in paths if any(k in p for k in keys)]
    if args.quick:
        paths = quick_subset(paths)

    hv = hash_version(root)
    if manifest and not args.update and manifest.get("hash_version") != hv:
        print("CORPUS_RUN_FAIL hash version %s here, %s in the manifest: a new hash version needs --update" % (hv, manifest.get("hash_version")))
        return 1

    # inputs
    input_digest = {}
    input_lock = threading.Lock()

    def digest_input(path):
        k = input_key(path)
        with input_lock:
            if k in input_digest:
                return k, input_digest[k]
        d = sha256_file(path)
        with input_lock:
            input_digest[k] = d
        return k, d

    runnable, results = [], {}
    for p in paths:
        absp = os.path.join(root, p)
        entry = listed.get(p)
        if not os.path.isfile(absp):
            status.append(("MISSING", "MISSING %s (in the manifest, not on disk)" % rec_name(p)))
            continue
        if entry is None and not args.update:
            status.append(("NEW", "NEW     %s (not in the manifest)" % rec_name(p)))
            continue
        if entry is not None and not args.update:
            bad = []
            if sha256_file(absp) != entry["sha256"]:
                bad.append("native_scenario.json")
            for k, want in sorted(entry.get("inputs", {}).items()):
                path = None
                for cand in scenario_inputs(absp):
                    if input_key(cand) == k:
                        path = cand
                if path is None:
                    bad.append(k + " (missing)")
                elif digest_input(path)[1] != want:
                    bad.append(k)
            if bad:
                status.append(("INPUT", "INPUT   %s changed: %s" % (rec_name(p), ", ".join(bad))))
                continue
        runnable.append(p)

    done = {}
    if args.log and os.path.exists(args.log):
        for line in open(args.log, encoding="utf-8"):
            try:
                row = json.loads(line)
            except ValueError:
                continue
            if row.get("tag") == tag and row.get("update") == args.update and row.get("ref") == args.ref:
                done[(row["path"], row["mode"])] = row
    log_lock = threading.Lock()

    tmp = args.tmp or tempfile.gettempdir()
    os.makedirs(tmp, exist_ok=True)
    t0 = time.time()

    def task(p, mode):
        absp = os.path.join(root, p)
        runs = []
        ref = None
        for i, (label, path, t) in enumerate(configs):
            if args.ref and i == 0 and mode in REF_MODES:
                oracle = os.path.join(os.path.dirname(absp), "oracle_trace.jsonl")
                fd, trace = tempfile.mkstemp(dir=tmp, prefix="corpus-ref-", suffix=".jsonl")
                os.close(fd)
                try:
                    r = run_one(path, absp, mode, t, tmp, keep_trace=trace)
                    ref = compare_text(root, trace, oracle) if os.path.exists(oracle) else {"digest": None, "exit": None, "rng": "no oracle trace"}
                finally:
                    if os.path.exists(trace):
                        os.remove(trace)
            else:
                r = run_one(path, absp, mode, t, tmp)
            r["config"] = "%s:t%d" % (label, t)
            runs.append(r)
        row = {"path": p, "mode": mode, "tag": tag, "update": args.update, "ref": args.ref, "runs": runs, "refcmp": ref}
        if args.log:
            with log_lock, open(args.log, "a", encoding="utf-8") as f:
                f.write(json.dumps(row, sort_keys=True) + "\n")
        return row

    todo = [(p, m) for p in runnable for m in modes if (p, m) not in done]
    with ThreadPoolExecutor(max(1, args.jobs)) as ex:
        futures = {ex.submit(task, p, m): (p, m) for p, m in todo}
        for fut in futures:
            row = fut.result()
            done[(row["path"], row["mode"])] = row

    # judge
    new_entries = {}
    for p in runnable:
        entry = listed.get(p)
        for mode in modes:
            row = done.get((p, mode))
            if row is None:
                continue
            runs = row["runs"]
            keyset = {(r["exit"], r["bytes"], r["trace"], r["hash"]) for r in runs}
            configs_s = " ".join(r["config"] for r in runs)
            if args.update:
                if len(keyset) != 1:
                    status.append(("CHANGED", "UNEQUAL %s %s: the runs differ among themselves: %s" % (
                        rec_name(p), mode, "; ".join("%s %s" % (r["config"], fmt_exp(r)) for r in runs))))
                    continue
                r = runs[0]
                e = new_entries.setdefault(p, {"modes": {}, "ref": {}})
                e["modes"][mode] = {"exit": r["exit"], "bytes": r["bytes"], "trace": r["trace"], "hash": r["hash"]}
                e["frames"] = r["frames"]
                if row.get("refcmp"):
                    e["ref"][mode] = row["refcmp"]
                status.append(("OK", "OK      %s %s (%s)" % (rec_name(p), mode, configs_s)))
                continue
            want = entry["modes"].get(mode)
            if want is None:
                status.append(("NEW", "NEW     %s %s (mode not in the manifest)" % (rec_name(p), mode)))
                continue
            bad = [r for r in runs if (r["exit"], r["bytes"], r["trace"], r["hash"]) != (want["exit"], want["bytes"], want["trace"], want["hash"])]
            refbad = None
            if args.ref and row.get("refcmp") and mode in REF_MODES:
                wref = entry.get("ref", {}).get(mode)
                if wref is not None and wref.get("digest") != row["refcmp"]["digest"]:
                    refbad = row["refcmp"]
            if bad or refbad:
                why = ["%s %s" % (r["config"], fmt_exp(r)) + (" (%s)" % r["stderr"] if r["stderr"] and r["exit"] != want["exit"] else "") for r in bad]
                if refbad:
                    why.append("comparison with Recoil differs: rng %r, manifest %r" % (refbad["rng"], entry["ref"][mode].get("rng")))
                status.append(("CHANGED", "CHANGED %s %s: expected %s; %s" % (rec_name(p), mode, fmt_exp(want), "; ".join(why))))
            else:
                status.append(("OK", "OK      %s %s (%s)" % (rec_name(p), mode, configs_s)))

    for _, line in status:
        print(line)
    counts = {}
    for k, _ in status:
        counts[k] = counts.get(k, 0) + 1
    elapsed = time.time() - t0

    if args.update:
        failed = counts.get("CHANGED", 0)
        if failed:
            print("CORPUS_RUN_UPDATE_REFUSED %d recording/mode pairs differ between runners or thread counts" % failed)
            return 1
        old = listed
        recs = []
        for p in sorted(set(old) | set(new_entries)):
            if p in new_entries:
                absp = os.path.join(root, p)
                inputs = {}
                for path in scenario_inputs(absp):
                    k, d = digest_input(path)
                    inputs[k] = d
                prev = old.get(p, {})
                modes_out = dict(prev.get("modes", {}))
                modes_out.update(new_entries[p]["modes"])
                ref_out = dict(prev.get("ref", {}))
                ref_out.update(new_entries[p]["ref"])
                rec = {"path": p, "name": rec_name(p), "sha256": sha256_file(absp), "frames": new_entries[p]["frames"],
                       "inputs": inputs, "modes": modes_out}
                if ref_out:
                    rec["ref"] = ref_out
                if prev.get("known"):
                    rec["known"] = prev["known"]
                recs.append(rec)
            elif os.path.isfile(os.path.join(root, p)):
                recs.append(old[p])
        out = {
            "schema": SCHEMA,
            "about": "Every recording with its expected trace per mode (gate G-self) and its comparison with Recoil (G-ref). "
                     "Made by sim/tests/corpus_run.py --update; reviewed by hand. Paths and digests only, no game content.",
            "hash_version": hv,
            "modes": {m: MODES[m] for m in (list(manifest["modes"]) if manifest else []) + [m for m in modes if not manifest or m not in manifest["modes"]]},
            "made_with": {"commit": args.commit or (manifest or {}).get("made_with", {}).get("commit"),
                          "runners": tag, "thread_jitter": JITTER},
            "recordings": recs,
        }
        os.makedirs(os.path.dirname(manifest_path), exist_ok=True)
        with open(manifest_path + ".new", "w", encoding="utf-8") as f:
            json.dump(out, f, indent=1, sort_keys=True)
            f.write("\n")
        os.replace(manifest_path + ".new", manifest_path)
        print("CORPUS_RUN_UPDATED %s recordings=%d modes=%s configs=%s seconds=%.0f" % (
            os.path.relpath(manifest_path, root), len(recs), ",".join(modes), " ".join("%s:t%d" % (c[0], c[2]) for c in configs), elapsed))
        return 0

    bad = counts.get("CHANGED", 0) + counts.get("MISSING", 0) + counts.get("INPUT", 0)
    print("CORPUS_RUN_%s recordings=%d modes=%s configs=%s ok=%d changed=%d missing=%d input=%d new=%d runs=%d seconds=%.0f" % (
        "FAIL" if bad else "PASS", len(runnable), ",".join(modes), " ".join("%s:t%d" % (c[0], c[2]) for c in configs),
        counts.get("OK", 0), counts.get("CHANGED", 0), counts.get("MISSING", 0), counts.get("INPUT", 0), counts.get("NEW", 0),
        len(todo) * len(configs), elapsed))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
