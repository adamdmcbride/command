from overlay import D,P,sys,tempfile,subprocess,delta,key,validate,m
import base64,json,gzip
assert __debug__
with tempfile.TemporaryDirectory(dir=D) as tmp:
 t=P(tmp);src=t/'src';dst=t/'delta'
 with gzip.open(D/'../downstream24/r24.json.gz') as f:srcfiles=json.load(f)
 for k in m:
  p=src/k;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(base64.b64decode(srcfiles[k]))
 def run(a,b,ok):
  r=subprocess.run([sys.executable,'-B',D/'overlay.py',a,b],capture_output=True)
  assert (r.returncode==0)==ok,r
 run('--verify',src,False)
 run(src,dst,True)
 run(src,dst,False)
 validate(src,True)
 orig=(src/key).read_bytes()
 (src/key).write_bytes(orig+b' ')
 run(src,t/'bad',False)
 (src/key).write_bytes((dst/key).read_bytes())
 run('--verify',src,True)
 run(src,t/'double',False)
 print('PASS overlay fresh output, untouched input, prior/dirty/reused/double application rejected, successor verified')
