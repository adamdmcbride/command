#!/bin/bash
# R-0687, the one command (run on the M3, which only stages and copies; it builds nothing):
#   nohup caffeinate -i bundle-all.sh > ~/Developer/Command-OS-bundle/last.log 2>&1 &
# 1. stage.py: every lane's committed FINAL_SERIES (branches claude/pi5-<lane>), SKIP rules, manifest with commits/shas
# 2. M5: bundle-m5.sh (build lock, free-memory check): Pi5-next + all patches in order, GL+Vulkan+prefix, shim tests, rusticl
# 3. Pi: prefix + OpenCL kit to ~/claude-perf/full/RUN/in, scripts to ~/claude-perf/full/bin, start.sh starts the unit
# Never waits for agents. Each step's verdict line goes to the log; the run starts if the prefix was built.
set -u
H=$(cd "$(dirname "$0")" && pwd); REPO=$(git -C "$H" rev-parse --show-toplevel)
RUN=${RUN:-b$(date +%m%d-%H%M)}; ST=$HOME/Developer/Command-OS-bundle/$RUN; mkdir -p "$ST"
M5W=Developer/command-build/command-os/work/claude-perf/bundle
log(){ echo "$(date +%FT%T) $*"; }
log "RUN $RUN staging in $ST"
python3 -I "$H/stage.py" "$REPO" "$ST" "$H/SKIP" || { log "STAGE failed"; exit 1; }
git -C "$REPO" show "$(git -C "$REPO" rev-parse claude/pi5-perf):components/mesa/pi5/combined/next/Pi5-next.patch" > "$ST/Pi5-next.patch"
echo "d9fc6f7ad0c43cb7" | grep -q "^$(shasum -a 256 "$ST/Pi5-next.patch" | cut -c1-16)$" || { log "Pi5-next.patch sha differs"; exit 1; }
{ echo "R-0687 bundle $RUN  staged $(date -u +%FT%TZ) on the M3"; echo "base Mesa 5040b58efe5f8b3894ef58aafa6b9ea67698f25f + Pi5-next.patch sha256 $(shasum -a 256 "$ST/Pi5-next.patch" | cut -c1-64)"
  echo "lane	branch commit	FINAL_SERIES"; grep '^LANE' "$ST/staged.tsv" | cut -f2-; echo; echo "entries (lane, file, path, decision)"; grep -v '^LANE' "$ST/staged.tsv"; } > "$ST/MANIFEST.txt"
log "$(head -1 "$ST/MANIFEST.txt"): $(grep -c . "$ST/order.tsv") patches staged"
# --- M5
ssh m5 "mkdir -p $M5W/$RUN.in/patches" && scp -q "$ST"/patches/* "m5:$M5W/$RUN.in/patches/" && scp -q "$ST/order.tsv" "$ST/Pi5-next.patch" "$ST/MANIFEST.txt" "m5:$M5W/$RUN.in/" \
  && scp -q "$H"/m5/*.sh "m5:$M5W/" || { log "copy to M5 failed"; exit 1; }
ssh m5 "chmod +x $M5W/*.sh; nohup $M5W/bundle-m5.sh $RUN > $M5W/$RUN.host.log 2>&1 < /dev/null & echo started"
until ssh m5 "grep -q '^VERDICT' $M5W/$RUN.host.log" 2>/dev/null; do sleep 120; done
V=$(ssh m5 "grep '^VERDICT' $M5W/$RUN.host.log | tail -1"); log "M5 $V"
mkdir -p "$ST/m5"; scp -q "m5:$M5W/$RUN.host.log" "m5:$M5W/$RUN/bundle.tsv" "m5:$M5W/$RUN/tests" "m5:$M5W/$RUN/combined.sha" "$ST/m5/" 2>/dev/null
echo "$V" >> "$ST/MANIFEST.txt"; cat "$ST/m5/bundle.tsv" >> "$ST/MANIFEST.txt" 2>/dev/null
echo "$V" | grep -q 'prefix=yes' || { log "no prefix built: run not started"; exit 2; }
# --- Pi
P=claude-perf/full; ssh pi5-command "mkdir -p ~/$P/$RUN/in/manifest ~/$P/bin" || exit 3
scp -q -3 "m5:$M5W/$RUN/prefix.tar.zst" "pi5-command:$P/$RUN/in/" || { log "prefix copy failed"; exit 3; }
scp -q -3 "m5:$M5W/$RUN/kit-cl.tar.zst" "pi5-command:$P/$RUN/in/" 2>/dev/null || log "no OpenCL kit (rusticl build failed or skipped): CL suites will find no ICD"
scp -q "$ST/MANIFEST.txt" "$ST/staged.tsv" "$ST/order.tsv" "pi5-command:$P/$RUN/in/manifest/"; scp -q "$ST"/m5/* "pi5-command:$P/$RUN/in/manifest/" 2>/dev/null
scp -q "$H"/pi/* "pi5-command:$P/bin/" && ssh pi5-command "chmod +x ~/$P/bin/*.sh ~/$P/bin/*.py" || exit 3
if [ "${START_PI:-1}" = 0 ]; then log "STAGED on the Pi, run NOT started (START_PI=0). Start later: ssh pi5-command ~/$P/bin/start.sh $RUN"; exit 0; fi
ssh pi5-command "~/$P/bin/start.sh $RUN" | tee "$ST/pi-start.txt"
log "DONE: $(tail -1 "$ST/pi-start.txt")"
