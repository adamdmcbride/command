#!/bin/bash
# after-conf.sh: wait for the R-0687 conformance unit to run and finish, then run the queued GPU jobs in order.
# Jobs: pgofix A/B, then glvar-chain (Crocus -O3 CTS + CPU A/B, Crocus PGO training). Polls every 10 min outside any lock; gives up after 7 days.
cd ~/claude-intel-perf; export XDG_RUNTIME_DIR=/run/user/$(id -u)
U=claude-intel-perf-conf; t0=$(date +%s)
while :; do
  # finished = the conformance summary of the current bundle ends with DONE or a STOP line, and the unit is gone
  S=~/command-hardware-test/bundle/current/CONFORMANCE.txt
  if ! systemctl --user is-active -q $U && tail -1 "$S" 2>/dev/null | grep -q '^DONE R-0687\|^STOP '; then sleep 1800  # a resumed run appends lines again
    systemctl --user is-active -q $U || ! tail -1 "$S" | grep -q '^DONE R-0687\|^STOP ' || break; fi
  [ $(( $(date +%s) - t0 )) -gt $((7*86400)) ] && { echo "AFTER_CONF_TIMEOUT $(date -Is)"; exit 1; }
  sleep 600
done
echo "conf finished $(date -Is); starting queued jobs"
bash scripts/pgofix.sh runs/pgofix > runs/pgofix.verdict 2>&1
sleep 60
bash scripts/glvar-chain.sh > runs/glvar.verdict 2>&1
echo "AFTER_CONF_DONE $(date -Is)"
