#!/bin/bash
# cts.sh VDIR NAME CASEFILE|- [deqp args...]   (on command-mbp, inside gpurun.sh)
# Read-only use of the shared CTS build: a private copy of cts.tar.zst is unpacked in
# ~/claude-intel-vk/cts, run with the shared CTS glibc (~/command-hardware-test/cts/lib) and the
# private HasVK of VDIR through its own ICD file. All output stays under ~/claude-intel-vk.
# A crash ends one deqp process: the crashed case is recorded in VDIR/cts-NAME.crashed and the
# run resumes after it (up to 50 restarts). Per-part logs: VDIR/cts-NAME.N.qpa.
# CTS_DEBUG="INTEL_DEBUG=vs,..." passes debug variables (shader cache off); CTS_GDB=1 runs the
# single-case form (CASEFILE -) under gdb -batch and prints the backtrace.
# CTS_CASE_TIMEOUT=S kills deqp (our own child PID) when one case runs longer than S seconds; the
# case is recorded as "timeout" in VDIR/cts-NAME.crashed and the run resumes after it.
# CTS_RESUME=1 continues an earlier run of NAME (its .rest and part numbers) instead of restarting,
# so a long list can span several gpurun lock holds.
set -u
v=$HOME/claude-intel-vk/$1; n=$2; cf=$3; shift 3
case $cf in -|/*) ;; *) cf=$HOME/claude-intel-vk/$cf ;; esac
[ "$cf" = - ] || [ -r "$cf" ] || { echo "CTS_NO_CASELIST $cf"; exit 2; }
cd "$HOME/claude-intel-vk/cts"
cat > "$v/icd.json" <<J
{ "file_format_version": "1.0.1", "ICD": { "library_path": "$v/libvulkan_intel_hasvk.so", "api_version": "1.4.371" } }
J
L=$HOME/command-hardware-test/cts/lib
dbg=${CTS_DEBUG:-}; [ -n "$dbg" ] && dbg="$dbg MESA_SHADER_CACHE_DISABLE=1"
gdbw=; [ "${CTS_GDB:-0}" = 1 ] && gdbw="gdb -batch -ex run -ex bt -ex quit --args"
deqp() {
   env $dbg VK_DRIVER_FILES="$v/icd.json" VK_ICD_FILENAMES="$v/icd.json" \
       XDG_CACHE_HOME="$HOME/claude-intel-vk/cache" MESA_SHADER_CACHE_DIR="$HOME/claude-intel-vk/cache" \
       $gdbw "$L/ld-linux-x86-64.so.2" --library-path "$L:$HOME/claude-intel-vk/lib:/opt/command-os/graphics/lib:/usr/lib" \
       ./bin/.deqp-vk-wrapped --deqp-archive-dir="$PWD/archive-dir" --deqp-log-images=disable \
       --deqp-log-shader-sources=disable "$@"
}
if [ "$cf" = - ]; then deqp --deqp-log-filename="$v/cts-$n.qpa" "$@"; exit $?; fi
rest=$v/cts-$n.rest; first=0
if [ "${CTS_RESUME:-0}" = 1 ] && [ -e "$rest" ]; then
   while [ -e "$v/cts-$n.$first.qpa" ]; do first=$((first + 1)); done
else
   awk 'NF && !seen[$0]++' "$cf" > "$rest"; : > "$v/cts-$n.crashed"   # dEQP aborts (and then hangs) on a duplicate case
fi
tmo=${CTS_CASE_TIMEOUT:-0}
pid=; q=
# Drop the cases that finished in the current part from .rest (for CTS_RESUME).
prune_done() {
   [ -n "$q" ] && [ -e "$q" ] || return 0
   awk '/^#beginTestCaseResult/{c=$2} /^#endTestCaseResult/{if(c!="")print c; c=""}' "$q" > "$rest.done"
   grep -vxFf "$rest.done" "$rest" > "$rest.new" || true
   mv "$rest.new" "$rest"; rm -f "$rest.done"
}
# gpurun's timeout signals only this script: take our background deqp down with it
trap '[ -n "$pid" ] && kill -9 $pid 2>/dev/null; prune_done; exit 143' TERM INT
for part in $(seq $first $((first + 400))); do
   [ -s "$rest" ] || break
   q="$v/cts-$n.$part.qpa"
   if [ "$tmo" -gt 0 ]; then
      deqp --deqp-log-filename="$q" --deqp-caselist-file="$rest" "$@" &
      pid=$!; lastn=-1; since=$(date +%s)
      while kill -0 $pid 2>/dev/null; do
         sleep 5
         cur=$(grep -c '^#beginTestCaseResult\|^#endTestCaseResult' "$q" 2>/dev/null); cur=${cur:-0}
         if [ "$cur" != "$lastn" ]; then lastn=$cur; since=$(date +%s)
         elif [ $(( $(date +%s) - since )) -gt "$tmo" ]; then
            echo "CTS_CASE_TIMEOUT $(grep -o '#beginTestCaseResult [^ ]*' "$q" | tail -1)" >&2
            kill -9 $pid 2>/dev/null; break
         fi
      done
      wait $pid; rc=$?
   else
      deqp --deqp-log-filename="$q" --deqp-caselist-file="$rest" "$@"
      rc=$?
   fi
   [ $rc -eq 0 ] && break
   # dEQP ends the run after a DeviceLost or ResourceError result; resume after that case too
   lost=$(grep -c 'StatusCode="DeviceLost"\|StatusCode="ResourceError"' "$v/cts-$n.$part.qpa")
   [ $rc -ge 128 ] || [ "$lost" -gt 0 ] || break
   # cases begun in this part; the last one without a result crashed
   started=$(grep -o '#beginTestCaseResult [^ ]*' "$v/cts-$n.$part.qpa" | cut -d' ' -f2)
   last=$(printf '%s\n' "$started" | tail -1)
   [ -n "$last" ] || break
   if [ "$rc" -eq 137 ] && [ "$tmo" -gt 0 ]; then echo "$last timeout" >> "$v/cts-$n.crashed"
   else echo "$last rc=$rc" >> "$v/cts-$n.crashed"; fi
   printf '%s\n' "$started" | grep -vxFf - "$rest" > "$rest.new" || true
   mv "$rest.new" "$rest"
done
