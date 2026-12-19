#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Read local signing metadata. Never load, execute or modify a candidate."""
import argparse
from pathlib import Path
import subprocess

HOST = Path("/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/WindowServer")


def inspect(path):
    result = subprocess.run(["/usr/bin/codesign", "--display", "--verbose=4",
                             path.resolve(strict=True)], check=True, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=15)
    fields = {}
    for line in result.stdout.splitlines():
        key, sep, value = line.partition("=")
        if line.startswith("CodeDirectory "):
            key, sep, value = line.partition(" ")
        if sep and key in ("Identifier", "Platform identifier", "CodeDirectory",
                           "Signature", "TeamIdentifier", "Authority"):
            fields.setdefault(key, []).append(value)
    if "Identifier" not in fields or "CodeDirectory" not in fields:
        raise ValueError("Missing signing metadata")
    return fields


def report(host, candidate):
    for role, data in (("Host", host), ("Candidate", candidate)):
        print(role)
        for key, values in data.items():
            print(" ", key, "=", ", ".join(values))
    if ("library-validation" in host["CodeDirectory"][0] and
            candidate.get("Signature") == ["adhoc"]):
        print("Library validation enabled and candidate ad hoc signed. Expect rejection.")
        return 2
    print("Inconclusive. Metadata alone cannot establish loader acceptance.")
    return 3


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--host", type=Path, default=HOST)
    args = parser.parse_args()
    raise SystemExit(report(inspect(args.host), inspect(args.candidate)))
