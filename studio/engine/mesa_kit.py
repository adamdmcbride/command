"""Provision a fresh, private Studio Mac preview app. Never rewrite project files."""
import argparse
import hashlib
import json
import plistlib
import shutil
import subprocess as sp
from pathlib import Path

def sha(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda:f.read(65536), b''):
            h.update(chunk)
    return h.hexdigest()

def validate(binary, arch):
    sp.run(['lipo',binary,'-verify_arch',arch],check=True)
    sp.run(['codesign','--verify','--strict',binary],check=True)
    for line in sp.check_output(['otool','-arch',arch,'-L',binary],text=True).splitlines()[1:]:
        dep=line.strip().split(' (compatibility')[0]
        if dep.startswith(('/usr/lib/','/System/Library/')): continue
        if dep in ('@rpath/'+binary.name,'@loader_path/'+binary.name): continue
        raise ValueError(f'{binary} needs non-system dependency {dep}')

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ['engine','layer','driver','manifest','graph','notices','app']:
        p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--arch',choices=['arm64','x86_64'],required=True)
    a=p.parse_args()
    if a.app.suffix!='.app' or a.app.exists():p.error('use a new .app destination')
    if not a.notices.stat().st_size: p.error('supply the distribution notices')
    if b'choose_asset(' not in a.graph.read_bytes():p.error('missing shared asset interface')
    meta=json.loads(a.manifest.read_text())
    src=Path(meta['ICD']['library_path'])
    if (a.manifest.parent/src).resolve(strict=True)!=a.driver.resolve(strict=True):
        p.error('driver differs from source ICD')
    if 'kosmickrisp' not in a.driver.name or not a.layer.name.startswith('libvulkan.1'):
        p.error('require the Vulkan loader and Mesa KosmicKrisp')
    for file in [a.engine,a.layer,a.driver]: validate(file,a.arch)
    meta['ICD']['library_path']='../../../Frameworks/libvulkan_kosmickrisp.dylib'
    a.app.mkdir()
    d=a.app/'Contents'
    for name in ['MacOS','Frameworks','Resources/vulkan/icd.d']:
        (d/name).mkdir(parents=True)
    exe=d/'MacOS/Studio'
    shutil.copy2(a.engine,exe)
    icd=d/'Resources/vulkan/icd.d/kosmic.json'
    icd.write_text(json.dumps(meta,sort_keys=True)+'\n')
    pins={'schema':'command.graphics.mac.1','graph':sha(a.graph),'manifest':sha(icd)}
    for key,path in [('layer','Frameworks/libvulkan.1.dylib'),('driver','Frameworks/libvulkan_kosmickrisp.dylib'),('notices','Resources/command-graphics-notices.txt')]:
        shutil.copy2(getattr(a,key),d/path)
        pins[key]=sha(d/path)
    (d/'Resources/command-graphics.json').write_text(json.dumps(pins,sort_keys=True)+'\n')
    (d/'Info.plist').write_bytes(plistlib.dumps(dict(CFBundleExecutable='Studio',CFBundleName='Studio',
        CFBundlePackageType='APPL',CFBundleIdentifier='local.command.studio',NSHighResolutionCapable=True)))
    sp.run(['codesign','-f','-s','-',a.app],check=True)
    sp.run(['codesign','--verify','--deep','--strict',a.app],check=True)
    print(json.dumps(dict(pins,engine=sha(exe),program=str(exe.resolve()))))

if __name__=='__main__':main()
