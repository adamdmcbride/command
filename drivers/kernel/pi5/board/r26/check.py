"""Offline sparse replay. Only write in this directory."""
import base64,gzip,hashlib,json,os,subprocess,tempfile
from pathlib import Path as P
assert __debug__
here=P(__file__).resolve().parent
os.chdir(here)
K=here.parents[1]
def sha(b):return hashlib.sha256(b).hexdigest()
def pin(p,h):
 b=P(p).read_bytes()
 assert sha(b)==h,p
 return b
def snapshot(n):
 with gzip.open('../downstream24/'+n+'.json.gz') as f:return json.load(f)
key='drivers/clk/clk-rp1.c'
m=json.loads(pin('../../r25/combined.json','cce3977474e7bbb91699b4a7d46239adc55887665b92afb0c2a1b6b44302e3fa'))
patch=pin('../../r25/command-r25.patch','83d2d51ad34a9611bd2e7ca63923428bd43814b0b7cbb8a1edaa92593d010c2b')
cfg=pin('../../pkg-m-direct-m/config','ad2e28a6d0309d733ceaf6a1ee3e937725a6b683e29fe8f9316cc4f6f6d148b6')
assert cfg==P('../../r25/r25.config').read_bytes() and b'CONFIG_COMMON_CLK_RP1=y\n' in cfg
assert cfg.count(b'-command-pi5-r25')==1
delta=pin('01-rp1-rate.patch','9fb8145cd08f072106665783cb1fc3357293916010e8eb3a45602cfc5fd720ee')
base=snapshot('linux-7.4')
old=base64.b64decode(base[key])
pi=base64.b64decode(snapshot('pisrc')[key])
assert sha(old)=='ec9e0a63b7a969269c95eeff834eff2000b2eb11e8b46094f5644283f7d229fa'
assert sha(pi)=='49f4dd543187f0799b7a545b4a60680b1b2473f904de94e36b2e4e58b8e5aeaf'
assert key not in m and len(m)==137
def fn(src):
 a=src.index(b'static int rp1_pll_divider_determine_rate(')
 return src[a:src.index(b'\n}',a)+2]
new=old.replace(fn(old),fn(pi))
assert new.count(b'&rp1_pll_divider_ops,')==4
for clk in ('SYS_SEC','VIDEO_SEC','AUDIO_SEC','AUDIO_TERN'):
 assert ('[RP1_PLL_'+clk+'] = &pll_'+clk.lower()+'_desc,').encode() in new
assert b'.determine_rate = rp1_pll_divider_determine_rate,' in new
m[key]=[sha(old),sha(new)]
def apply(d,p):
 r=subprocess.run(['patch','-s','-f','-F','0','-p1'],cwd=d,input=p,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
 assert not r.returncode and not r.stdout,r.stdout
with tempfile.TemporaryDirectory(dir=here) as tmp:
 t=P(tmp)
 for path,(before,after) in m.items():
  if before:
   data=base64.b64decode(base[path])
   assert sha(data)==before
   f=t/path;f.parent.mkdir(parents=True,exist_ok=True);f.write_bytes(data)
 apply(t,patch+delta)
 assert all(sha((t/path).read_bytes())==after for path,(_,after) in m.items())
 print('Cumulative replay 138/138 including 137 unchanged r25 files. RP1 callback matches Pi 6.18.65. Four registrations.')
 code=P('test.c.in').read_bytes().replace(b'OLD_FN',fn(old).replace(b'rp1_pll_divider_determine_rate',b'prior')).replace(b'NEW_FN',fn(new))
 (t/'test.c').write_bytes(code)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-O2','test.c','-o','test'],cwd=t,check=True,env=dict(os.environ,TMPDIR=str(t)))
 subprocess.run([t/'test'],check=True)
r=next(P('../stage20').glob('review-0ec704fe-*/candidate'))
rows=pin(r/'SHA256SUMS','767890ae8f86f4916b3d2e5c64dd83a9e51051e0781924e78d68e5d02c6f39a7').decode().splitlines()
sizes=[len(pin(r/n,h)) for h,n in map(str.split,rows) if n.startswith('carrier-prefix/command-valve-1b884ed2e2f2/')]
assert len(sizes)==6
print('r20 six files',sum(sizes),'bytes. Guard requires at least',67108864-sum(sizes),'free beforehand under r25-sized assumption')
for path,b in [('command-r26.patch',patch+delta),('combined.json',(json.dumps(m,sort_keys=True,indent=2)+'\n').encode()),('r26.config',cfg.replace(b'-command-pi5-r25',b'-command-pi5-r26'))]:
 f=P(path)
 if f.exists():assert f.read_bytes()==b
 else:f.write_bytes(b)
 print(sha(b),path)
