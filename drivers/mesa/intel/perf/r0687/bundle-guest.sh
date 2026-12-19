#!/bin/bash
# bundle-guest.sh <bundle dir> — M5 Lima guest part of R-0687's bundle (started by bundle.sh under build-lock).
# 1. clone the base Mesa (fetching the commit read-only from the lanes' trees if this lane's copy lacks it)
# 2. apply series.txt in order; a patch that does not apply is recorded and left out:
#    ALREADY_IN if its reverse applies (identical copy from another lane), else CONFLICT
# 3. build the lanes' three configurations: HasVK (intel-vk build.sh flags), Crocus GL/GLES/EGL (intel-gl
#    build-gl.sh flags), rusticl on crocus (intel-gl build-cl.sh flags, Codex's capsule read only)
# 4. assemble kit/{vk,gl,cl} in the layouts the lanes' runners expect, run the shim tests, write SHA256SUMS
set -u
D=$1; cd "$D"; G=$D/REPORT-guest.txt; : > "$G"; rep() { echo "$*" | tee -a "$G"; }
W=/mnt/command-os/work; ME=$W/claude-intel-perf
avail=$(awk '/MemAvailable/{print int($2/1048576)}' /proc/meminfo); [ "$avail" -ge 4 ] || { rep "BUILD_FAIL memory ${avail}G available"; exit 1; }
df -k --output=avail $W | tail -1 | awk '{exit !($1 > 15*1024*1024)}' || { rep "BUILD_FAIL under 15 GB free in $W"; exit 1; }
base=$(cat base.txt)
rm -rf src; git clone -q --no-checkout "$ME/base" src || { rep "BUILD_FAIL clone"; exit 1; }
cd src; git config user.name "R-0687 bundle"; git config user.email bundle@localhost
if ! git cat-file -e "$base^{commit}" 2>/dev/null; then
  for o in $W/claude-intel-vk/mesa $W/claude-intel-gl/mesa $W/claude-elk/mesa; do
    [ -d "$o/.git" ] || continue; git fetch -q "$o" "+refs/heads/*:refs/remotes/$(basename "$(dirname "$o")")/*" 2>/dev/null
    git cat-file -e "$base^{commit}" 2>/dev/null && { rep "BASE_FROM $o"; break; }
  done
fi
git checkout -q --detach "$base" || { rep "BUILD_FAIL base $base not found"; exit 1; }
rep "BASE_OK $(git rev-parse --short HEAD)"
ok=0; bad=0; same=0; exp=0
expected_dup() { local k why; grep -v '^#' "$D/expected-dups.txt" 2>/dev/null | while IFS=$'\t' read -r k why; do
  if [ -n "$k" ] && [ "${1#*"$k"}" != "$1" ]; then echo "$why"; break; fi; done; }
while read -r n src sha; do
  p=$D/patches/$n
  if head -1 "$p" | grep -q '^From '; then
    if git am -q -3 --keep-cr "$p" >/dev/null 2>&1; then ok=$((ok+1)); rep "APPLIED $n ($src)"; continue; fi
    files=$(git diff --name-only --diff-filter=U | tr '\n' ' '); git am --abort >/dev/null 2>&1
  else
    if git apply -q --3way --index "$p" >/dev/null 2>&1 && git commit -q -m "bundle: $n ($src)"; then ok=$((ok+1)); rep "APPLIED $n ($src)"; continue; fi
    files=$(git diff --name-only --diff-filter=U | tr '\n' ' '); git reset -q --hard HEAD
  fi
  # identical copies of shared patches are carried by more than one lane: if the reverse applies, the code is already in
  if git apply -R --check "$p" >/dev/null 2>&1; then same=$((same+1)); rep "ALREADY_IN $n ($src)"; continue; fi
  dup=$(expected_dup "$n")
  if [ -n "$dup" ]; then exp=$((exp+1)); rep "EXPECTED_DUP $n ($src): $dup"; continue; fi
  bad=$((bad+1)); rep "CONFLICT $n ($src) files: ${files:-none listed (does not apply)}"
