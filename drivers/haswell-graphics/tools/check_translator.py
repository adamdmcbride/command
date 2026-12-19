#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Offline comparison only. No device creation or modified GPU feature reports."""
import argparse
import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
PIN = "88dec0fc4b5921f9caf891d4cd4775571c7bed53"


def check_profile(cli, base, folder, name, i64, addresses, validator):
    # These four synthetic profiles are compiler inputs only. None of them
    # should ever be advertised by a driver as physical hardware support.
    data = json.loads(base.read_text())
    flags = {
        "VkPhysicalDeviceFeatures": {"shaderInt64": i64},
        "VkPhysicalDeviceVulkan12Features": {"bufferDeviceAddress": addresses},
    }
    key = "hypothetical_probe"
    data["capabilities"][key] = {"features": flags}
    for profile in data["profiles"].values():
        profile["capabilities"].append(key)
    profile_file = folder / (name + ".json")
    profile_file.write_text(json.dumps(data))
    prefix = folder / name
    command = [cli, folder / "probe.metallib", prefix.with_suffix(".spv"),
               "--function", "probe", "--profile", profile_file]
    env = dict(os.environ, METAL2VULKAN_REPRO_DIR=str(folder / "repros"))
    proc = subprocess.run(command, cwd=folder, env=env, timeout=45, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    output = prefix.with_suffix(".vert.spv")
    if i64 and addresses:
        if proc.returncode or not output.is_file():
            raise RuntimeError(f"{name} control failed: {proc.stdout}")
        subprocess.run([validator, "--target-env", "vulkan1.2", output], check=True)
        result = "validated vertex SPIR-V"
    else:
        required = ["IdentityDomains", "ShaderInt64", "BufferDeviceAddress"]
        if (proc.returncode != 2 or any(x not in proc.stdout for x in required)
                or list(folder.glob(name + ".*spv"))):
            raise RuntimeError(f"{name} unexpected result {proc.returncode}: {proc.stdout}")
        result = "refused at device setup"
    print(f"shaderInt64={int(i64)} bufferDeviceAddress={int(addresses)} {result}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path, help="metal2vulkan source checkout")
    parser.add_argument("--cli", type=Path)
    parser.add_argument("--validator", default="spirv-val")
    args = parser.parse_args()
    checkout = args.checkout.resolve()
    cli = (args.cli or checkout / "target/debug/metal2vulkan").resolve()
    rev = subprocess.check_output(["git", "-C", checkout, "rev-parse", "HEAD"],
                                  text=True).strip()
    if rev != PIN:
        raise RuntimeError(f"expected {PIN}, got {rev}")
    base = checkout / "crates/metal2vulkan-validation/profiles/below-floor/vk12-floor.json"
    with TemporaryDirectory(prefix="hsw-probe-") as directory:
        folder = Path(directory)
        subprocess.run(["xcrun", "metal", "-std=macos-metal2.4",
                        "-mmacosx-version-min=12.0", "-c", ROOT / "tests/profile_probe.metal",
                        "-o", folder / "probe.air"], check=True)
        subprocess.run(["xcrun", "metallib", folder / "probe.air",
                        "-o", folder / "probe.metallib"], check=True)
        for i64, addresses in [(False, False), (True, False), (False, True), (True, True)]:
            check_profile(cli, base, folder, f"case{int(i64)}{int(addresses)}",
                          i64, addresses, args.validator)


if __name__ == "__main__":
    main()
