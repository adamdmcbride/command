#!/usr/bin/env python3
"""Rehearse the experimental V3D kernel and Mesa patches in temporary directories."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
MOCK = "drivers/gpu/drm/v3d/v3d_gpuvm_mock.c"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read(root, name):
    path = root / name
    if path.resolve() != path:
        raise ValueError(f"unexpected link in {path}")
    return path.read_bytes() if path.exists() else None


def check(root, expected):
    for name, want in expected.items():
        data = read(root, name)
        actual = None if data is None else digest(data)
        if actual != want:
            raise ValueError(f"{name} expected {want}, got {actual}")


def rehearse(root, dest, stages, test_mesa=False, power=None):
    """Check only the touched source files. Full source provenance is a build gate."""
    power_result = 0
    original = {}
    prepared = []
    for stage in stages:
        for name, value in stage["before"].items():
            if Path(name).is_absolute() or ".." in Path(name).parts:
                raise ValueError(name)
            original.setdefault(name, value)
        patch = (HERE / stage["patch"]).read_bytes()
        if digest(patch) != stage["sha256"]:
            raise ValueError(f"changed patch {stage['patch']}")
        prepared.append((stage, patch))

    check(root, original)
    for name, want in original.items():
        if want is not None:
            path = dest / name
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(read(root, name))

    def apply(data, reverse=False):
        args = ["git", "apply", "--whitespace=error"]
        if reverse:
            args.append("--reverse")
        subprocess.run(args, input=data, cwd=dest, check=True)

    for stage, patch in prepared:
        check(dest, stage["before"])
        apply(patch)
        check(dest, stage["after"])
        if stage["patch"] == "kernel.patch" and (dest / MOCK).exists():
            raise ValueError("mock leaked into driver")
        if power and stage["patch"] == "kernel.patch":
            for name in ("v3d_power.c", "v3d_sched.c"):
                rel = Path(MOCK).with_name(name)
                if not (dest / rel).exists():
                    (dest / rel).write_bytes(read(root, rel))
            command = [sys.executable, "-IB", str(HERE / "tests/power/verify.py"), str(root), str(dest)]
            if power == "strict":
                command.append("--strict")
            result = subprocess.run(command, stdout=subprocess.PIPE, text=True)
            print(result.stdout, end="")
            if result.returncode != 2 or power != "strict":
                result.check_returncode()
            if not result.stdout.endswith("MATCH 87 pinned offline traces. Physical qualification HOLD.\n"):
                raise ValueError("incomplete power verification")
            power_result = result.returncode
        if test_mesa:
            subprocess.run([sys.executable, "-IB", str(HERE / "tests/verify_mesa.py"),
                            str(dest)], check=True)
    for stage, patch in reversed(prepared):
        apply(patch, reverse=True)
        check(dest, stage["before"])
    check(dest, original)
    check(root, original)
    print("PASS", ", ".join(s["patch"] for s in stages), "exact apply and reverse")
    return power_result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel", type=Path, help="r26 source before the GPUVM patch")
    parser.add_argument("--mesa", type=Path, help="unmodified 5040b58efe source")
    parser.add_argument("--power", choices=("replay", "strict"),
                        help="exercise power failures with Clang. Strict exits 2 for containment holds")
    args = parser.parse_args()
    if args.power and not args.kernel:
        parser.error("--power requires --kernel")
    result = 0
    if not (args.kernel or args.mesa):
        parser.error("provide --kernel, --mesa or both")
    inputs = json.loads((HERE / "inputs.json").read_text())
    with TemporaryDirectory() as temp:
        if args.kernel:
            result = rehearse(args.kernel.resolve(), Path(temp).resolve() / "linux",
                               [inputs["kernel"], inputs["qemu"]], power=args.power)
        if args.mesa:
            rehearse(args.mesa.resolve(), Path(temp).resolve() / "mesa", [inputs["mesa"]], True)

    return result


if __name__ == "__main__":
    sys.exit(main())
