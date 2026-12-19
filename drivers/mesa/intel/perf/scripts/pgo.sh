#!/bin/bash
# Is CF's descriptor-write slowdown its profile-guided build? Same CF source with and without PGO,
# plus Codex's V and my V-source rebuild; all vkoverhead tests, 4 rounds, rotated. usage: pgo.sh <outdir>
cd ~/claude-intel-perf; R=$1; mkdir -p "$R"; I=$HOME/.local/share/command-os/iris; K=$HOME/claude-intel-perf/kits
export VKO_TESTS="$(seq 0 119 | tr '\n' ' ')" VKO_DUR=1
bash scripts/campaign.sh "$R" 4 ovh cf=$I/mesa27-7fb148e3-native-cf cfnopgo=$K/kit-cfnopgo v=$I/mesa27-7fb148e3-native-v base=$K/kit-base
python3 - "$R" <<'PY'
import sys,glob,os,statistics as st,collections
R=sys.argv[1]; d=collections.defaultdict(lambda: collections.defaultdict(list)); names={}
for f in glob.glob(f'{R}/r*-*/ovh-vkoverhead.out'):
    b=os.path.basename(os.path.dirname(f)).split('-',1)[1]
    for l in open(f):
        p=l.split()
        if len(p)==3 and p[0].isdigit() and p[2].isdigit(): d[b][p[0]].append(int(p[2])); names[p[0]]=p[1]
bs=['cf','cfnopgo','v','base']; print('test '+' '.join(bs)+'  cf/cfnopgo')
for t in sorted(names,key=int):
    m={b:(st.median(d[b][t]) if d[b][t] else 0) for b in bs}
    sp={b:(f"{min(d[b][t])}-{max(d[b][t])}" if d[b][t] else '-') for b in bs}
    r=m['cf']/m['cfnopgo'] if m['cfnopgo'] else 0
    print(t,names[t],' '.join(f"{int(m[b])}[{sp[b]}]" for b in bs),f"{r:.2f}")
PY
echo PGO_DONE