done < "$D/series.txt"
rep "SERIES applied=$ok already_in=$same expected_dup=$exp conflicts=$bad head=$(git rev-parse --short HEAD)"; git log --oneline "$base"..HEAD > "$D/applied.log"
cd "$D"
H=/var/tmp/intel74/mbp/hardware/hasvk; C=$H/hsw27; CAP=$W/claude-intel-gl/capsule
basepath() { export PYTHONPATH=$H/host/usr/lib/python3/dist-packages PATH=$H/host/usr/bin:$C/tool27/src/compiler/clc:$C/tool27/src/compiler/spirv:/usr/bin:/bin LD_LIBRARY_PATH=/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu; }
J=${JOBS:-6}; fail=0
# HasVK (intel-vk build-final.sh: its own tool copies, hostbin glslangValidator, cross64-own.ini with expat 2.8.2
# target headers; all read only)
VKW=$W/claude-intel-vk; VKT=$VKW/tools-copy
export PYTHONPATH=$VKT/host-usr/lib/python3/dist-packages PATH=$VKW/hostbin:$VKT/host-usr/bin:$VKT/bin:/usr/bin:/bin LD_LIBRARY_PATH=$VKT/lib
meson setup b-vk src --cross-file=$VKW/cross64-own.ini -Doptimization=3 -Dbuildtype=release -Dplatforms=wayland,x11 '-Dgallium-drivers=[]' -Dvulkan-drivers=intel_hasvk -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dmesa-clc=system -Dspirv-tools=disabled -Dintel-rt=disabled -Dbuild-tests=false '-Dvideo-codecs=[]' -Dcpp_std=c++17 -Dwrap_mode=nofallback > b-vk.setup.log 2>&1 \
  && nice ninja -j$J -C b-vk src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so > b-vk.log 2>&1 && rep "BUILT vk" || { rep "BUILD_FAIL vk $(grep -m2 -E 'error|ERROR' b-vk.setup.log b-vk.log 2>/dev/null | tr '\n' ' ' | cut -c1-300)"; fail=1; }
# Crocus GL/GLES/EGL (intel-gl build-gl.sh flags)
basepath
meson setup b-gl src --cross-file=$ME/cross-gl64.ini --buildtype=release -Doptimization=2 --wrap-mode=nofallback -Dplatforms=wayland,x11 -Dgallium-drivers=crocus -Dvulkan-drivers=[] -Dglx=dri -Degl=enabled -Dgbm=enabled -Dglvnd=enabled -Dgles1=enabled -Dgles2=enabled -Dllvm=disabled -Dmesa-clc=system -Dintel-rt=disabled -Dbuild-tests=false -Dvideo-codecs=[] -Dcpp_std=c++17 -Dgallium-va=disabled -Dtools=intel -Dlibdir=lib -Dprefix=/opt/command-os/intel-gl > b-gl.setup.log 2>&1 \
  && nice ninja -j$J -C b-gl > b-gl.log 2>&1 && rm -rf st-gl && DESTDIR=$D/st-gl meson install -C b-gl --no-rebuild > b-gl.install.log 2>&1 && rep "BUILT gl" || { rep "BUILD_FAIL gl $(grep -m2 -E 'error|ERROR' b-gl.setup.log b-gl.log 2>/dev/null | tr '\n' ' ' | cut -c1-300)"; fail=1; }
