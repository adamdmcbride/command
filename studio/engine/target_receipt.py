#!/usr/bin/env python3
"""Plan Studio Rust targets, or match an existing release to Cargo fingerprints."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

STUDIO = Path(__file__).resolve().parents[1]
TARGETS = {
    "mac": "aarch64-apple-darwin",
    "windows": "x86_64-pc-windows-gnu",
    "pi": "aarch64-unknown-linux-gnu",
    "ios": "aarch64-apple-ios",
    "ios-simulator": "aarch64-apple-ios-sim",
    "tvos": "aarch64-apple-tvos",
    "tvos-simulator": "aarch64-apple-tvos-sim",
}


def sha(path):
    h = hashlib.sha256()
    with path.open("rb") as src:
        for chunk in iter(lambda: src.read(1048576), b""):
            h.update(chunk)
    return h.hexdigest()


def command(*args, **kwargs):
    return subprocess.check_output(args, cwd=STUDIO, text=True, **kwargs).strip()


def flags(target, mode, host):
    if mode == "portable":
        return []
    if mode == "host" and target == host:
        return ["-C", "target-cpu=native"]
    if mode == "pi5" and target == TARGETS["pi"]:
        return ["-C", "target-cpu=cortex-a76", "-C", "target-feature=-dpb"]
    raise ValueError("target/profile mismatch")


def match(release, artifact, expected):
    """Match Cargo's hashed output, never just the newest fingerprint."""
    binary = artifact.name in ("command-tools", "command-tools.exe")
    if not binary and artifact.name != "libcommand.a":
        raise ValueError("expected command-tools, command-tools.exe or libcommand.a")
    key = "bin-command-tools" if binary else "lib-command"
    digest = sha(artifact)
    found = []
    for fp in sorted((release / ".fingerprint").glob("command-*/" + key + ".json")):
        tag = fp.parent.name.removeprefix("command-")
        name = "command_tools-" + tag + artifact.suffix if binary else "libcommand-" + tag + ".a"
        dep = release / "deps" / name
        if dep.is_file() and dep.stat().st_size == artifact.stat().st_size and sha(dep) == digest:
            found.append(fp)
    if len(found) != 1:
        raise ValueError(f"{len(found)} exact artifact matches, need one")
    fp, = found
    meta = json.loads(fp.read_text())
    if meta["rustflags"] != expected:
        raise ValueError(f"unexpected effective rustflags {meta['rustflags']}")
    record = {"artifact": artifact.name, "sha256": digest, "bytes": artifact.stat().st_size,
              "fingerprint": str(fp.relative_to(release)), "fingerprint_sha256": sha(fp),
              "effective_flags": meta["rustflags"], "cargo_profile_id": meta["profile"],
              "cargo_rustc_id": meta["rustc"], "compile_kind": meta["compile_kind"]}
    if binary:
        # A tuned outer CLI alone does not prove its Command library was tuned.
        lib_id, = [d[3] for d in meta["deps"] if d[1] == "command"]
        token = lib_id.to_bytes(8, "little").hex()
        lib, = [p for p in (release / ".fingerprint").glob("command-*/lib-command")
                if p.read_text().strip() == token]
        lib_json = lib.with_suffix(".json")
        lm = json.loads(lib_json.read_text())
        if any(lm[k] != meta[k] for k in ("rustflags", "rustc", "compile_kind")):
            raise ValueError("Command library and CLI differ")
        record["library_fingerprint_sha256"] = sha(lib_json)
    return record


def inspect(platform, mode, artifact=None):
    target = TARGETS[platform]
    version = command("rustc", "-vV")
    host = re.search(r"^host: (.+)$", version, re.M)[1]
    selected = flags(target, mode, host)
    cfg = command("rustc", "--print", "cfg", "--target", target, *selected)
    features = sorted(re.findall(r'^target_feature="([^"]+)"', cfg, re.M))
    if mode == "pi5" and ("dpb" in features or "neon" not in features):
        raise ValueError("incorrect Pi 5 feature mask")
    key = "CARGO_TARGET_" + target.upper().replace("-", "_") + "_RUSTFLAGS"
    probe = {"target": target, "mode": mode, "rustc": version,
             "cargo": command("cargo", "-V"), "features": features,
             "target_env": {key: " ".join(selected)},
             "source_head": command("git", "rev-parse", "HEAD"),
             "dirty": bool(command("git", "status", "--porcelain", "--", ".")),
             "inputs": {p: sha(STUDIO/p) for p in ("Cargo.lock", "Cargo.toml", "build.rs", "build.sh")}}
    if mode == "host":
        probe["cpu"] = command("rustc", "--print", "target-cpus").splitlines()[1].strip()
        if "native" not in probe["cpu"]:
            raise ValueError("could not identify native CPU")
    result = {"current_probe": probe, "probe_key": hashlib.sha256(
        json.dumps(probe, sort_keys=True).encode()).hexdigest()}
    if artifact:
        release = artifact.parent
        if release.name != "release" or (release.parent.name != target and (host != target or release.parent.name in TARGETS.values())):
            raise ValueError("expected target/<triple>/release or host target/release")
        observed = match(release, artifact, selected)
        if (observed["compile_kind"] == 0) != (release.parent.name != target):
            raise ValueError("explicit Cargo target and release path disagree")
        result["observed"] = observed
    return result


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("platform", choices=TARGETS)
    cli.add_argument("--mode", choices=("portable", "host", "pi5"), default="portable")
    output = cli.add_mutually_exclusive_group()
    output.add_argument("--artifact", type=Path)
    output.add_argument("--flags-only", action="store_true", help="target flags for a cross build")
    args = cli.parse_args()
    try:
        if args.flags_only:
            print(" ".join(flags(TARGETS[args.platform], args.mode, None)))
        else:
            print(json.dumps(inspect(args.platform, args.mode, args.artifact), indent=2))
    except (ValueError, OSError, KeyError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
