#!/bin/bash
# Pi, inside a locked GPU job: guard.sh <name> <cmd...>. Refuses if queue/STOP exists or plasmashell is not
# running (the owner's desktop); counts V3D "Resetting GPU for hang" before and after the command; on a new
# reset writes logs/SUSPECT-<name>, creates queue/STOP (all later guarded jobs refuse) and exits 98.
K=$HOME/claude-khronos; N=$1; shift
resets() { journalctl -k -b -o cat --no-pager 2>/dev/null | grep -c "Resetting GPU for hang"; }
[ -z "${GUARD_NO_STOP:-}" ] && [ -e $K/queue/STOP ] && { echo "GUARD $N refused: queue/STOP ($(cat $K/queue/STOP))"; exit 99; }
pgrep -x plasmashell > /dev/null || { echo "GUARD $N refused: plasmashell not running"; exit 97; }
r0=$(resets); t0=$(date +%T); "$@"; rc=$?; sleep 2; r1=$(resets)
if [ "$r1" -gt "$r0" ]; then
  # GUARD_NO_STOP=1 (scripts/suite.sh, unattended final run): mark only this part suspected, the run goes on.
  if [ -n "${GUARD_NO_STOP:-}" ]; then echo "$t0-$(date +%T) $N resets $r0->$r1 rc=$rc" > $K/logs/SUSPECT-$N
  else echo "$t0-$(date +%T) $N resets $r0->$r1 rc=$rc" | tee $K/logs/SUSPECT-$N > $K/queue/STOP; fi
  echo "GUARD $N V3D RESET during run ($r0->$r1): stopped"; exit 98; fi
echo "GUARD $N ok resets=$r1 $t0-$(date +%T) rc=$rc"; exit $rc
