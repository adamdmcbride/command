import subprocess,sys,os,re
root=sys.argv[1]; res=[]
for d,_,fs in os.walk(root):
    for f in fs:
        if not (f.endswith('.gcda') or '.gcda.untrained' in f): continue
        p=os.path.join(d,f)
        out=subprocess.run(['x86_64-linux-gnu-gcov-dump','-l',p],capture_output=True,text=True).stdout
        ident=None; arcs=False
        for l in out.split('\n'):
            m=re.search(r'FUNCTION ident=(\d+)',l)
            if m: ident=m.group(1); continue
            if 'COUNTERS arcs' in l: arcs=True; continue
            if 'COUNTERS' in l: arcs=False; continue
            if arcs:
                m=re.search(r':\s+\d+: (.*)$',l)
                if m:
                    for v in m.group(1).split():
                        try: res.append((int(v),os.path.relpath(p,root),ident))
                        except: pass
res.sort(reverse=True)
seen=set()
for v,p,i in res:
    if (p,i) in seen: continue
    seen.add((p,i)); print(v,p,i)
    if len(seen)>=25: break
