#!/bin/bash
# Builds dist/ces, the whole program: the studio's Rust and C++, linked to the engine. Needs cargo, cmake and a kit (engine/kit.sh makes
# it; KIT: its folder). GODOT_CPP: a godot-cpp checkout; GODOT_API: an extension_api.json of the engine.
# JOBS: how many things at once.
#   build.sh ios ios-simulator tvos tvos-simulator windows pi      (any of them)
# builds in its place what `ces build` makes games for those of, and puts each where ces looks: COMMAND_KITS, else
# ~/Library/Application Support/Command Engine/kits. KIT-PLATFORM is then its kit's folder.
set -euo pipefail
if [[ ${1:-} == all ]]; then
  shift
  exec cargo run -q --release --locked --offline --manifest-path "$(dirname "$0")/engine/host/Cargo.toml" --target-dir "$(dirname "$0")/target/host" -- "$@"
fi
JOBS=${JOBS:-8}
export CARGO_BUILD_JOBS=${CARGO_BUILD_JOBS:-4}
cd "$(dirname "$0")"
# The static library below is read from this exact directory.
export CARGO_TARGET_DIR="$PWD/target"
D=~/Developer
GODOT_CPP=${GODOT_CPP:-$D/Command-Engine/tmp/godot-cpp}
GODOT_API=${GODOT_API:-$D/Command-Engine/godot/extension_api.json}
KIT=${KIT:-$D/Command-Engine-cache/studio-engine/kit}
KITS=${COMMAND_KITS:-$HOME/Library/Application Support/Command Engine/kits}
if [[ " $* " == *" windows "* && -n ${COMMAND_WINDOWS_DZN_DIR:-} && -z ${COMMAND_KITS:-} && -z ${STUDIO_OUT:-} ]]; then
  echo "The experimental Windows Mesa kit requires a private COMMAND_KITS directory." >&2
  exit 1
fi

