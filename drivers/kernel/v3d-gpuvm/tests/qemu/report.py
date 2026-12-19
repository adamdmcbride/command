"""Replay four local QEMU receipts, bind to both images and output a compact record."""
import argparse
import gzip
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import run


def report(out, folders, init, tester):
    if len(folders) != 4:
        raise ValueError("expected main, off, regfail and on")
    main = Path(__file__).resolve().parents[2]
    run.read(main / "kernel.patch", run.PINS["main_patch"])
    run.read(main / "tests/qemu.patch", run.PINS["mock_patch"])
    packed = run.pack(run.read(init, run.PINS["init"]), run.read(tester, run.PINS["tester"]))
    cpio = gzip.decompress(packed)
    result = {"release": run.RELEASE, "pins": run.PINS, "images": {}, "console_sha256": {}}
    for profile in ("main", "mock"):
        raw = (out / (profile + ".Image.gz")).read_bytes()
        result["images"][profile] = dict(image_gz=run.sha(raw), image=run.sha(gzip.decompress(raw)))
    run.require(result["images"]["main"]["image"] != result["images"]["mock"]["image"],
                "identical main and mock")
    runner = run.sha(Path(run.__file__).read_bytes())
    for mode, path in zip(("main", "off", "regfail", "on"), folders):
        meta = json.loads((path / "inputs.json").read_text())
        recorded = json.loads((path / "result.json").read_text())
        log = (path / "console.log").read_bytes()
        digest = run.sha(log)
        expected = result["images"]["main" if mode == "main" else "mock"]
        run.require(meta == dict(**expected, pins=run.PINS, release=run.RELEASE, mode=mode,
                                 initrd=result.setdefault("initrd", meta["initrd"]),
                                 qemu=result.setdefault("qemu", meta["qemu"]), runner=runner,
                                 command=run.command(mode)), f"{mode} input mismatch")
        run.read(path / "Image", expected["image"])
        ramdisk = run.read(path / "initrd.gz", result["initrd"])
        run.require(gzip.decompress(ramdisk) == cpio, f"{mode} wrong guest payload")
        run.require(recorded == dict(mode=mode, accepted=True, qemu=0, log=digest) and
                    run.accepted(log.decode(), 0, mode), f"{mode} rejected")
        result["console_sha256"][mode] = digest
    result["runner"] = runner
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("build_outputs", type=Path)
    p.add_argument("runs", type=Path, nargs=4, help="main off regfail on, in order")
    p.add_argument("--init", required=True, type=Path)
    p.add_argument("--tester", required=True, type=Path)
    a = p.parse_args()
    print(json.dumps(report(a.build_outputs, a.runs, a.init, a.tester), sort_keys=True, indent=2))
