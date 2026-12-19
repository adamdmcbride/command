#!/bin/bash
# R-0687 M5 host: one bundle build. Inputs already copied to work/claude-perf/bundle/RUN.in/ (order.tsv, patches/,
# Pi5-next.patch) by bundle-all.sh on the M3. Takes the perf build slot (gl27-claude-perf) after a free-memory check:
#  1. combine.sh in the guest: clean 5040b58efe + Pi5-next (strict), every lane patch in order (APPLIED / ALREADY_IN /
#     REFUSED recorded, never hand-fixed), GL + Vulkan build, kit, full PREFIX install, the lane shim tests (tests.sh).
#  2. rusticl (OpenCL) from the same patched tree with the standards lane's LLVM/Rust sysroot, packed as kit-cl.
# Ends with one line: VERDICT build=<rc> rusticl=<rc> applied=.. refused=.. tests=..   bundle-m5.sh RUN
set -u
RUN=${1:?}; B=$HOME/Developer/command-build; W=$B/command-os/work; R=$W/claude-perf/bundle; G=/mnt/command-os/work/claude-perf/bundle
test -d "$R/$RUN.in" || { echo "VERDICT build=no-inputs"; exit 2; }
mem(){ cd "$B/command-os" && builder/guest awk '/MemAvailable/{print int($2/1048576)}' /proc/meminfo; }
until [ "$(mem)" -ge "${MINFREE:-6}" ]; do echo "waiting for guest memory: $(mem) GB free"; sleep 120; done
"$B/build-lock.sh" take gl27-claude-perf
trap '"$B/build-lock.sh" release gl27-claude-perf' EXIT
cd "$B/command-os"
# M5 guest root disk is full (coordinator 2026-12-19): everything goes to /mnt/command-os, TMPDIR and caches included
T=$G/tmp-$RUN; mkdir -p "$R/tmp-$RUN"; TE="TMPDIR=$T XDG_CACHE_HOME=$T/cache PIP_CACHE_DIR=$T/pip CCACHE_DIR=$T/ccache CCACHE_DISABLE=1"
gdf(){ echo "DF $1 $(builder/guest df -h / /mnt/command-os | awk 'NR>1{printf "%s avail=%s use=%s; ", $6, $4, $5}')"; }
gdf before
cp "$R/$RUN.in/Pi5-next.patch" "$R/Pi5-next.patch"
builder/guest timeout 4800 env $TE RUN="$RUN" FROMPATCH=1 PATCHFILE=Pi5-next.patch ORDER=1 KIT=1 PREFIX=1 SRCOUT=1 bash $G/combine.sh
brc=$?; echo "BUILD rc=$brc"
crc=skipped
if [ -d "$R/$RUN/src" ]; then   # also after a failing shim test: the build itself finished
  # rusticl needs the crates the standards lane fetched once (meson wraps); copied, never changed there
  cp -Rn "$W/claude-standards/src/mesa-main/subprojects/." "$R/$RUN/src/subprojects/" 2>/dev/null || :
  builder/guest timeout 5400 env $TE S=$G/$RUN/src B=$G/$RUN/build-cl JOBS=6 bash $G/build-cl.sh > "$R/$RUN/rusticl.log" 2>&1; crc=$?
  [ $crc = 0 ] && { builder/guest timeout 600 env $TE B=$G/$RUN/build-cl OUTK=$G/$RUN/kit-cl.tar.zst bash $G/make-cl-kit.sh >> "$R/$RUN/rusticl.log" 2>&1; crc=$?; }
  tail -5 "$R/$RUN/rusticl.log"
  rm -rf "$R/$RUN/src"   # the tree was only an input; the patch and libraries stay
fi
rm -rf "$R/tmp-$RUN"; gdf after
ap=$(grep -c $'\tAPPLIED' "$R/$RUN/bundle.tsv" 2>/dev/null); ai=$(grep -c $'\tALREADY_IN' "$R/$RUN/bundle.tsv" 2>/dev/null); rf=$(grep -c $'\tREFUSED' "$R/$RUN/bundle.tsv" 2>/dev/null)
tf=$(grep -c ' FAIL ' "$R/$RUN/tests" 2>/dev/null); tp=$(grep -c ' PASS ' "$R/$RUN/tests" 2>/dev/null)
echo "VERDICT build=$brc rusticl=$crc applied=${ap:-0} already_in=${ai:-0} refused=${rf:-0} tests_pass=${tp:-0} tests_fail=${tf:-0} prefix=$(test -s "$R/$RUN/prefix.tar.zst" && echo yes || echo no)"
