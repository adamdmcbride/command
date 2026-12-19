#!/bin/sh
# Command Engine, Skirmish AI host (GPL v2 or later).
#
# Builds BARb (Recoil 2026.06.08's AI/Skirmish/BARb, CircuitAI 0ef3626, GPL v2)
# and Recoil's C AI interface from the oracle's Recoil checkout, in a build
# folder of its own: an APFS clone of the checkout (no copy of the data), the
# build fixes in build-fixes.patch applied to the clone only, Recoil's own
# CMake configured there, and only the two AI targets built. Nothing is
# downloaded and the shared checkout and oracle build are not touched.
#
#   sim/ai_host/barb/build_barb.sh [RECOIL_CHECKOUT] [BUILD_DIR]
#
# Result: BUILD_DIR/recoil/AI/Skirmish/BARb/data/libSkirmishAI.dylib
# (about 8.6 MB) and BUILD_DIR/recoil/AI/Interfaces/C/data/libAIInterface.dylib.
# The AI's data folder is BUILD_DIR/recoil-src/AI/Skirmish/BARb/data.
#
# IN_ORDER=1: the in-order build (in-order.patch, -DBARB_IN_ORDER): BARb's
# path and script jobs run on the AI's own thread at the start of its next
# update, results handled in that update, so a match no longer depends on
# thread timing;
# its AIInfo.lua says version "inorder". Use the same build on both sides of
# a comparison. Default BUILD_DIR then .../build-ai.nosync/barb-inorder.
#
# ARCH=x86_64 (CX-PORT-3): the same BARb for Intel Macs (default BUILD_DIR
# .../build-ai.nosync/barb-x86_64). sim/ai_host/barb/make_universal.sh builds
# both processors for the Mac app and joins them. Default ARCH arm64.
# MACOS_MIN=13.0: the oldest macOS the library runs on (default: this Mac's).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=${1:-$HOME/Developer/Command-Engine/.codex/recoil-clean/2026.06.08-rehydrated}
inorder=${IN_ORDER:-0}
arch=${ARCH:-arm64}
if [ "$inorder" = 1 ]; then out=${2:-$here/../../build-ai.nosync/barb-inorder}
elif [ "$arch" != arm64 ]; then out=${2:-$here/../../build-ai.nosync/barb-$arch}
else out=${2:-$here/../../build-ai.nosync}; fi
cxxflags=""
# Recoil's CMake picks sse2neon from CMAKE_SYSTEM_PROCESSOR, the host's unless the
# build says it is for another processor
cross=""
[ -n "${MACOS_MIN:-}" ] && export MACOSX_DEPLOYMENT_TARGET="$MACOS_MIN" && cross="-DCMAKE_OSX_DEPLOYMENT_TARGET=$MACOS_MIN"
[ "$arch" != "$(uname -m)" ] && cross="$cross -DCMAKE_SYSTEM_NAME=Darwin -DCMAKE_SYSTEM_PROCESSOR=$arch"
[ "$inorder" = 1 ] && cxxflags="-DBARB_IN_ORDER"
mkdir -p "$out"
if [ ! -d "$out/recoil-src" ]; then
	cp -cR "$src" "$out/recoil-src" 2>/dev/null || cp -R "$src" "$out/recoil-src"
	(cd "$out/recoil-src" && patch -p1 < "$here/build-fixes.patch")
	if [ "$inorder" = 1 ]; then (cd "$out/recoil-src" && patch -p1 < "$here/in-order.patch"); fi
fi
cmake -S "$out/recoil-src" -B "$out/recoil" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
	-DCMAKE_OSX_ARCHITECTURES="$arch" $cross -DAI_TYPES=NATIVE -DNO_SOUND=ON -DTRACY_ENABLE=OFF \
	-DAI_EXCLUDE_REGEX="CircuitAI|CppTestAI|NullAI" \
	-DCMAKE_C_FLAGS="-Wno-error=incompatible-function-pointer-types" -DCMAKE_CXX_FLAGS="$cxxflags" > "$out/recoil-configure.log"
ninja -C "$out/recoil" -j "${JOBS:-6}" AI/Skirmish/BARb/data/libSkirmishAI.dylib AI/Interfaces/C/data/libAIInterface.dylib
