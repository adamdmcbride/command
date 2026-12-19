#!/bin/bash
# Run one measurement with the owner-approved profiling settings (coordinator, 2026-12-19):
# kernel.perf_event_paranoid 2->1 and dev.i915.perf_stream_paranoid 1->0, restored straight afterwards
# (trap on EXIT/INT/TERM), with a read-back check. The only sudo commands used are the two sysctl lines below.
# Log of before/set/restore times: ~/claude-intel-perf/runs/prof-sysctl.log.  usage: prof-sysctl.sh <cmd...>
set -u
L=$HOME/claude-intel-perf/runs/prof-sysctl.log; mkdir -p "$(dirname "$L")"
b1=$(cat /proc/sys/kernel/perf_event_paranoid); b2=$(cat /proc/sys/dev/i915/perf_stream_paranoid)
ts() { date -u +%FT%TZ; }
echo "$(ts) BEFORE perf_event_paranoid=$b1 perf_stream_paranoid=$b2 cmd=$*" >> "$L"
if [ "$b1" != 2 ] || [ "$b2" != 1 ]; then echo "$(ts) REFUSE unexpected before-values" >> "$L"; echo "PROF_SYSCTL_REFUSE before=$b1/$b2"; exit 3; fi
restored=0
restore() { [ $restored = 1 ] && return; restored=1
  sudo -n sysctl -w kernel.perf_event_paranoid=2 dev.i915.perf_stream_paranoid=1 > /dev/null
  r1=$(cat /proc/sys/kernel/perf_event_paranoid); r2=$(cat /proc/sys/dev/i915/perf_stream_paranoid)
  if [ "$r1" = 2 ] && [ "$r2" = 1 ]; then echo "$(ts) RESTORED perf_event_paranoid=$r1 perf_stream_paranoid=$r2" >> "$L"
  else echo "$(ts) RESTORE_CHECK_FAILED perf_event_paranoid=$r1 perf_stream_paranoid=$r2" >> "$L"; echo "PROF_SYSCTL_RESTORE_FAILED $r1/$r2" >&2; fi; }
trap restore EXIT; trap 'restore; exit 130' INT; trap 'restore; exit 143' TERM
sudo -n sysctl -w kernel.perf_event_paranoid=1 dev.i915.perf_stream_paranoid=0 > /dev/null || { echo "$(ts) SET_FAILED" >> "$L"; exit 4; }
echo "$(ts) SET perf_event_paranoid=$(cat /proc/sys/kernel/perf_event_paranoid) perf_stream_paranoid=$(cat /proc/sys/dev/i915/perf_stream_paranoid)" >> "$L"
"$@"; rc=$?
restore; exit $rc
