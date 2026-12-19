import sys,glob,os,statistics as st
def pct(v,p): v=sorted(v); return v[min(len(v)-1,int(p/100*len(v)))]
rows={}
for d in sorted(glob.glob(sys.argv[1]+'/r*-*/')):
  for f in sorted(glob.glob(d+'ck-*.frames')):
    n=os.path.basename(f)[3:-7]; t=[int(x) for x in open(f) if x.strip()]
    iv=[(b-a)/1e6 for a,b in zip(t,t[1:])][30:]
    smp=[l.split() for l in open(f[:-7]+'.smp')]; smp=[s for s in smp if len(s)==5]
    cur=[int(s[1]) for s in smp]; act=[int(s[2]) for s in smp]
    dt=(int(smp[-1][0])-int(smp[0][0]))/1e3; rc6=(int(smp[-1][3])-int(smp[0][3]))
    rows.setdefault(n,[]).append((len(iv)/(sum(iv)/1e3),pct(iv,50),pct(iv,95),pct(iv,99),sum(1 for x in iv if x>20),st.median(cur),st.median(act),100-100*rc6/dt,max(int(s[4]) for s in smp)/1000))
print('scene-mode fps p50 p95 p99 miss>20ms cur act busy% tmax  (per round)')
for n,v in rows.items():
  for r in v: print(n,' '.join(f'{x:.1f}' if isinstance(x,float) else str(x) for x in r))
