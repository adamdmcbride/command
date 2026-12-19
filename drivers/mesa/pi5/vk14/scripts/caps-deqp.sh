#!/bin/bash
# M3: run every caps evidence list (deqp.sh) on kit $1 on the Pi, one list per lock slot (each
# under deqp.sh's 19-minute cap, resumed up to 3 times), then write the summary JSON caps.py reads.
#   caps-deqp.sh RUN [LIST...]   -> results/RUN/deqp-summary.json
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd); RUN=$1; shift
LISTS=${*:-"sgv sgvf sga sgaf sgb sgbf tsem descidx bda imgatom vmm vps dres mview f16 f64 i64 clock mdi drawcount dynr geom bc etc2 astc"}
mkdir -p "$here/../results/$RUN"; out="$here/../results/$RUN/deqp-summary.json"
# R-0684: dEQP draws nothing on screen, so its progress shows in a konsole in the live KDE session
# on the Pi's display (nothing if plasmashell is not
# running), started through the Pi session's launcher command-kde-run (no Mesa variables, nothing read
# from KDE's /proc, nothing written to /run/command-kde). The konsole's PID is recorded and only that PID is closed at the end.
log=claude-vk14/$RUN/caps-deqp.log
ssh pi5-command "mkdir -p ~/claude-vk14/$RUN; : > ~/$log; pgrep -x plasmashell >/dev/null || exit 0
  setsid command-kde-run konsole --hold -p tabtitle='Command OS: v3dv dEQP $RUN' -e tail -F ~/$log > /dev/null 2>&1 < /dev/null & echo \$! > ~/claude-vk14/$RUN/caps-konsole.pid" || true
say() { echo "$*"; ssh pi5-command "echo \"\$(date +%H:%M:%S) $*\" >> ~/$log" || true; }
say "caps evidence lists for kit $RUN: $LISTS"
for L in $LISTS; do
  say "$L: running (one GPU lock slot, 19-minute cap)"
  for t in 1 2 3; do
    "$here/deqp.sh" "$RUN" "$L" > /dev/null 2>&1
    "$here/deqp.sh" "$RUN" "$L" sum 2>/dev/null | grep -q "^DONE" && break
  done
  "$here/deqp.sh" "$RUN" "$L" sum > "$here/../results/$RUN/deqp-$L.sum" 2>&1
  say "$L: $(tr '\n' ' ' < "$here/../results/$RUN/deqp-$L.sum" | cut -c1-160)"
done
python3 -I - "$here/../results/$RUN" > "$out" <<'P'
import json, os, re, sys
d = sys.argv[1]; res = {}
for f in sorted(os.listdir(d)):
    m = re.match(r'deqp-(.+)\.sum$', f)
    if not m: continue
    txt = open(os.path.join(d, f)).read(); c = {}
    for n, st in re.findall(r'^\s*(\d+) ([A-Za-z]+)$', txt, re.M): c[st] = int(n)
    done = bool(re.search(r'^DONE (\d+) cases', txt, re.M))
    total = int(re.search(r'^DONE (\d+) cases', txt, re.M).group(1)) if done else None
    bad = sum(c.get(k, 0) for k in ('Fail', 'Crash', 'Timeout', 'InternalError', 'ResourceError'))
    ran = sum(c.values())
    res[m.group(1)] = {'counts': c, 'done': done, 'cases': total, 'clean': done and bad == 0 and c.get('Pass', 0) > 0 and 'crashes:' not in txt}
print(json.dumps(res, indent=1, sort_keys=True))
P
say "done: summary in results/$RUN/deqp-summary.json"
ssh pi5-command 'f=~/claude-vk14/'$RUN'/caps-konsole.pid; [ -s $f ] && kill $(cat $f) 2>/dev/null; rm -f $f' || true
echo "summary $out"
