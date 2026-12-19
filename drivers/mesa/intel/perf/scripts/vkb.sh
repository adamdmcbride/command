#!/bin/bash
# HasVK build bisect for the CF descriptor / vertex-attribute regressions: every installed Codex build,
# 3 rounds, order rotated each round. usage: vkb.sh <outdir>
cd ~/claude-intel-perf; R=$1; mkdir -p "$R"; I=$HOME/.local/share/command-os/iris
B=(mesa27-7fb148e3 mesa27-7fb148e3-g mesa27-7fb148e3-h mesa27-7fb148e3-k mesa27-7fb148e3-native-b mesa27-7fb148e3-native-d
   mesa27-7fb148e3-native-e mesa27-7fb148e3-native-j mesa27-7fb148e3-native-m mesa27-7fb148e3-native-n mesa27-7fb148e3-native-v
   mesa27-7fb148e3-native-cf mesa27-7fb148e3-native-cm-vec3 mesa27-7fb148e3-native-gpl-vec3)
export VKO_TESTS=${VKO_TESTS:-"0 19 21 26 44 48 72 97 105 54"} VKO_DUR=${VKO_DUR:-1}
for r in 1 2 3; do n=${#B[@]}
  for k in $(seq 0 $((n-1))); do b=${B[$(( (k + (r-1)*5) % n ))]}
    [ -f $R/r$r-$b/ovh-vkoverhead.out ] && grep -q "^RC 0" $R/r$r-$b/ovh-vkoverhead.out && continue
    COOL_MC=70000 LOCK_MAX_MC=75000 bash scripts/bench.sh $R/r$r-$b $I/$b ovh > $R/r$r-$b.log 2>&1
  done; done
python3 - "$R" <<'PY'
import sys,glob,os,statistics as st,collections
R=sys.argv[1]; d=collections.defaultdict(lambda: collections.defaultdict(list)); names={}
for f in glob.glob(f'{R}/r*-*/ovh-vkoverhead.out'):
    b=os.path.basename(os.path.dirname(f)).split('-',1)[1]
    for l in open(f):
        p=l.split()
        if len(p)==3 and p[0].isdigit() and p[2].isdigit(): d[b][p[0]].append(int(p[2])); names[p[0]]=p[1]
ts=sorted(names,key=int); print('build '+' '.join(names[t] for t in ts))
for b in sorted(d): print(b.replace('mesa27-7fb148e3','m27')+' '+' '.join(f"{int(st.median(d[b][t]))}[{min(d[b][t])}-{max(d[b][t])}]" if d[b][t] else '-' for t in ts))
PY
echo VKB_DONE
