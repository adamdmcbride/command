"""Check the five same-process, FIFO swapchain diagnostic captures."""
import hashlib
from pathlib import Path
import re
import sys

def require(ok, message):
    if not ok:
        raise ValueError(message)

def check(folder, world, expected):
    log = (folder / "game.log").read_text()
    require(not re.search(r"^(?:SCRIPT |SHADER )?ERROR|device lost|PI_TEXTURE_REFUSED",
                          log, re.M | re.I), "runtime error")
    require("NATIVE_BENCH_RESULT ok" in log, "incomplete run")
    require("COMMAND_SWAPCHAIN fifo=1 vk_mode=2 size=1920x1080" in log, "FIFO")
    require(re.search(r"SWAP_USAGE supported=1 format=(?:44|37) size=1920x1080", log), "surface")
    sizes = re.findall(r"^ATTACH_WORLD color=(\S+) target=1920x1080", log, re.M)
    require(set(sizes) == {world} and world in ("1280x720", "1920x1080"), "world size")
    ticks = re.findall(r"^PI_TICK_HASH .*\n", log, re.M)
    require(len(ticks) == 311 and hashlib.sha256("".join(ticks).encode()).hexdigest() == expected, "tick prefix")
    tags = ["base", "direct", "base2", "direct2", "base3"]
    require(re.findall(r"^BLOCK (.*)", log, re.M) == tags, "block order")
    digests, counts = set(), {}
    for tag in tags:
        section = log.split("BLOCK " + tag + "\n", 1)[1].split("FROZEN ", 1)[0]
        require("FROZEN " + tag + " 310 2df121d2ad04d3b4 true" in log, "frozen state")
        if tag.startswith("direct"):
            require(re.search(r"^DIRECT route=final_(?:fused|composed)_batch swap=1$", section, re.M), tag)
        elif tag != "base":
            require("DIRECT route=disabled swap=0" in section, tag)
        passes = re.findall(r"PASSLOG frame=\d+ draws=(\d+) computes=0", section)
        require(len(set(passes)) == 1 and section.count("draw SCREEN ") == len(passes), "pass samples " + tag)
        counts[tag] = int(passes[0])
        raw = (folder / (tag + ".raw")).read_bytes()
        require(len(raw) == 1920 * 1080 * 4 and len(set(raw)) > 64, "invalid capture")
        digests.add(hashlib.sha256(raw).hexdigest())
    require(len(digests) == 1, "image drift")
    require(all(n == counts["base"] - int(k.startswith("direct")) for k,n in counts.items()), "pass delta")
    print(folder, world, counts["base"], "->", counts["direct"], digests.pop())

if __name__ == "__main__":
    check(Path(sys.argv[1]), sys.argv[2], sys.argv[3])
