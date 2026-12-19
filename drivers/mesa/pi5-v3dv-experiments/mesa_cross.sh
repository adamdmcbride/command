#!/bin/bash
# Mesa main (our branch pi-driver) -> Linux arm64, for the Pi's own folder. Verdict: MESAX_PASS / MESAX_FAIL
P=$HOME/Developer/command-build/pi-driver; cd $P || exit 1; export PATH=$P/bison/bin:$P/venv12/bin:$P/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin
S=$P/sysroot; mkdir -p $S debs w
cat > sysroot.py <<'PY'
import lzma,urllib.request,hashlib,os,subprocess,sys
base='https://deb.debian.org/debian/'; S,D=sys.argv[1:3]
idx=lzma.decompress(urllib.request.urlopen(base+'dists/trixie/main/binary-arm64/Packages.xz').read()).decode()
pk={}
for b in idx.split('\n\n'):
    f={}
    for l in b.split('\n'):
        if l and l[0]!=' ' and ': ' in l: k,v=l.split(': ',1); f[k]=v
    if 'Package' in f: pk[f['Package']]=f
xcb='glx dri2 dri3 present sync randr shm keysyms xfixes xkb render shape'.split()
want='libdrm-dev libdrm2 libexpat1-dev libexpat1 zlib1g-dev zlib1g libzstd-dev libzstd1 libx11-dev libx11-6 libx11-xcb-dev libx11-xcb1 libxext-dev libxext6 libxfixes-dev libxfixes3 libxshmfence-dev libxshmfence1 libxxf86vm-dev libxxf86vm1 libxrandr-dev libxrandr2 libxrender-dev libxrender1 libxcb1-dev libxcb1 libxau-dev libxau6 libxdmcp-dev libxdmcp6 x11proto-dev libglvnd-dev libglvnd-core-dev libglvnd0 libgl1 libegl1 libgles2 libglx0 libopengl0 libgl-dev libegl-dev libgles-dev libglx-dev libopengl-dev libudev-dev libudev1 libdisplay-info-dev libdisplay-info2 xtrans-dev'.split()
want+=[p for p in pk if p.startswith('libxcb-') and any(p.startswith('libxcb-'+x) for x in xcb)]
for p in want:
    if p not in pk: print('SKIP',p); continue
    f=pk[p]; o=D+'/'+os.path.basename(f['Filename'])
    if not os.path.exists(o):
        d=urllib.request.urlopen(base+f['Filename']).read()
        if hashlib.sha256(d).hexdigest()!=f['SHA256']: sys.exit('MESAX_FAIL sum '+p)
        open(o,'wb').write(d)
    t=subprocess.run(['tar','-xOf',o,'data.tar.xz'],capture_output=True)
    if t.returncode: sys.exit('MESAX_FAIL unpack '+p)
    subprocess.run(['tar','-xf','-','-C',S],input=t.stdout,check=True)
PY
[ -f $S/.done ] || { python3 sysroot.py $S debs && touch $S/.done; } || exit 1
L=usr/lib/aarch64-linux-gnu
for t in clang:cc clang++:c++; do n=${t%%:*}; cat > w/$n <<W
#!/bin/bash
a=(); v=; dl=; for x in "\$@"; do if [ -n "\$v" ]; then a+=("-Wl,--version-script=\$x"); v=; continue; fi; if [ -n "\$dl" ]; then dl=; continue; fi; case "\$x" in -latomic|-Wl,--dynamic-list=*|-Wl,--dynamic-list,*|-fuse-ld=*|-static-libgcc|-static-libstdc++|-Wl,--fatal-warnings|-Wl,--gdb-index) ;; -Wl,--version-script) v=1;; -Wl,--dynamic-list) dl=1;; *) a+=("\$x");; esac; done
exec $P/venv/bin/python -m ziglang ${t##*:} -target aarch64-linux-gnu.2.41 -mcpu=cortex_a76 -fno-sanitize=all -isystem $S/usr/include -isystem $S/usr/include/aarch64-linux-gnu -L$S/$L "\${a[@]}" -Wl,--allow-shlib-undefined
W
done
for n in ranlib; do printf '#!/bin/bash\nexec %s -m ziglang %s "$@"\n' $P/venv/bin/python $n > w/$n; done
printf '#!/bin/bash\nexport PKG_CONFIG_LIBDIR=%s PKG_CONFIG_SYSROOT_DIR=%s\nexec %s "$@"\n' "$S/$L/pkgconfig:$S/usr/share/pkgconfig" "$S" $P/venv12/bin/pkg-config > w/pkg-config; chmod +x w/*
cat > cross.ini <<X
[binaries]
c='$P/w/clang'
cpp='$P/w/clang++'
ar='$P/w/ar'
ranlib='$P/w/ranlib'
strip='/usr/bin/true'
pkg-config='$P/w/pkg-config'
[host_machine]
system='linux'
cpu_family='aarch64'
cpu='cortex-a76'
endian='little'
X
cd mesa; B=build-pi
bash ../../gpu-turn.sh quiet pi-driver
[ -f $B/build.ninja ] || { meson setup --wipe $B --cross-file $P/cross.ini --prefix=/home/john/command-build/mesa-main2 --libdir=lib --buildtype=release -Db_ndebug=true -Dgallium-drivers=v3d,vc4 -Dvulkan-drivers=broadcom -Dplatforms=x11 -Dglx=dri -Degl=enabled -Dgles1=disabled -Dgles2=enabled -Dllvm=disabled -Dglvnd=enabled -Dvideo-codecs= -Dtools=drm-shim -Dbuild-tests=false -Dshared-glapi=enabled > $P/meson.log 2>&1 || meson setup $B --cross-file $P/cross.ini --prefix=/home/john/command-build/mesa-main2 --libdir=lib --buildtype=release -Db_ndebug=true -Dgallium-drivers=v3d,vc4 -Dvulkan-drivers=broadcom -Dplatforms=x11 -Dglx=dri -Degl=enabled -Dgles1=disabled -Dgles2=enabled -Dllvm=disabled -Dglvnd=enabled -Dvideo-codecs= -Dtools=drm-shim -Dbuild-tests=false > $P/meson.log 2>&1 || { echo MESAX_FAIL meson; grep -n "ERROR" $P/meson.log | head -5; tail -4 $P/meson.log; exit 1; }; }
nice -n 10 ninja -j6 -C $B > $P/ninja.log 2>&1 || { echo MESAX_FAIL ninja; grep -nE "error:|FAILED|undefined" $P/ninja.log | head -12 | cut -c1-260; exit 1; }
for f in $B/src/gallium/targets/dri/libgallium*.so $B/src/broadcom/vulkan/libvulkan_broadcom.so; do $(xcrun -f llvm-objdump) -h $f | grep -q build-id || { echo MESAX_FAIL no build id in $f; exit 1; }; done
DESTDIR=$P/out ninja -C $B install > $P/install.log 2>&1 || { echo MESAX_FAIL install; tail -3 $P/install.log; exit 1; }
cd $P/out/home/john/command-build && tar -czf $P/mesa-main2-pi.tgz mesa-main2 && echo "MESAX_PASS $(git -C $P/mesa rev-parse --short HEAD) $(ls -la $P/mesa-main2-pi.tgz | awk '{print $5}') $(find mesa-main2 -name '*.so*' | wc -l) files"