# rusticl on crocus (intel-gl build-cl.sh flags and capsule toolchain, read only)
( export PATH=$CAP/native/usr/bin:$H/host/usr/bin:$C/tool27/src/compiler/clc:$C/tool27/src/compiler/spirv:/usr/bin:/bin
  export LD_LIBRARY_PATH=$CAP/native/usr/lib/aarch64-linux-gnu:$CAP/native/usr/lib:/var/tmp/command-mesa-toolchain/usr/lib/aarch64-linux-gnu:$H/clchost/usr/lib/llvm-19/lib:$H/clchost/usr/lib/aarch64-linux-gnu
  export LIBCLANG_PATH=$H/clchost/usr/lib/llvm-19/lib PYTHONPATH=$H/host/usr/lib/python3/dist-packages HOME=$D/home CARGO_HOME=$D/home/.cargo
  export BINDGEN_EXTRA_CLANG_ARGS="--target=x86_64-linux-gnu --sysroot=$CAP/sys64 -isystem $CAP/sys64/usr/lib/llvm-19/lib/clang/19/include"
  mkdir -p "$HOME" src/subprojects/packagecache; cp -n $CAP/mesa/subprojects/packagecache/* src/subprojects/packagecache/ 2>/dev/null
  mkdir -p src/subprojects/packagefiles; cp -rn $CAP/mesa/subprojects/packagefiles/* src/subprojects/packagefiles/ 2>/dev/null
  X=$D/cross-cl64.ini; sed -e "s#/dev/shm/iris66.DsC2I7ut#$CAP#g" $CAP/cross64.ini > $X
  sed -i -e "s#^c_args=\['#c_args=['-march=haswell','-mtune=haswell','#" -e "s#^cpp_args=\['#cpp_args=['-march=haswell','-mtune=haswell','#" $X
  meson setup b-cl src --cross-file $X --buildtype=release -Doptimization=2 -Db_ndebug=true --wrap-mode=nodownload -Dplatforms= -Dgallium-drivers=crocus -Dvulkan-drivers=[] -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=enabled -Dshared-llvm=enabled -Dgallium-rusticl=true -Dgallium-rusticl-enable-drivers=crocus -Dmesa-clc=system -Dmesa-clc-bundle-headers=enabled -Dstatic-libclc=all -Dintel-rt=disabled -Dbuild-tests=false -Dvideo-codecs=[] -Dgallium-va=disabled -Dtools=[] -Dvalgrind=disabled -Dlibunwind=disabled -Dlmsensors=disabled -Dperfetto=false -Dcpp_std=c++17 -Dlibdir=lib -Dprefix=/opt/command-os/intel-gl > b-cl.setup.log 2>&1 \
  && nice -n15 ninja -C b-cl -j$J src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 > b-cl.log 2>&1 ) && rep "BUILT cl" || { rep "BUILD_FAIL cl $(grep -m2 -E 'error|ERROR|FAILED' b-cl.setup.log b-cl.log 2>/dev/null | tr '\n' ' ' | cut -c1-300)"; fail=1; }
# kit: vk/ (VK lane VDIR), gl/ (GL lane KIT), cl/ (GL lane rusticl KIT), mac/ (lib64 layout for drv_env/mac-drv)
rm -rf kit; mkdir -p kit/vk kit/gl/lib/dri kit/gl/lib/gbm kit/gl/share/glvnd/egl_vendor.d kit/cl/lib kit/cl/etc/OpenCL/vendors
EXPAT=$(find $C $CAP/sys64 -name 'libexpat.so.1*' -path '*x86_64*' 2>/dev/null | head -1)
[ -f b-vk/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so ] && cp b-vk/src/intel/vulkan_hasvk/libvulkan_intel_hasvk.so kit/vk/
[ -n "$EXPAT" ] && cp -L "$EXPAT" kit/vk/libexpat.so.1 && cp -L "$EXPAT" kit/gl/lib/libexpat.so.1 && cp -L "$EXPAT" kit/cl/lib/libexpat.so.1
if [ -d st-gl ]; then Lg=st-gl/opt/command-os/intel-gl/lib
  cp -a $Lg/libEGL_mesa.so* $Lg/libgallium-*.so $Lg/libgbm.so* $Lg/libGLX_mesa.so* kit/gl/lib/; cp -a $Lg/dri/* kit/gl/lib/dri/; cp -a $Lg/gbm/* kit/gl/lib/gbm/ 2>/dev/null
  printf '{\n    "file_format_version" : "1.0.0",\n    "ICD" : {\n        "library_path" : "libEGL_mesa.so.0"\n    }\n}\n' > kit/gl/share/glvnd/egl_vendor.d/50_mesa.json; fi
if [ -f b-cl/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 ]; then cp b-cl/src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0 kit/cl/lib/libRusticlOpenCL.so.1
  for l in libLLVM.so.19.1 libclang-cpp.so.19.1 libLLVMSPIRVLib.so.19.1 'libz3.so.4*' 'libxml2.so.2*' 'libedit.so.2*'; do
    f=$(find $CAP/sys64 -name "$l" 2>/dev/null | head -1); [ -n "$f" ] && cp -L "$f" kit/cl/lib/$(basename "$f" | sed -E 's/(\.so\.[0-9]+)(\.[0-9.]+)?$/\1/; s/^(libLLVM.so.19).*/\1.1/; s/^(libclang-cpp.so.19).*/\1.1/; s/^(libLLVMSPIRVLib.so.19).*/\1.1/') || rep "KIT_MISSING $l"; done
  echo libRusticlOpenCL.so.1 > kit/cl/etc/OpenCL/vendors/rusticl-crocus.icd; fi
# shim tests (FINAL_SERIES "test" lines), with SRC/KIT/BLD set
SRC=$D/src KIT=$D/kit BLD=$D; export SRC KIT BLD
while IFS='|' read -r br t; do [ -n "$t" ] || continue
  ( cd "$D" && basepath && timeout -k 10 1800 bash -c "$t" ) > "shim-$(echo "$br" | tr / _)-$(echo "$t" | md5sum | cut -c1-8).log" 2>&1 && rep "SHIM_OK $br: $t" || { rep "SHIM_FAIL $br: $t"; }
done < tests.txt
cp series.txt applied.log kit/ 2>/dev/null
(cd kit && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS)
rep "KIT $(du -sh kit | cut -f1) vk=$(test -f kit/vk/libvulkan_intel_hasvk.so && echo yes || echo no) gl=$(test -f kit/gl/lib/dri/crocus_dri.so && echo yes || echo no) cl=$(test -f kit/cl/lib/libRusticlOpenCL.so.1 && echo yes || echo no)"
[ $fail = 0 ] && rep "GUEST_OK" || rep "GUEST_PARTIAL (a build failed; kit holds what built)"
exit 0
