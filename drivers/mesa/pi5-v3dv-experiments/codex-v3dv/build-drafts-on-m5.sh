#!/bin/bash
set -euo pipefail
lab="$HOME/Developer/command-build"
kit="$lab/pi-driver"
cd "$kit/codex-v3dv"
export PATH="$kit/bison/bin:$kit/venv12/bin:$kit/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin"
dest="$PWD"
index_rev=9f25db129a5f32d5708d64872125035caeba961f
variants=(local-read resource-index)
if [[ "${1:-}" == "local-read" || "${1:-}" == "resource-index" ]]; then variants=("$1"); elif [[ $# -gt 0 ]]; then exit 2; fi
if [[ "${1:-}" != "local-read" && ! -d index-src ]]; then
    curl -fLsS --retry 2 "https://gitlab.freedesktop.org/api/v4/projects/252/repository/archive.tar.gz?sha=$index_rev" -o index-archive.tar.gz
    echo '2c91b712da5753734a284253785cae3be5c6bbf1e403c30f8a11038d86a025cf  index-archive.tar.gz' | shasum -a256 -c -
    tar -tzf index-archive.tar.gz | head -1 > index-archive-entry.txt || test -s index-archive-entry.txt
    grep -q "$index_rev" index-archive-entry.txt
    mkdir index-src
    tar -xzf index-archive.tar.gz -C index-src --strip-components=1
    git -C "$kit/mesa" diff 1db7bc811b6^ 1db7bc811b6 -- src/util > index-tls.patch
    (cd index-src && git apply "$dest/index-tls.patch")
fi
"$lab/build-lock.sh" take codexv3dv-build
trap '"$lab/build-lock.sh" release codexv3dv-build' EXIT
"$lab/gpu-turn.sh" quiet codexv3dv-build
for name in "${variants[@]}"; do
    if [[ -f "$name-crt.sha256" ]] && shasum -a256 -c "$name-crt.sha256"; then continue; fi
    build=build
    if [[ "$name" == local-read ]]; then
        git -C src apply "$dest/45646.patch"
    else
        build=build-index
        if [[ ! -f "$build/build.ninja" ]]; then
            meson setup "$build" index-src --cross-file "$kit/cross.ini" --buildtype=release -Db_ndebug=true \
            -Dgallium-drivers= -Dvulkan-drivers=broadcom -Dplatforms=x11 -Dglx=disabled -Degl=disabled \
            -Dgles1=disabled -Dgles2=disabled -Dopengl=false -Dllvm=disabled -Dvideo-codecs= -Dbuild-tests=false
        fi
    fi
    nice -n 12 ninja -j8 -C "$build" src/broadcom/vulkan/libvulkan_broadcom.so
    python3 - "$name" "$build" <<'PY'
import pathlib,shlex,subprocess,sys
here=pathlib.Path.cwd()
cmd=subprocess.check_output(["ninja","-C",sys.argv[2],"-t","commands","src/broadcom/vulkan/libvulkan_broadcom.so"],text=True).splitlines()[-1]
args=shlex.split(cmd);k=args.index("-o")
args[k+1]=str(here/(sys.argv[1]+"-crt.so"));args.insert(k+2,str(here/"pi-crt/crtbeginS.o"));args.append(str(here/"pi-crt/crtendS.o"))
subprocess.run(["nice","-n","12",*args],cwd=here/sys.argv[2],check=True)
PY
    shasum -a256 "$name-crt.so" > "$name-crt.sha256"
    if [[ "$name" == local-read ]]; then git -C src apply --reverse "$dest/45646.patch"; fi
done
echo DRIVER_DRAFTS_BUILD_PASS
