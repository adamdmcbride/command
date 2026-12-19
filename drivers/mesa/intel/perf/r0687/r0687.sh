#!/bin/bash
# r0687.sh — R-0687, MacBook side, one command (run on the M3; needs no agent):
#   1. bundle.sh: stack the Intel lanes' FINAL_SERIES, build once on the M5, shim tests, stage the kit on the MacBook
#   2. start conf.sh there as user unit claude-intel-perf-conf (every conformance suite, unattended, resumable)
# It detaches at once; progress: r0687/logs/r0687-<stamp>.log here, ~/command-hardware-test/bundle/<stamp>/ there.
# Rerun with the same STAMP to resume (the unit is restarted only if it is not running).
set -u; R=$(cd "$(dirname "$0")" && pwd); STAMP=${1:-$(date -u +%Y%m%d-%H%M)}; mkdir -p "$R/logs"
if [ "${R0687_FG:-0}" != 1 ]; then
  R0687_FG=1 nohup /bin/bash "$0" "$STAMP" > "$R/logs/r0687-$STAMP.log" 2>&1 < /dev/null &
  echo "R0687_STARTED stamp=$STAMP pid=$! log=$R/logs/r0687-$STAMP.log"; exit 0; fi
MAC=(ssh -F "$HOME/.ssh/command_mbp.conf" command-mbp)
# Wait (up to WAIT_SERIES_H hours, default 24) until every FINAL_SERIES named in bundle.conf is committed on its
# branch; then bundle what exists (a still-missing series is recorded as MISSING_SERIES in the report).
REPO=$(git -C "$R" rev-parse --show-toplevel)
for w in $(seq 1 $(( ${WAIT_SERIES_H:-24} * 6 ))); do miss=0
  while read -r br path; do case "$br" in ''|\#*) continue ;; esac
    git -C "$REPO" cat-file -e "$br:$path" 2>/dev/null || { miss=$((miss+1)); [ $w = 1 ] && echo "waiting for $br:$path"; }; done < "$R/bundle.conf"
  [ $miss = 0 ] && break; sleep 600; done
echo "$(date -u +%FT%TZ) series missing at start of bundle: $miss"
echo "$(date -u +%FT%TZ) bundle $STAMP"
if ! "${MAC[@]}" "grep -q '^BUNDLE_OK' ~/command-hardware-test/bundle/$STAMP/REPORT.txt" 2>/dev/null; then
  /bin/bash "$R/bundle.sh" "$STAMP"; fi
"${MAC[@]}" "grep -q '^BUNDLE_OK' ~/command-hardware-test/bundle/$STAMP/REPORT.txt" || { echo "R0687_STOP bundle failed: $R/logs/REPORT-$STAMP.txt"; exit 1; }
D=command-hardware-test/bundle/$STAMP
tar -C "$R" -cf - conf.sh gpu.sh conf-glcts.sh qpa-rest.py gl-jobs.py piglit-step.sh -C "$R/../scripts" desk-env.sh \
  | "${MAC[@]}" "mkdir -p ~/$D/r0687 && tar -C ~/$D/r0687 -xf -"
"${MAC[@]}" "export XDG_RUNTIME_DIR=/run/user/\$(id -u); systemctl --user is-active -q claude-intel-perf-conf || \
  systemd-run --user --unit=claude-intel-perf-conf --collect -p WorkingDirectory=\$HOME/$D /usr/bin/bash \$HOME/$D/r0687/conf.sh \$HOME/$D"
echo "$(date -u +%FT%TZ) R0687_CONF_STARTED unit=claude-intel-perf-conf summary=~/$D/CONFORMANCE.txt"
