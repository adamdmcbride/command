#!/bin/bash
# Command Engine, Skirmish AI host (GPL v2 or later).
#
# BARb for the Mac app on both processors (CX-PORT-3): build_barb.sh once for
# arm64 and once for x86_64, each for the app's oldest macOS
# (tools/macos-game/MinimumMacOS.arm64, MinimumMacOS) but not older than 13.3,
# from the same Recoil checkout and patch, then lipo -create into one library.
# Nothing is downloaded. (BARb formats floats with std::format, whose
# std::to_chars libc++ has from macOS 13.3: on an Intel Mac with 13.0 to 13.2 the
# game does not offer BARb, native_skirmish_ai_v1.gd has_this_processor.)
#
#   sim/ai_host/barb/make_universal.sh [OUT_DIR] [RECOIL_CHECKOUT]
#
# Result: OUT_DIR/libSkirmishAI.dylib (arm64 and x86_64) and OUT_DIR/BUILD.json
# (source, patch, each slice's SHA-256 and minimum macOS). Default OUT_DIR
# <engine>/dist/barb-universal, where tools/macos-game/stage_content.py takes it
# in place of the BAR package's arm64-only library. The two build folders
# (sim/build-ai.nosync/barb-pkg-*) can be removed afterwards.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
engine=$(cd "$here/../../.." && pwd)
out=${1:-$engine/dist/barb-universal}
src=${2:-$HOME/Developer/Command-Engine/.codex/recoil-clean/2026.06.08-rehydrated}
mac="$engine/tools/macos-game"
fail() { echo "BARB_UNIVERSAL_FAIL $*" >&2; exit 1; }
slices=()
for cpu in arm64 x86_64; do
	min=$(cat "$mac/MinimumMacOS")
	[[ $cpu == arm64 && -f "$mac/MinimumMacOS.arm64" ]] && min=$(cat "$mac/MinimumMacOS.arm64")
	min=$(printf '%s\n%s\n' "$min" 13.3 | sort -V | tail -1)
	build="$engine/sim/build-ai.nosync/barb-pkg-$cpu"
	ARCH=$cpu MACOS_MIN=$min sh "$here/build_barb.sh" "$src" "$build"
	lib="$build/recoil/AI/Skirmish/BARb/data/libSkirmishAI.dylib"
	[[ "$(lipo -archs "$lib")" == "$cpu" ]] || fail "$lib is $(lipo -archs "$lib"), not $cpu"
	"$mac/check_minos.sh" "$min" "$lib" >/dev/null || fail "$lib needs a newer macOS than $min"
	slices+=("$lib")
done
mkdir -p "$out"
lipo -create "${slices[@]}" -output "$out/libSkirmishAI.dylib.partial"
mv "$out/libSkirmishAI.dylib.partial" "$out/libSkirmishAI.dylib"
python3 - "$out" "$src" "$here/build-fixes.patch" "${slices[@]}" <<'EOF'
import hashlib, json, subprocess, sys
out, src, patch, *slices = sys.argv[1:]
sha = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()
def minos(path):
    text = subprocess.check_output(["vtool", "-show-build", path], text=True)
    return next(line.split()[1] for line in text.splitlines() if line.split()[:1] == ["minos"])
info = {
    "schema": "command.barb_universal.v1",
    "source": src,
    "source_commit": subprocess.run(["git", "-C", src, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip(),
    "build_fixes_sha256": sha(patch),
    "slices": {subprocess.check_output(["lipo", "-archs", p], text=True).strip(): {"sha256": sha(p), "minos": minos(p)} for p in slices},
    "library_sha256": sha(out + "/libSkirmishAI.dylib"),
}
json.dump(info, open(out + "/BUILD.json", "w"), indent=1)
print("BARB_UNIVERSAL_PASS", out + "/libSkirmishAI.dylib", " ".join(f"{k} macOS {v['minos']}" for k, v in info["slices"].items()))
EOF