# the studio's own code, into $OUT: libcommand_binding.a (C++), libcommand.a (Rust), libgodot-cpp.a and the battle simulation
# CXX: the compiler; RUST: Rust's name of the platform; CMAKE: what cmake is told; DEFINES
code() {
  [[ -f $1/engine.o || -f $1/engine.a ]] || { echo "no engine kit in $1: run engine/kit.sh" >&2; exit 1; }
  # Keep simulation CMake flags independent of the presentation profile.
  local TUNE=${STUDIO_CPU_FLAGS:-} CPP=${2:-$OUT/godot-cpp}
  if [[ $# -gt 1 || ! -f $CPP/done || binding/classes.json -nt $CPP/done ]]; then
    rm -f "$CPP/done"
    nice cmake -S "$GODOT_CPP" -B $CPP -DGODOTCPP_TARGET=template_release -DGODOTCPP_CUSTOM_API_FILE="$GODOT_API" \
      -DGODOTCPP_BUILD_PROFILE="$PWD/binding/classes.json" -DCMAKE_BUILD_TYPE=Release "${CMAKE[@]}" -DCMAKE_CXX_FLAGS="$TUNE -fno-fast-math -ffp-contract=off" >/dev/null
    nice cmake --build "$CPP" -j "$JOBS" >/dev/null
    touch "$CPP/done"
  fi
  cmake -S battle -B $OUT/battle -DCMAKE_BUILD_TYPE=Release "${CMAKE[@]}" >/dev/null
  nice cmake --build $OUT/battle -j $JOBS >/dev/null
  rm -rf "$OUT/engine"
  mkdir -p "$OUT/engine"
  python3 graphics/embed.py $OUT/engine
  export OUT PINOCCHIO="$CXX $TUNE -std=c++14 -w" COMPILE="$CXX $TUNE -std=c++20 -DXA_MULTITHREADED=0 $DEFINES -I$OUT/engine -I../sim/core/include -I../dispatcher/include -I$GODOT_CPP/include -I$GODOT_CPP/gdextension -I$CPP/gen/include"
  if [[ -n ${MAC_ARCH:-} && ( -n ${COMMAND_CESIUM_PREFIX:-} || -n ${COMMAND_CESIUM_DEPS:-} ) ]]; then
    COMPILE+=" -DCOMMAND_STUDIO_CESIUM"
    nice $COMPILE -O3 -fvisibility=hidden -ffp-contract=off -I"${COMMAND_CESIUM_PREFIX:?}/include" -I"${COMMAND_CESIUM_DEPS:?}/include" \
      -DGLM_FORCE_XYZW_ONLY -DGLM_FORCE_EXPLICIT_CTOR -DGLM_FORCE_INTRINSICS -DGLM_ENABLE_EXPERIMENTAL -DSPDLOG_COMPILED_LIB -DSPDLOG_FMT_EXTERNAL -DLIBASYNC_STATIC \
      -c ../sim/tiles_godot/command_tiles3d.cpp -o "$OUT/engine/command_tiles3d.o"
    nice $COMPILE -O3 -fvisibility=hidden -ffp-contract=off -c ../sim/core/src/planet.cpp -o "$OUT/engine/planet.o"
  fi
  printf '%s\n' xatlas/xatlas.cpp pinocchio/pinocchio.cpp retopology/*.cc binding/*.cpp graphics/*/native/*.cpp $OUT/engine/text.cpp ../dispatcher/src/dispatcher.cpp |
    xargs -P $JOBS -I F bash -c 'N=${0##*/}; [[ $N == pinocchio.cpp ]] && COMPILE=$PINOCCHIO
      nice $COMPILE -O3 -fvisibility=hidden -fno-exceptions -ffp-contract=off -c $0 -o $OUT/engine/${N%.*}.o' F
  ${AR:-ar} rcs $OUT/engine/libcommand_binding.a $OUT/engine/*.o
  rm $OUT/engine/*.o
  cp $CPP/bin/libgodot-cpp.*.a $OUT/engine/libgodot-cpp.a
}

desktop_code() {
  # Keep the input checkout and other targets untouched. The binding library
  # and every consumer of its inline class macros need the same headers.
  python3 -I -B engine/windows_binding.py "$GODOT_CPP" "$GODOT_API" "$OUT/binding-src-v2"
  local GODOT_CPP GODOT_API
  GODOT_CPP=$(cd "$OUT/binding-src-v2" && pwd -P)
  GODOT_API="$GODOT_CPP/gdextension/extension_api-4-8.json"
  code "$1" "$OUT/binding-cmake"
}

mac() {
  check_kit mac "$KIT"
  local MAC_ARCH=${STUDIO_MAC_ARCH:-arm64}
  OUT=${STUDIO_OUT:-target} CXX="clang++ -arch $MAC_ARCH -mmacosx-version-min=13.0" DEFINES="-DMACOS_ENABLED -DUNIX_ENABLED"
  CMAKE=(-DCMAKE_OSX_ARCHITECTURES=$MAC_ARCH -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0)
  if [[ -n ${STUDIO_OUT:-} ]]; then
    RUST=${STUDIO_TRIPLE:?}
    export MACOSX_DEPLOYMENT_TARGET=13.0 BOX3D_FLAGS="-arch $MAC_ARCH"
    desktop_code "$KIT"
    rust
    local mode=game
  else
    web/build.sh
    MACOSX_DEPLOYMENT_TARGET=13.0 nice cargo build -q --release --offline
    desktop_code "$KIT"
    cp target/release/libcommand.a "$OUT/engine/"
    local mode=dist
  fi
  rustc --edition=2021 engine/mac_link.rs -o "$OUT/engine/mac-link"
  "$OUT/engine/mac-link" "$KIT" "$OUT" "$MAC_ARCH" "$mode"
}

# Rust for another platform: rustup's, or, with only Rust's source (rust-src), its standard library built here
rust() {
  local ROOT=$(rustc --print sysroot)/lib/rustlib STD=()
  if [[ ! -d $ROOT/$RUST ]]; then
    [[ -d $ROOT/src ]] || { echo "Rust cannot build for $RUST here: rustup target add $RUST (or rustup component add rust-src)" >&2; exit 1; }
    export RUSTC_BOOTSTRAP=1; STD=(-Z build-std=std,panic_abort)
  fi
  # rquickjs has its list of QuickJS's calls for a Mac; on a phone's 64-bit ARM they are the same
  if [[ -z ${STUDIO_OUT:-} ]]; then
    for F in "${CARGO_HOME:-$HOME/.cargo}"/registry/src/*/rquickjs-sys-*/src/bindings/aarch64-apple-darwin.rs; do cp -n $F "$(dirname $F)/$RUST.rs" || true; done
  fi
  nice cargo rustc -q --release --lib --crate-type staticlib --target $RUST "${STD[@]+"${STD[@]}"}"
  cp target/$RUST/release/libcommand.a $OUT/engine/
}

# the game program for a platform: the engine with the studio's code; a game is that and its pack
put() {
  mkdir -p "$KITS"
  rm -rf "$KITS/$1.new"
  mkdir "$KITS/$1.new"
  cp "$OUT/$2" "$KITS/$1.new/"
  if [[ $1 == windows && -n ${COMMAND_WINDOWS_DZN_DIR:-} ]]; then
    python3 -B engine/windows_dozen.py "$KITS/$1.new"
  fi
  rm -rf "$KITS/$1"
  mv "$KITS/$1.new" "$KITS/$1"
  ls -l "$KITS/$1" | awk 'NR>1 {print $5, $9}'
}

FRAMEWORKS="UIKit Foundation CoreGraphics QuartzCore Metal MetalFX GameController CoreHaptics AVFoundation AVFAudio AudioToolbox CoreAudio CoreMedia CoreVideo
  Security SystemConfiguration SwiftUI UniformTypeIdentifiers IOSurface"
apple() {
  check_kit "$1" "$KIT-$1"
  local SDK VERSION TRIPLE ROOT SYSTEM=iOS LINK=() F
  case $1 in
    ios) SDK=iphoneos VERSION=15.0 TRIPLE=arm64-apple-ios15.0 RUST=aarch64-apple-ios;;
    ios-simulator) SDK=iphonesimulator VERSION=15.0 TRIPLE=arm64-apple-ios15.0-simulator RUST=aarch64-apple-ios-sim;;
    tvos) SDK=appletvos VERSION=17.0 TRIPLE=arm64-apple-tvos17.0 RUST=aarch64-apple-tvos;;
    tvos-simulator) SDK=appletvsimulator VERSION=17.0 TRIPLE=arm64-apple-tvos17.0-simulator RUST=aarch64-apple-tvos-sim;;
  esac
  ROOT=$(xcrun --sdk $SDK --show-sdk-path)
  local VARIABLE=IPHONEOS_DEPLOYMENT_TARGET; [[ $1 == tvos* ]] && VARIABLE=TVOS_DEPLOYMENT_TARGET SYSTEM=tvOS
  export BOX3D_FLAGS="-target $TRIPLE -isysroot $ROOT"
  OUT=${STUDIO_OUT:-target/$1} CXX="xcrun --sdk $SDK clang++ -target $TRIPLE" DEFINES="-DIOS_ENABLED -DUNIX_ENABLED"
  CMAKE=(-DCMAKE_SYSTEM_NAME=$SYSTEM -DCMAKE_OSX_SYSROOT=$SDK -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=$VERSION)
  code "$KIT-$1"
  (export $VARIABLE=$VERSION; rust)
  for F in $FRAMEWORKS; do [[ ! -d $ROOT/System/Library/Frameworks/$F.framework ]] || LINK+=(-framework $F); done # the Simulator lacks MetalFX
  $CXX -O3 engine/apple.mm "$KIT-$1/engine.a" $OUT/engine/*.a $(find $OUT/battle -name '*.a') -L"$(dirname "$(xcrun --find swiftc)")/../lib/swift/$SDK" -L"$ROOT/usr/lib/swift" \
    -Wl,-ObjC -Wl,-dead_strip "${LINK[@]}" -lz -o $OUT/game
  xcrun strip -x $OUT/game
  put $1 game
}

windows() {
  check_kit windows "$KIT-windows"
  OUT=${STUDIO_OUT:-target/windows} CXX="x86_64-w64-mingw32-clang++" AR=x86_64-w64-mingw32-ar RUST=x86_64-pc-windows-gnu DEFINES="-DWINDOWS_ENABLED -DMINGW_ENABLED"
  CMAKE=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64 -DCMAKE_C_COMPILER=x86_64-w64-mingw32-clang -DCMAKE_CXX_COMPILER=$CXX -DCMAKE_AR=$(command -v $AR) -DCMAKE_RANLIB=$(command -v x86_64-w64-mingw32-ranlib)
    -DZLIB_INCLUDE_DIR="$KIT-windows" -DZLIB_LIBRARY="$KIT-windows/engine.a")
  export BOX3D_FLAGS="--target=x86_64-w64-mingw32" CLANG=x86_64-w64-mingw32-clang AR CC_x86_64_pc_windows_gnu=x86_64-w64-mingw32-clang AR_x86_64_pc_windows_gnu=$AR
  desktop_code "$KIT-windows"
  rust
  # not --gc-sections: it takes out what godot-cpp does at the start
  cargo run -q --locked --offline --manifest-path engine/host/Cargo.toml --target-dir "$OUT/host-link" -- windows link "$KIT-windows" "$OUT" || return 1
  [[ -n ${STUDIO_OUT:-} ]] || put windows game.exe
}

# a Raspberry Pi 5 (Linux arm64), by Zig's clang as engine/pi-wrappers.sh makes it: PI_CLANG is its folder (made here if it is not set, from
# PI_PYTHON, a Python with ziglang). Rust needs its standard library for the target (rustup target add aarch64-unknown-linux-gnu).
check_kit() {
  env -u CARGO_TARGET_AARCH64_APPLE_DARWIN_RUSTFLAGS -u CARGO_TARGET_X86_64_APPLE_DARWIN_RUSTFLAGS cargo run -q --locked --offline --manifest-path engine/host/Cargo.toml --target-dir "$PWD/target/kit-host" -- pin check "$@"
}
check_pi_kit() {
  check_kit pi "$1" "$2"
}
pi() {
  local W=${PI_CLANG:-$PWD/target/pi-clang}
  [[ -x $W/clang++ ]] || engine/pi-wrappers.sh "$W" "${PI_PYTHON:-python3}"
  check_pi_kit "$KIT-pi" "$W"
  export PATH=$W:$PATH
  OUT=${STUDIO_OUT:-target/pi} CXX="$W/clang++" AR="$W/ar" RUST=aarch64-unknown-linux-gnu DEFINES="-DLINUXBSD_ENABLED -DUNIX_ENABLED"
  CMAKE=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_C_COMPILER=$W/clang -DCMAKE_CXX_COMPILER=$W/clang++ -DCMAKE_AR=$W/ar -DCMAKE_RANLIB=$W/ranlib
    -DZLIB_INCLUDE_DIR="$KIT-pi" -DZLIB_LIBRARY="$KIT-pi/engine.a")
  export BOX3D_FLAGS="" CLANG=$W/clang AR CC_aarch64_unknown_linux_gnu=$W/clang AR_aarch64_unknown_linux_gnu=$W/ar
  # Scope CPU features to target crates. Cargo gives global flags precedence.
  if [[ -z ${RUSTFLAGS+x}${CARGO_ENCODED_RUSTFLAGS+x}${CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS+x} ]]; then
    CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS=$(python3 -B engine/target_receipt.py pi --mode "${PI_RUST_PROFILE:-pi5}" --flags-only)
    export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS
  fi
  desktop_code "$KIT-pi"
  rust
  $CXX -O3 -Wl,--whole-archive "$KIT-pi/engine.a" -Wl,--no-whole-archive $OUT/engine/*.a $(find $OUT/battle -name '*.a') $(cat "$KIT-pi/flags") -lm -ldl -lpthread \
    -Wl,--gc-sections ${UNSTRIPPED:--s} -o $OUT/game
  [[ -n ${STUDIO_OUT:-} ]] || put pi game
}

# a Linux x86-64 PC (Haswell and later), by Zig's clang: LINUX_CLANG is the folder of its wrappers, as for the kit.
# Rust needs its standard library for the target (rustup target add x86_64-unknown-linux-gnu).
linux() {
  check_kit linux "$KIT-linux"
  local W=${LINUX_CLANG:?the folder of clang wrappers for Linux x86-64}
  export PATH=$W:$PATH
  OUT=${STUDIO_OUT:-target/linux} CXX="$W/clang++" AR="$W/ar" RUST=x86_64-unknown-linux-gnu DEFINES="-DLINUXBSD_ENABLED -DUNIX_ENABLED"
  CMAKE=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=x86_64 -DCMAKE_C_COMPILER=$W/clang -DCMAKE_CXX_COMPILER=$W/clang++ -DCMAKE_AR=$W/ar -DCMAKE_RANLIB=$W/ranlib
    -DZLIB_INCLUDE_DIR="$KIT-linux" -DZLIB_LIBRARY="$KIT-linux/engine.a")
  export BOX3D_FLAGS="" CLANG=$W/clang AR CC_x86_64_unknown_linux_gnu=$W/clang AR_x86_64_unknown_linux_gnu=$W/ar
  export CARGO_TARGET_X86_64_UNKNOWN_LINUX_GNU_RUSTFLAGS=${CARGO_TARGET_X86_64_UNKNOWN_LINUX_GNU_RUSTFLAGS:--C target-cpu=haswell}
  desktop_code "$KIT-linux"
  rust
  $CXX -O3 -Wl,--whole-archive "$KIT-linux/engine.a" -Wl,--no-whole-archive $OUT/engine/*.a $(find $OUT/battle -name '*.a') $(cat "$KIT-linux/flags") -lm -ldl -lpthread \
    -Wl,--gc-sections ${UNSTRIPPED:--s} -o $OUT/game
  [[ -n ${STUDIO_OUT:-} ]] || put linux game
}

for P in "${@:-mac}"; do
  case $P in
    mac) (mac);;
    ios*|tvos*) (apple $P);;
    windows) (windows);;
    pi) (pi);;
    linux) (linux);;
    *) echo "build.sh: no platform $P" >&2; exit 1;;
  esac
done
