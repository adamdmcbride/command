#!/bin/bash
# Does the fixed PGO recipe (pgo-cc: no -fprofile-use without a profile, hot-bb-count-fraction=1e6) win
# everywhere? CF vs CF without PGO vs pgofix, same source, all vkoverhead tests, 4 rounds rotated.
# usage: pgofix.sh <outdir>   (run after the R-0687 conformance run; takes run.lock per pass via campaign.sh)
cd ~/claude-intel-perf; R=$1; mkdir -p "$R"; I=$HOME/.local/share/command-os/iris; K=$HOME/claude-intel-perf/kits
export VKO_TESTS="$(seq 0 119 | tr '\n' ' ')" VKO_DUR=1
bash scripts/campaign.sh "$R" 4 ovh cf=$I/mesa27-7fb148e3-native-cf cfnopgo=$K/kit-cfnopgo pgofix=$K/kit-pgofix
python3 - "$R" <<'PY'
import sys,glob,os,statistics as st,collections
R=sys.argv[1]; d=collections.defaultdict(lambda: collections.defaultdict(list)); names={}
for f in glob.glob(f'{R}/r*-*/ovh-vkoverhead.out'):
    b=os.path.basename(os.path.dirname(f)).split('-',1)[1]
    for l in open(f):
        p=l.split()
        if len(p)==3 and p[0].isdigit() and p[2].isdigit(): d[b][p[0]].append(int(p[2])); names[p[0]]=p[1]
bs=['cf','cfnopgo','pgofix']; print('test '+' '.join(bs)+'  pgofix/cfnopgo pgofix/cf')
worse=0
for t in sorted(names,key=int):
    m={b:(st.median(d[b][t]) if d[b][t] else 0) for b in bs}
    sp={b:(f"{min(d[b][t])}-{max(d[b][t])}" if d[b][t] else '-') for b in bs}
    r1=m['pgofix']/m['cfnopgo'] if m['cfnopgo'] else 0; r2=m['pgofix']/m['cf'] if m['cf'] else 0
    if r1 and r1<0.95: worse+=1
    print(t,names[t],' '.join(f"{int(m[b])}[{sp[b]}]" for b in bs),f"{r1:.2f} {r2:.2f}")
print(f"tests where pgofix is >5% below cfnopgo: {worse}")
PY
echo PGOFIX_AB_DONE
