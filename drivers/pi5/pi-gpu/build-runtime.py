#!/usr/bin/env python3
"""Collect a read-only compositor runtime from installed, installed-package-owned Pi OS libraries."""
import argparse
import hashlib
import json
import re
import shutil
import subprocess
from pathlib import Path

def output(*cmd):
    return subprocess.check_output(cmd,text=True,stderr=subprocess.DEVNULL).strip()

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("cage_deb",type=Path)
parser.add_argument("output",type=Path)
args=parser.parse_args()
root=args.output.absolute()
root.mkdir(parents=True,exist_ok=False)
if output("dpkg","--print-architecture")!="arm64": raise SystemExit("Use a native arm64 Raspberry Pi OS donor.")
for d in ["usr/bin","usr/lib","usr/local/lib","etc","dev","sys","proc","run","run/dbus","run/systemd","run/udev","tmp/.X11-unix"]:
    (root/d).mkdir(parents=True,exist_ok=True)
for alias,target in [("lib","usr/lib"),("bin","usr/bin"),("sbin","usr/sbin")]:
    (root/alias).symlink_to(target)
(root/"tmp").chmod(0o1777)
subprocess.run(["dpkg-deb","-x",args.cage_deb,root],check=True)
bridge=root/"usr/local/lib/session-bridge"
subprocess.run(["cc","-O2","-Wall","-Werror",str(Path(__file__).with_name("session-bridge.c")),"-o",str(bridge)],check=True)
libs=Path("/usr/lib/aarch64-linux-gnu")
manifest={}
pkgs=set()
copied={}
def canonical(path):
    s=str(path)
    if s.startswith('/lib/'): s='/usr'+s
    return Path(s.lstrip('/'))

owners={}
for listing in Path("/var/lib/dpkg/info").glob("*.list"):
    for line in listing.read_text(errors="surrogateescape").splitlines():
        owners.setdefault(str(canonical(Path(line))),listing.name[:-5])

def record(src,dst):
    source=src.resolve(strict=True)
    key=(source.stat().st_dev,source.stat().st_ino)
    dst.parent.mkdir(parents=True,exist_ok=True)
    if dst.exists(): return
    if key in copied:
        dst.hardlink_to(copied[key])
    else:
        shutil.copy2(source,dst)
        copied[key]=dst
    owner=owners.get(str(canonical(src))) or owners.get(str(canonical(source)))
    if not owner: raise ValueError(f"No installed package owns {src}")
    pkgs.add(owner)
    manifest[str(dst.relative_to(root))]=owner

def add(src):
    if not src.is_file(): raise ValueError(f"Missing source {src}")
    record(src,root/canonical(src))

def dependencies(src):
    matches=output("ldd",str(src))
    if "not found" in matches: raise ValueError(matches)
    for line in matches.splitlines():
        match=re.search(r"(?:=> )?(/[^ ]+) \(",line)
        if match: add(Path(match.group(1)))

needed=[Path("/usr/bin/sh"),Path("/usr/bin/Xwayland"),Path("/usr/bin/xkbcomp"),Path("/usr/bin/xkbprint"),Path("/usr/bin/iceauth")]
for name in ["libEGL.so.1","libEGL_mesa.so.0","libGLX_mesa.so.0","libGLESv2.so.2","libgbm.so.1","libvulkan_broadcom.so","libvulkan.so.1","gbm/dri_gbm.so","dri/v3d_dri.so","dri/vc4_dri.so"]:
    needed.append(libs/name)
needed.extend(libs.glob("libgallium-*.so"))
for f in needed:
    if not f.is_file() and f.name in ["xkbprint","iceauth","vc4_dri.so"]: continue
    add(f)
    dependencies(f)
for f in [root/"usr/bin/cage",bridge]: dependencies(f)
for d in [Path("/usr/share/X11/xkb"),Path("/usr/share/libdrm"),Path("/usr/share/drirc.d")]:
    if d.is_dir():
        for f in d.rglob("*"):
            if f.is_file(): add(f)
for f in [Path("/usr/share/glvnd/egl_vendor.d/50_mesa.json"),Path("/usr/share/vulkan/icd.d/broadcom_icd.json")]: add(f)
for p in pkgs.copy():
    doc=Path("/usr/share/doc")/p.split(':')[0]/"copyright"
    if doc.is_file(): record(doc,root/canonical(doc))
versions={p:output("dpkg-query","-W","-f=${Version}",p) for p in sorted(pkgs)}
versions["cage"]=output("dpkg-deb","-f",str(args.cage_deb),"Version")
(root/"packages.json").write_text(json.dumps({"debian_arch":"arm64","packages":versions,"file_owners":manifest},indent=1)+"\n")
print(f"{len(versions)} packages, {len(manifest)} owned library and data paths")
