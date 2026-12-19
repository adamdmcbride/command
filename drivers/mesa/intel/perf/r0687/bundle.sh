#!/bin/bash
# bundle.sh [STAMP] — R-0687 step 1, run on the M3 (no agent needed). Stacks the Intel lanes' committed
# FINAL_SERIES on their common base, builds once on the M5 (build-lock, /mnt/command-os), runs the shim tests,
# and stages one kit on the MacBook under ~/command-hardware-test/bundle/<STAMP>/ (never /opt).
#
# FINAL_SERIES format (one statement per line, # comments):
#   base <mesa commit>                       required; every series must name the same base
#   patch <path>                             applied in order; a path starting components/ is from the repo root,
#                                            any other path is relative to the FINAL_SERIES file's directory
#   optional <path> needs <mac-file>:<ERE>   applied only if <mac-file> on the MacBook matches <ERE>
#                                            (e.g. the VK lane's v49 only when its Iris RT probes passed)
#   test <shell command>                     shim test, run in the M5 guest after the build ($SRC $KIT $BLD set)
#   <path>.patch                             bare path = patch <path>
# Conflicts are recorded in REPORT.txt (CONFLICT lines) and that patch is left out, never fixed by hand.
# Verdict: last line of REPORT.txt is BUNDLE_OK <stamp> or BUNDLE_FAIL <why>.
set -uo pipefail
R=$(cd "$(dirname "$0")" && pwd); REPO=$(git -C "$R" rev-parse --show-toplevel)
STAMP=${1:-$(date -u +%Y%m%d-%H%M)}
MH=$HOME/Developer/command-build/command-os/work/claude-intel-perf/bundle/$STAMP   # M5 host path
MG=/mnt/command-os/work/claude-intel-perf/bundle/$STAMP                                   # same dir in the guest
L=$HOME/Developer/Command-OS-worktrees/intel-perf/components/intel/mesa/perf/r0687/logs; mkdir -p "$L"
LOCAL=$(mktemp -d "${TMPDIR:-/tmp}/r0687-bundle.XXXXXX"); trap 'rm -rf "$LOCAL"' EXIT
rep() { echo "$*" | tee -a "$LOCAL/REPORT.txt"; }
MAC=(ssh -F "$HOME/.ssh/command_mbp.conf" command-mbp)
rep "BUNDLE $STAMP repo=$(git -C "$REPO" rev-parse --short HEAD) $(date -u +%FT%TZ)"
mkdir -p "$LOCAL/patches"; : > "$LOCAL/series.txt"; : > "$LOCAL/tests.txt"; base=; i=0
while read -r br path; do
  case "$br" in ''|\#*) continue ;; esac
  if ! git -C "$REPO" show "$br:$path" > "$LOCAL/fs" 2>/dev/null; then rep "MISSING_SERIES $br:$path"; continue; fi
  rep "SERIES $br:$path $(git -C "$REPO" rev-parse --short "$br")"
  sdir=$(dirname "$path")
  addp() { local q=$1; case "$q" in components/*) ;; *) q=$(python3 -c "import os,sys;print(os.path.normpath(os.path.join(sys.argv[1],sys.argv[2])))" "$sdir" "$q") ;; esac
    i=$((i+1)); n=$(printf %03d $i)-$(basename "$q")
    if git -C "$REPO" show "$br:$q" > "$LOCAL/patches/$n" 2>/dev/null; then echo "$n $br:$q $(shasum -a 256 < "$LOCAL/patches/$n" | cut -c1-16)" >> "$LOCAL/series.txt"
    else rep "MISSING_PATCH $br:$q"; fi; }
  while read -r a b c d; do
    case "$a" in ''|\#*) continue ;; esac
    case "$a" in
      base) if [ -z "$base" ]; then base=$b; elif [ "$base" != "$b" ]; then rep "BASE_CONFLICT $br says $b, earlier $base"; fi ;;
      test) ;;   # collected below with the whole line
      optional) cond=${d:-}; f=${cond%%:*}; re=${cond#*:}
        if [ "$c" = needs ] && "${MAC[@]}" "grep -Eq $(printf %q "$re") $(printf %q "$f")" 2>/dev/null; then rep "OPTIONAL_IN $b ($cond)"; addp "$b"
        else rep "OPTIONAL_OUT $b ($cond not met)"; fi ;;
      patch) addp "$b" ;;
      *.patch) addp "$a" ;;
      *) rep "UNKNOWN_LINE $br:$path: $a $b" ;;
    esac
  done < "$LOCAL/fs"
  sed -n 's/^test //p' "$LOCAL/fs" | while IFS= read -r t; do echo "$br|$t" >> "$LOCAL/tests.txt"; done
done < "${BUNDLE_CONF:-$R/bundle.conf}"
[ -n "$base" ] || { rep "BUNDLE_FAIL no base named by any FINAL_SERIES"; cp "$LOCAL/REPORT.txt" "$L/REPORT-$STAMP.txt"; exit 1; }
echo "$base" > "$LOCAL/base.txt"; rep "BASE $base PATCHES $(wc -l < "$LOCAL/series.txt") TESTS $(wc -l < "$LOCAL/tests.txt")"
[ "${DRYRUN:-0}" = 1 ] && { rep "DRYRUN stop before the M5"; cat "$LOCAL/series.txt" "$LOCAL/tests.txt"; exit 0; }
cp "$R/expected-dups.txt" "$LOCAL/expected-dups.txt" 2>/dev/null
# hand over to the M5 (host dir is the guest's /mnt/command-os/work/...)
ssh m5 "mkdir -p $(printf %q "$MH")" && tar -C "$LOCAL" -cf - . | ssh m5 "tar -C $(printf %q "$MH") -xf -" || { rep "BUNDLE_FAIL copy to M5"; exit 1; }
scp -q "$R/bundle-guest.sh" "m5:$MH/bundle-guest.sh"
# build under the shared build lock (owner = this ssh session's shell, which stays alive for the build)
ssh m5 "cd $(printf %q "$MH") && L=\$HOME/Developer/command-build/build-lock.sh; \$L take claude-intelperf-bundle >/dev/null || exit 9; \
  ~/Developer/command-build/command-os/builder/guest bash $MG/bundle-guest.sh $MG > build.log 2>&1; rc=\$?; \$L release claude-intelperf-bundle >/dev/null; exit \$rc"
brc=$?
ssh m5 "cat $(printf %q "$MH")/REPORT-guest.txt 2>/dev/null" >> "$LOCAL/REPORT.txt"
if [ $brc != 0 ] || ! ssh m5 "test -f $(printf %q "$MH")/kit/SHA256SUMS"; then rep "BUNDLE_FAIL build rc=$brc (see $MH/build.log)"; cp "$LOCAL/REPORT.txt" "$L/REPORT-$STAMP.txt"; exit 1; fi
# a partial kit must not start conformance: every driver build has to succeed
if grep -q '^BUILD_FAIL\|^GUEST_PARTIAL' "$LOCAL/REPORT.txt"; then rep "BUNDLE_FAIL a driver build failed: $(grep -o '^BUILD_FAIL [a-z]*' "$LOCAL/REPORT.txt" | tr '\n' ' ')(see $MH)"; cp "$LOCAL/REPORT.txt" "$L/REPORT-$STAMP.txt"; exit 1; fi
# stage on the MacBook: >=3 GB must stay free after the copy
need=$(ssh m5 "du -sk $(printf %q "$MH")/kit | cut -f1"); free=$("${MAC[@]}" "df -k --output=avail / | tail -1")
if [ $((free - need)) -lt $((3*1024*1024)) ]; then rep "BUNDLE_FAIL MacBook disk: ${free} KB free, kit ${need} KB, would leave < 3 GB"; cp "$LOCAL/REPORT.txt" "$L/REPORT-$STAMP.txt"; exit 1; fi
D=command-hardware-test/bundle/$STAMP
ssh m5 "tar -C $(printf %q "$MH") -cf - kit series.txt base.txt" | "${MAC[@]}" "mkdir -p ~/$D && tar -C ~/$D -xf - && cd ~/$D/kit && sha256sum -c --quiet SHA256SUMS && case $STAMP in test*) ;; *) ln -sfn $STAMP ~/command-hardware-test/bundle/current ;; esac" \
  || { rep "BUNDLE_FAIL staging on the MacBook (checksum or copy)"; cp "$LOCAL/REPORT.txt" "$L/REPORT-$STAMP.txt"; exit 1; }
rep "STAGED ~/$D/kit ($((need/1024)) MB) and ~/command-hardware-test/bundle/current"
# shim tests that need x86 tools (vkdump) cannot run in the arm64 guest: rerun the guest's SHIM_FAILs on the MacBook
# (CPU only: the noop DRM shim stands in for the GPU) with SHIM/LIB/KIT defined
grep '^SHIM_FAIL ' "$LOCAL/REPORT.txt" | sed 's/^SHIM_FAIL \([^:]*\): //' | while IFS= read -r t; do
  if "${MAC[@]}" "cd ~/$D && SHIM=\$HOME/claude-intel-vk/shim/libintel_noop_drm_shim.so LIB=\$PWD/kit/vk/libvulkan_intel_hasvk.so KIT=\$PWD/kit \
       PATH=\$HOME/claude-intel-vk/bin:\$PATH LD_LIBRARY_PATH=\$HOME/claude-intel-vk/lib timeout 120 bash -c $(printf %q "$t")" < /dev/null >/dev/null 2>&1
  then rep "SHIM_OK_MAC $t"; else rep "SHIM_FAIL_MAC $t"; fi; done
grep -q '^CONFLICT\|^SHIM_FAIL_MAC' "$LOCAL/REPORT.txt" && rep "NOTE conflicts or shim failures above: the kit holds only the patches that applied"
rep "BUNDLE_OK $STAMP"
cp "$LOCAL/REPORT.txt" "$L/REPORT-$STAMP.txt"; "${MAC[@]}" "cat > ~/$D/REPORT.txt" < "$LOCAL/REPORT.txt"
