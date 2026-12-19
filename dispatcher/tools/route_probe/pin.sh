#!/bin/bash
# Run only on the M5 test host. Leave each capture intact for review.
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
B=$HOME/Developer/command-build
capture=$(mktemp -d "$B/render635e.XXXXXXXX")
cd "$capture"
echo "Capture: $PWD"
cp "$src"/{route.gd,upscale.gd,project.godot} .
shasum -a 256 -c "$src/pin.sha256"
"$B/build-lock.sh" take render635e
trap '"$B/build-lock.sh" release render635e' EXIT
"$B/gpu-turn.sh" quiet render635e
python3 - <<'PY'
import hashlib
from pathlib import Path
import json, subprocess, shlex
root=Path.home()/"Developer/command-build/godot-testall-635e230bc811"
env=json.loads((root/".scons_env.json").read_text())
obj=root/"bin/obj"
files=sorted(p for p in (obj/"platform/macos").rglob("*.macos.editor.arm64.o") if p.parent.name in ("macos","editor"))
libs=sorted(obj.rglob("*.macos.editor.arm64.a"))
def digest(data):
    return hashlib.sha256(data).hexdigest()

extra = []
for flag in env["LINKFLAGS"]:
    if flag.startswith("-L"):
        for lib in env["LINKFLAGS"]:
            path = Path(flag[2:]) / ("lib" + lib[2:] + ".a")
            if lib.startswith("-l") and path.is_file():
                extra.append(path)
inputs = "".join(digest(p.read_bytes()) for p in files + libs + extra)
if digest(inputs.encode()) != "de71108f07053a80f7b99af87dd53550faa8414a1f59d6a03c683b32b97b5eaf":
    raise SystemExit("Changed Godot or static library inputs")
if "clang-2100.4.1.1" not in subprocess.check_output(["clang++", "--version"], text=True):
    raise SystemExit("Wrong Apple clang")

flags=[{"$MACOS_SDK_PATH":env["MACOS_SDK_PATH"],"$OPTIMIZELEVEL":env["OPTIMIZELEVEL"]}.get(f,f) for f in env["LINKFLAGS"]]
expected = {"static": "5fae85991a0675a803d787bc1903d5731c082893b9f28b5ec811117570f8cfb0",
            "loader": "05c9b8cea0b510ca9aed120e5b404dfff7f8fb16d127bea5314ed93283500c0a"}
sdk=Path.home()/"VulkanSDK/1.4.363.1/macOS/lib"
for name in ("static","loader"):
    args=flags.copy()
    if name=="loader":
        i=args.index("-lMoltenVK")
        args[i:i+1]=[str(sdk/"libvulkan.1.dylib"),"-rpath",str(sdk)]
    cmd=["clang++","-o",name,*args,*map(str,files),*map(str,libs),"-lpthread","-lz"]
    Path(name+".cmd").write_text(" ".join(map(shlex.quote,cmd))+"\n")
    if digest(Path(name+".cmd").read_bytes()) != expected[name]:
        raise SystemExit("Changed link command")
    subprocess.run(cmd,check=True)
PY
"$B/build-lock.sh" release render635e
trap - EXIT
shasum -a 256 -c "$src/pin.sha256"
shasum -a 256 static loader > identity.txt
K=$(awk 'NR==1 {print $2}' "$src/pin.sha256")
S=$HOME/VulkanSDK/1.4.363.1/macOS
"$B/gpu-turn.sh" share render635e pin-link || exit 1
trap '"$B/gpu-turn.sh" release render635e' EXIT
for name in loader static; do
    mkdir -p "$name-run/home/Library/Caches"
    rc=0
    /usr/bin/perl -e 'alarm 120; exec @ARGV' env HOME="$PWD/$name-run/home" \
        DYLD_PRINT_LIBRARIES=1 \
        DYLD_FALLBACK_LIBRARY_PATH="$S/lib" VK_DRIVER_FILES="$K" VK_LOADER_DEBUG=driver \
        COMMAND_MFX_REFUSE=0 ROUTE_PNG="$PWD/$name-run/frame.png" \
        "$PWD/$name" --verbose --rendering-driver vulkan --fixed-fps 60 --quit-after 60 --script upscale.gd -- fsr2 > "$name-run/run.log" 2>&1 || rc=$?
    echo "$name $rc" |tee "$name-run/exit.txt"
done
"$B/gpu-turn.sh" release render635e
trap - EXIT
python3 "$src/verify_pin.py" | tee receipt.json
