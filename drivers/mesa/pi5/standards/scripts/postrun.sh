#!/bin/bash
# Mac side, AFTER the coordinator says the R-0687 full run is finished: stages the latest kit, builds the new probes on
# the Pi, and queues the standards lane's held GPU checks as user units (at most 2 on ~/claude-gpu.lock at a time).
# Nothing here runs during the full run. Usage: bash scripts/postrun.sh [kit-run-name, default f40 = b1220 + blitlayers, nvarray, fdfix, qtiler, esext10, bocache, esext11, mvms, pls]
set -eu
K=${1:-f48}; cd "$(dirname "$0")/.."
bash scripts/stage-kit.sh $K $K
bash scripts/stage-kit.sh f33 f33   # contrast kit for chain22 fdleak (b1220 without fdfix)
for p in esext4 esext5 esext6 esext7 esext8 esext9 esext10 esext11 esext12 esext13 esext14 esext15 esext16 esext17 planefmt fdleak bocache; do scp -q probes/$p.cpp pi5-command:claude-standards/src/; done
scp -q scripts/chain21.sh scripts/esext3-run.sh scripts/chain22.sh pi5-command:claude-standards/
ssh pi5-command "cd ~/claude-standards && for p in esext4 esext5 esext6 esext7 esext8 esext9 esext10 esext11 esext12 esext13 esext14 esext15 esext16 esext17 planefmt fdleak bocache; do g++ -O1 -std=c++17 -Wall -o bin/\$p src/\$p.cpp -I/usr/include/libdrm -lEGL -lGLESv2 -lgbm -ldrm > /tmp/cstd-build-\$p.log 2>&1 || { cat /tmp/cstd-build-\$p.log; exit 1; }; rm -f /tmp/cstd-build-\$p.log; done
  sed -i 's/kit-f29/kit-$K/g' chain21.sh
  for e in esext5 esext6 esext7 esext8 esext9 esext10 esext11 esext12 esext13 esext14 esext15 esext16 esext17; do grep -q \$e esext3-run.sh || sed -i \"s|^R1=\\\$(rs);|echo '=== \$e kit-$K'; withkit kit-$K \\\$P/bin/\$e; echo rc=\\\$?\\nR1=\\\$(rs);|\" esext3-run.sh; done
  for f in chain21 esext3 chain22; do : > runs/n1219/\$f.txt; done
  systemd-run --user --unit=claude-standards-esext3 --collect -p WorkingDirectory=\$HOME/claude-standards /bin/bash -c 'flock \$HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 600 ./esext3-run.sh > runs/n1219/esext3.txt 2>&1; grep -q ESEXT3_DONE runs/n1219/esext3.txt || echo ESEXT3_DONE >> runs/n1219/esext3.txt'
  systemd-run --user --unit=claude-standards-c21 --collect -p WorkingDirectory=\$HOME/claude-standards /bin/bash -c 'flock \$HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 ./chain21.sh > runs/n1219/chain21.txt 2>&1; grep -q CHAIN21_DONE runs/n1219/chain21.txt || echo CHAIN21_DONE >> runs/n1219/chain21.txt'
  systemd-run --user --unit=claude-standards-c22 --collect -p WorkingDirectory=\$HOME/claude-standards /bin/bash -c 'until grep -q ESEXT3_DONE runs/n1219/esext3.txt; do sleep 20; done; flock \$HOME/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 600 ./chain22.sh; grep -q CHAIN22_DONE runs/n1219/chain22.txt || echo CHAIN22_DONE >> runs/n1219/chain22.txt'"
echo "queued: esext3 job (esext3, srgbov, esext4, esext5-8 + final-series checks), chain21 on kit-$K, chain22 after esext3"
