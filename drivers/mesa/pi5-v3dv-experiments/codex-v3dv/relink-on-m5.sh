#!/bin/bash
# Relink each otherwise identical ICD with the Pi compiler's shared-library CRT.
# Prerequisites are the existing experiment build and the two workstation-owned
# copies of the Pi's installed GCC crtbeginS.o and crtendS.o in pi-crt/.
set -euo pipefail
lab="$HOME/Developer/command-build"
kit="$lab/pi-driver"
cd "$kit/codex-v3dv"
export PATH="$kit/bison/bin:$kit/venv12/bin:$kit/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin"
"$lab/build-lock.sh" take codexv3dv-build
trap '"$lab/build-lock.sh" release codexv3dv-build' EXIT
"$lab/gpu-turn.sh" quiet codexv3dv-build
git -C src diff --exit-code
for name in baseline multidraw recorded-handles descriptor-stages signal-once; do
    patch="$name"
    if [[ "$name" == multidraw ]]; then patch=46894; fi
    if [[ "$name" != baseline ]]; then git -C src apply "$PWD/$patch.patch"; fi
    nice -n 12 ninja -j8 -C build src/broadcom/vulkan/libvulkan_broadcom.so
    python3 - "$name" <<'PY'
import pathlib,shlex,subprocess,sys
here=pathlib.Path.cwd()
cmd=subprocess.check_output(["ninja","-C","build","-t","commands","src/broadcom/vulkan/libvulkan_broadcom.so"],text=True).splitlines()[-1]
args=shlex.split(cmd)
prefix=args.index("-o")
args[prefix+1]=str(here/(sys.argv[1]+"-crt.so"))
args.insert(prefix+2,str(here/"pi-crt/crtbeginS.o"))
args.append(str(here/"pi-crt/crtendS.o"))
subprocess.run(["nice","-n","12",*args],cwd=here/"build",check=True)
PY
    shasum -a256 "$name-crt.so" > "$name-crt.sha256"
    if [[ "$name" != baseline ]]; then git -C src apply --reverse "$PWD/$patch.patch"; fi
done
echo DRIVER_CRT_BUILD_PASS
