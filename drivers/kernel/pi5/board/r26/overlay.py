"""Create a fresh source overlay directory only. Never modify the input tree."""
import hashlib,json,subprocess,sys,tempfile
from pathlib import Path as P
D=P(__file__).resolve().parent
def require(ok,msg):
 if not ok:raise SystemExit(msg)
def read(p,h):
 b=p.read_bytes()
 require(hashlib.sha256(b).hexdigest()==h,str(p))
 return b
m=json.loads(read(D/'combined.json','d8bfa06aecbcd3331190fb143fdbd946f82fbea9afd9bb4dc75829e14588ffce'))
delta=read(D/'01-rp1-rate.patch','9fb8145cd08f072106665783cb1fc3357293916010e8eb3a45602cfc5fd720ee')
key='drivers/clk/clk-rp1.c'
def validate(root,prior):
 for k,(a,b) in m.items():
  p=root/k
  require(not p.is_symlink() and p.resolve()==p and p.is_file(),k)
  read(p,a if k==key and prior else b)
if __name__=='__main__':
 require(len(sys.argv)==3,'usage: overlay.py r25-source new-overlay | --verify r26-source')
 dst=P(sys.argv[2]).resolve()
 if sys.argv[1]=='--verify':
  validate(dst,False)
  print('PASS 138 r26 paths')
 else:
  src=P(sys.argv[1]).resolve(strict=True)
  require(src not in dst.parents and not dst.exists(),'require new sibling directory')
  validate(src,True)
  with tempfile.TemporaryDirectory(dir=dst.parent) as tmp:
   t=P(tmp);p=t/key;p.parent.mkdir(parents=True)
   p.write_bytes(read(src/key,m[key][0]))
   subprocess.run(['patch','-p1','-F','0','-f'],input=delta,cwd=t,check=True)
   data=read(p,m[key][1])
  dst.mkdir()
  (dst/key).parent.mkdir(parents=True)
  (dst/key).write_bytes(data)
  print('PASS one file generated',dst/key)
