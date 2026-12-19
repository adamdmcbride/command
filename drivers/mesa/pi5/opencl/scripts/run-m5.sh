#!/bin/bash
# M5 host: waits for guest memory, takes the shared Mesa build slot as gl27-claude-opencl, runs a
# guest script of this lane (default build.sh), releases the slot. Env passes through: STEP B JOBS TARGETS KIT.
#   run-m5.sh [script.sh]     -> one VERDICT line
set -u
H=$HOME/Developer/command-build; SCRIPT=${1:-build.sh}
until [ "$(cd $H/command-os && builder/guest awk '/MemAvailable/{print int($2/1048576)}' /proc/meminfo)" -ge "${MINFREE:-5}" ]; do sleep 60; done
"$H/build-lock.sh" take gl27-claude-opencl
trap '"$H/build-lock.sh" release gl27-claude-opencl' EXIT
cd "$H/command-os"
builder/guest timeout ${TMO:-5400} env S="${S:-/mnt/command-os/work/claude-opencl/src/mesa-cl}" NDEBUG="${NDEBUG:-true}" STEP="${STEP:-all}" B="${B:-build}" JOBS="${JOBS:-8}" TARGETS="${TARGETS:-src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0}" KIT="${KIT:-kit}" MESON_EXTRA="${MESON_EXTRA:-}" bash /mnt/command-os/work/claude-opencl/$SCRIPT
echo "VERDICT rc=$?"
