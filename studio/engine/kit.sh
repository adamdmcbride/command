#!/bin/bash
# Builds the engine half of ces: our Godot (tools/command-godot/GodotRevision) without its editor, as one file that ../build.sh links
# the studio's own code to in seconds. Needed only when Godot itself changes. Run in a checkout of that revision made for this (a few
# lines of it are changed); scons must be on the PATH.
#   kit.sh [mac ios ios-simulator tvos tvos-simulator windows pi | all] [what scons is to be told: -j14]      (mac, if none is named)
# Leaves bin/kit (the Mac's) and bin/kit-PLATFORM: the engine, and the linker's flags. COMMAND_LIBS: the folder of ../build.sh's
# libraries, for the one link that tells which of the Mac's own the engine takes.
# Fetches Zylann's godot_voxel (MIT), for land to dig, beside the Godot checkout the first time.
VOXEL=44ef4bf1e9914fed7c02b5577c494ff11342d2d2
set -euo pipefail
[[ -f SConstruct && -d modules/gdscript ]] || { echo "run this in a Godot checkout" >&2; exit 1; }
ALL="mac ios ios-simulator tvos tvos-simulator windows pi" WANTED="" TELL=()
for A in "$@"; do
  case " $ALL all " in *" $A "*) WANTED+=" $A";; *) TELL+=("$A");; esac
done
WANTED=${WANTED:- mac}; [[ $WANTED == *" all"* ]] && WANTED=$ALL
if [[ " $WANTED " == *" windows "* && -n ${COMMAND_PC:-}${SEND_ONLY:-} ]]; then
  echo "Windows PC relay unavailable. Unset COMMAND_PC and SEND_ONLY to build locally." >&2
  exit 78
fi
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
rm -rf command_module
mkdir -p command_module/command bin
cp "$HERE"/{config.py,SCsub,register_types.h,register_types.cpp,adapter_count.h} command_module/command/
[[ -d ../godot_voxel ]] || git clone -q https://github.com/Zylann/godot_voxel.git ../godot_voxel
if [[ " $WANTED " == *" windows "* && -n ${COMMAND_WINDOWS_DZN_DIR:-} ]]; then
  cp "$HERE"/{windows_dozen.h,dozen_identity.h,command_sim_windows.h,command_sim_policy.h} command_module/command/
  printf '#define COMMAND_WINDOWS_DOZEN 1\n' >command_module/command/register_types.cpp
  cat "$HERE/register_types.cpp" >>command_module/command/register_types.cpp
fi
mkdir command_module/voxel
git -C ../godot_voxel archive $VOXEL | tar x -C command_module/voxel
OFF="astcenc betsy bmp camera csg cvtt gridmap jsonrpc lightmapper_rd mobile_vr mono
  msdfgen objectdb_profiler openxr tga theora tinyexr upnp vhacd visionos_xr webrtc
  webxr xatlas_unwrap godot_physics_3d"
