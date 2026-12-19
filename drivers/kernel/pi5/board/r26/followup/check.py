import json,gzip,hashlib,difflib,base64,tarfile,csv,re,subprocess,tempfile
from pathlib import Path as P
assert __debug__
K=P('../../..')
D=P('../../downstream24')
paths={x['path']:x for x in csv.DictReader(open(D/'paths.tsv'),delimiter='\t')}
def get(n,k,col):
 b=base64.b64decode(json.load(gzip.open(D/(n+'.json.gz')))[k])
 assert hashlib.sha256(b).hexdigest()==paths[k][col]
 return b.decode()
k='drivers/gpu/drm/vc4/vc4_hdmi.c'
r=get('r24',k,'r24_sha')
assert hashlib.sha256(r.encode()).hexdigest()==json.load(open('../combined.json'))[k][1]
p=get('pisrc',k,'pi_sha')
codec=get('r24','sound/soc/codecs/hdmi-codec.c','r24_sha')
table=codec.split('hdmi_codec_channel_alloc[] = {')[1].split('};')[0]
allowed=set(map(int,re.findall(r'\.n_ch = (\d+)',table)))
assert allowed=={2,4,6,8} and 'if (cap->n_ch != channels)' in codec
assert 'if (!spk_alloc && cap->ca_id == 0)' in codec and 'if (pcm_audio)' in codec
start='static const struct snd_soc_dai_ops vc4_snd_dai_ops = {'
prior=r[r.index(start):].split('};',1)[0]
after=p[p.index('static int vc4_hdmi_audio_cpu_dai_startup('):].split('};',1)[0]
assert '.startup' not in prior and prior.strip() in after
new=r.replace(prior,after)
patch=''.join(difflib.unified_diff(r.splitlines(True),new.splitlines(True),'a/'+k,'b/'+k))
P('vc4-pcm-step.patch').write_text(patch)
code="""#include <assert.h>
struct snd_pcm_substream { int *runtime; };
struct snd_soc_dai { int stub; };
enum { SNDRV_PCM_HW_PARAM_CHANNELS=6 };
static int snd_pcm_hw_constraint_step(int *r,int flags,int p,int step) {
 assert(flags==0 && p==6 && step==2);
 return *r;
}
"""+after.split(start)[0]+"""
int main(void) {
 int rc=0;
 struct snd_pcm_substream s={&rc};
 assert(vc4_hdmi_audio_cpu_dai_startup(&s,0)==0);
 rc=-22;
 assert(vc4_hdmi_audio_cpu_dai_startup(&s,0)==-22);
}
"""
with tempfile.TemporaryDirectory(dir='.') as tmp:
 t=P(tmp);file=t/k;file.parent.mkdir(parents=True);file.write_text(r)
 subprocess.run(['patch','-F','0','-p1','-s'],input=patch,text=True,cwd=t,check=True)
 assert file.read_text()==new
 (t/'test.c').write_text(code)
 subprocess.run(['cc','-Wall','-Werror','test.c','-o','test'],cwd=t,check=True)
 subprocess.run([t/'test'],check=True)
print('VC4 direct Pi callback, helper arguments and success/error propagation PASS. PCM allocation table',sorted(allowed))
with tarfile.open(K/'r18/valve-delta.tar.gz') as files:
 for k,line in [('drivers/gpu/drm/scheduler/sched_main.c','WQ_SYSFS | __WQ_FORCE_ALLOW_SYSFS'),('kernel/workqueue.c','if(!(wq->flags & __WQ_FORCE_ALLOW_SYSFS))')]:
  b=files.extractfile('valve/'+k).read()
  assert hashlib.sha256(b).hexdigest()==json.load(open(K/'valve-delta.json'))[k][1]
  print('Valve',k,b[:b.index(line.encode())].count(b'\n')+1,line)
