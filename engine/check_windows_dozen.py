"""Check paired limited-token Windows sweep receipts, never infer an adapter from its index."""
import argparse
import json
from pathlib import Path, PureWindowsPath
import re
from windows_dozen import PINS


def read(folder, name):
    return (folder / name).read_text(encoding="utf-8", errors="strict")


def check(folder, count, rejection=None):
    assert read(folder, "done").strip() == "0"
    report = read(folder, "report")
    seen = {}
    for i in range(count):
        root = folder / f"g{i}"
        data = read(root, "stdout")
        errors = read(root, "stderr")
        assert "ERROR:" not in data + errors and "ONE_FRAME_REFUSED" not in data + errors
        if rejection:
            assert f"CES_DOZEN_V1 refused: {rejection}" in errors
            assert f"GPU {i} PID " not in report
            assert all(label not in data for label in ["ONE_FRAME ", "ONE_PRESENT ", "active=MESA_DOZEN"])
            continue
        receipt = re.findall(r"^CES_DOZEN_V1 active=MESA_DOZEN luid=([0-9a-f]+) device=(.+) dll=(.+)$", data, re.M)
        assert len(receipt) == 1
        luid, device, path = receipt[0]
        mapped = re.findall(rf"^GPU {i} PID (\d+) MAPPED (.+) (\w+)$", report, re.M)
        assert len(mapped) == 1
        pid, dll, digest = mapped[0]
        assert PureWindowsPath(dll) == PureWindowsPath(path) and digest.lower() == PINS["vulkan_dzn.dll"]
        assert f'Using "{device}" with driver: "' in errors and "vulkan_dzn.dll" in errors
        key = int(luid, 16)
        assert key and key not in seen
        counter = rf"pid_{pid}_luid_0x{key >> 32:08x}_0x{key & 0xffffffff:08x}_phys_\d+_eng_\d+_engtype_3d "
        assert re.search(counter, report, re.I), (pid, luid)

        def records(token):
            return [json.loads(line[len(token):]) for line in data.splitlines() if line.startswith(token)]

        frames, presents = records("ONE_FRAME "), records("ONE_PRESENT ")
        assert len(frames) == 142 and len(presents) == 143
        assert all(p["result"] == 0 and p["chains"] == 1 for p in presents)
        assert len({f["frame"] for f in frames} & {p["frame"] for p in presents}) == 142
        assert all(f["device"] == device and f["driver"].startswith("Dozen Mesa") and
                   f["target"] == "(1920, 1080)" and f["core"] == "full" for f in frames)
        assert {f["world"] for f in frames} == {"(1280, 720)", "(1920, 1080)"}
        assert any(f["screen_copy"] and f["depth_copy"] and f["alpha_after_copies"] for f in frames)
        images = re.findall(r"^SWEEP (\d+ \d+ \d+) ([a-f0-9]{64})$", data, re.M)
        assert [label for label, _ in images] == [f"0 {step} 0" for step in (0, 42, 43, 44, 45, 59, 60, 61)]
        seen[key] = (device, images)
        print(f"{device} {luid=} {pid=} matched 142 presents and {len(images)} readbacks")
    return seen


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Run without -O")
    parser = argparse.ArgumentParser(description=__doc__)
    for arm in ("preview", "export", "bad_driver", "missing_manifest"):
        parser.add_argument(arm, type=Path)
    parser.add_argument("--count", type=int, default=3)
    args = parser.parse_args()
    assert args.count > 0
    assert check(args.preview, args.count) == check(args.export, args.count)
    check(args.bad_driver, args.count, "vulkan_dzn.dll")
    check(args.missing_manifest, args.count, "dzn_icd.json")
    print("PASS paired images and pre-render refusal controls")