# PLATFORM's log is bin/kit-PLATFORM.log; arguments go to scons
engine() (
  # Nested inside the Windows / Pi platform overlay. Restore that exact input on exit.
  cache_state=$(python3 -I -B "$HERE/pipeline_overlay.py" apply "$1") || exit 1
  trap 'python3 -I -B "$HERE/pipeline_overlay.py" restore "$cache_state" || exit 1' EXIT
  local LOG=bin/kit-$1.log LTO=none OFF="$OFF"
  if [[ $1 == pi ]]; then
    LTO=full
    OFF=${OFF#astcenc }
  fi
  shift
  set -- "$@" arch=${ARCH:-arm64} optimize=speed lto=$LTO debug_symbols=no verbose=yes custom_modules=command_module \
    opengl3=${GLES:-no} angle=no accesskit=no disable_xr=yes disable_path_overrides=no module_text_server_fb_enabled=no \
    voxel_sqlite=no voxel_fast_noise_2=no $(for m in $OFF; do echo module_${m}_enabled=no; done) ${TELL[@]+"${TELL[@]}"}
  if [[ $1 == --windows-inputs ]]; then
    shift
    nice "$@" || exit "$?"
    exit 0
  fi
  nice scons "$@" |
    tee $LOG | grep -E 'error|rror:|undefined|ld: ' -A4 | cut -c1-300 || true
)
mac() {
  cp "${COMMAND_LIBS:-$HERE/../target/engine}"/*.a command_module/command/
  rm -f bin/godot.macos.template_debug.${ARCH:-arm64}
  # a tool asked for by name (command play ...) runs in place of the engine
  MAIN=platform/macos/godot_main_macos.mm
  grep -q command_tools $MAIN || perl -0pi -e 's/^(.*int main\(int argc, char \*\*argv\) \{\n)/extern "C" int command_tools();\n$1\tif (const int code = command_tools(); code >= 0) {\n\t\treturn code;\n\t}\n/m' $MAIN
  grep -q 'code = command_tools' $MAIN || { echo "$MAIN is not as expected" >&2; exit 1; }
  # The Mac player must be able to use the private Mesa ICD. Keep Metal for
  # native implementations and standalone developer controls. Do not link MoltenVK.
  engine mac platform=macos target=template_debug vulkan=yes use_volk=yes etcpak_export_templates=yes
  LINK=$(grep -E '^[^ ]*clang\+\+ .*-o bin/godot\.' bin/kit-mac.log | tail -1)
  [[ -n "$LINK" ]] || { echo "no link in bin/kit-mac.log" >&2; exit 1; }
  OBJECTS=() FLAGS=()
  set -- ${LINK#* }
  while (($#)); do
    case $1 in
      -o|-isysroot) [[ $1 == -o ]] || FLAGS+=("-isysroot" SDK); shift;;
      *command_binding.a|*libcommand.a|*godot-cpp.a) ;;
      *.o|*.a) OBJECTS+=("$1");;
      -framework) FLAGS+=("$1" "$2"); shift;;
      -l*|-Wl,*) FLAGS+=("$1");;
      -L*|-arch|arm64|x86_64|-mmac*|-O*|-f*) ;;
      *) echo "link: left out $1" >&2;;
    esac
    shift
  done
  rm -rf bin/kit && mkdir bin/kit
  ld -r -arch ${ARCH:-arm64} -platform_version macos 13.0 "$(xcrun --show-sdk-version)" -all_load -o bin/kit/engine.o "${OBJECTS[@]}"
  strip -S bin/kit/engine.o 2>/dev/null || true
  echo "${FLAGS[@]}" > bin/kit/flags
  ls -l bin/kit; cat bin/kit/flags
}
# iPhone, iPad and Apple TV, all from Godot's iOS. apple.patch lets it draw in Apple's Simulator and be built for a TV
apple() {
  grep -q TVOS_ENABLED platform/ios/detect.py || patch -p1 -s < "$HERE/apple.patch"
  local SIMULATOR=no TV=no NAME=.ios.template_release.arm64
  [[ $1 == tvos* ]] && TV=yes NAME+=.tvos
  [[ $1 == *-simulator ]] && SIMULATOR=yes NAME+=.simulator
  rm -rf bin/libgodot$NAME.a bin/kit-$1
  engine $1 platform=ios target=template_release vulkan=no simulator=$SIMULATOR tvos=$TV
  mkdir bin/kit-$1 && mv bin/libgodot$NAME.a bin/kit-$1/engine.a
  ls -l bin/kit-$1
}
# a PC, drawn with Vulkan, by any mingw-w64 with LLVM on the PATH (github.com/mstorsjo/llvm-mingw, or mingw.sh here), on Windows or not
windows() {
  local work
  command -v x86_64-w64-mingw32-clang++ >/dev/null || { echo "no x86_64-w64-mingw32-clang++ on the PATH: get llvm-mingw, or make one with engine/mingw.sh" >&2; exit 1; }
  # a tool asked for by name (ces play ...) runs in place of the engine, as on the Mac: the studio's window calls its own program
  MAIN=platform/windows/godot_windows.cpp
  grep -q command_tools $MAIN || perl -0pi -e 's/^(int widechar_main\(int argc, wchar_t \*\*argv\) \{\n)/extern "C" int command_tools();\n$1\tif (const int code = command_tools(); code >= 0) {\n\t\treturn code;\n\t}\n/m' $MAIN
  grep -q 'code = command_tools' $MAIN || { echo "$MAIN is not as expected" >&2; exit 1; }
  work=$(mktemp -d bin/.windows-XXXXXXXX) || exit 1
  echo "Windows build logs in $work" >&2
  ARCH=x86_64 engine windows --windows-inputs cargo run -q --locked --offline --manifest-path "$HERE/host/Cargo.toml" --target-dir "$work/host" -- windows objects "$work" platform=windows target=template_release use_mingw=yes use_llvm=yes d3d12=no vulkan=yes use_streamline=no || exit 1
  if [[ "$prior_driver" == "$base" ]]; then
    trap - EXIT
    restore_driver
  fi
  [[ $(hash_driver) == "$prior_driver" ]] || { echo "Windows driver changed, keeping edits" >&2; exit 1; }
  [[ ! -e bin/kit-windows && ! -L bin/kit-windows ]] || { echo "Windows kit already exists" >&2; exit 1; }
  mv "$work/kit" bin/kit-windows || exit 1
}
# A Raspberry Pi 5 (Linux arm64), drawn with Vulkan (V3DV) and, as a fallback, OpenGL ES (GLES=yes, the default for this one), cross-built by
# clang with a Linux arm64 target: PI_CLANG is the folder of wrappers (clang, clang++, ar, ranlib, pkg-config) that make it so, such as
# command-build/pi-1/w (zig cc -target aarch64-linux-gnu.2.41 -mcpu=cortex_a76). Godot finds its Linux libraries (X11, ALSA, ...) at run time.
pi() {
  local LINK W OBJECTS=() FLAGS=() AR
  [[ -n ${PI_CLANG:-} && -x $PI_CLANG/clang++ ]] || { echo "PI_CLANG: the folder of clang and clang++ wrappers that build for Linux arm64 (see the top of this function)" >&2; exit 1; }
  AR=$PI_CLANG/ar
  rm -f bin/godot.linuxbsd.template_release.arm64*
  GLES=${GLES:-yes} PATH=$PI_CLANG:$PATH engine pi platform=linuxbsd target=template_release production=yes module_astcenc_enabled=yes vulkan=yes use_llvm=yes use_static_cpp=no \
    wayland=no CC=clang CXX=clang++ AR=ar RANLIB=ranlib import_env_vars=PATH,HOME
  LINK=$(grep -E '^[^ ]*clang\+\+ .*-o bin/godot\.linuxbsd\.template_release\.arm64' bin/kit-pi.log | tail -1)
  [[ -n "$LINK" ]] || { echo "no link in bin/kit-pi.log" >&2; exit 1; }
  rm -rf bin/kit-pi && mkdir bin/kit-pi
  for W in ${LINK#* }; do
    case $W in
      bin/godot.*) ;;
      *.o|*.a) OBJECTS+=("$W");;
      -l*|-Wl,*|-pthread|-rdynamic|-pie) FLAGS+=("$W");;
      -o|-s|-L*|-O*|-f*|-m*|-target|-stdlib*|-g*|--target*) ;;
      *) echo "link: left out $W" >&2;;
    esac
  done
  # (Godot's libraries are archives of archives: the one archive of everything has their members)
  { echo "create bin/kit-pi/engine.a"; for W in "${OBJECTS[@]}"; do echo "$([[ $W == *.a ]] && echo addlib || echo addmod) $W"; done; echo save; echo end; } | "$AR" -M
  cp thirdparty/zlib/{zlib,zconf}.h bin/kit-pi/ # the battle simulation uses Godot's zlib
  echo "${FLAGS[@]}" > bin/kit-pi/flags
  python3 -IB "$HERE/pi_overlay.py" record-kit bin/kit-pi "$PI_CLANG"
  ls -l bin/kit-pi; cat bin/kit-pi/flags
}
# Restore the exact incoming source set before another platform sees it.
pi_kit() (
  prior=$(python3 -B "$HERE/pi_overlay.py" apply) || exit 1
  trap 'python3 -B "$HERE/pi_overlay.py" "$prior" >/dev/null || exit 1' EXIT
  pi
)
# Stable 4.8 includes the TLAS and tracker fixes. Scope the Intel guard to the Windows build.
windows_kit() (
  driver=drivers/vulkan/rendering_device_driver_vulkan.cpp
  base=a9feeeec25cf2318295ee3ff982d0f30fffa1cc4
  guarded=1c0b31c748adaaeb28000304ae200136f26ab64f
  hash_driver() { git hash-object --no-filters "$driver"; }
  restore_driver() {
    [[ $(hash_driver) == "$guarded" ]] || { echo "Windows driver changed during build, keeping edits" >&2; exit 1; }
    patch -s -R -p1 < "$HERE/windows.patch" || exit 1
    [[ $(hash_driver) == "$base" ]] || exit 1
  }
  prior_driver=$(hash_driver) || exit 1
  case "$prior_driver" in
    "$base")
      patch -s -f -p1 < "$HERE/windows.patch" || exit 1
      [[ $(hash_driver) == "$guarded" ]] || { echo "Windows Intel guard hash mismatch" >&2; exit 1; }
      trap restore_driver EXIT ;;
    "$guarded") ;; # The caller owns the existing guard.
    *) echo "Unexpected Windows Vulkan source. Review the Intel guard." >&2; exit 1 ;;
  esac
  windows
)
for P in $WANTED; do
  case $P in mac) mac;; windows) windows_kit;; pi) pi_kit;; *) apple $P;; esac
done
