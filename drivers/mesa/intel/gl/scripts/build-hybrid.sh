#!/bin/bash
# M5 guest: cross-build Intel's hybrid VA-API codec stack for x86_64 (Haswell):
#   cmrt (C-for-Media runtime, libcmrt.so.1) and intel-hybrid-driver (hybrid_drv_video.so,
#   dlopened by i965_drv_video.so built with -Denable_hybrid_codec=true).
# Both upstreams are autotools-only and the guest has no autotools, so this script copies the
# sources, applies patches/hybrid/<pkg>/*.patch, writes a small meson project mirroring each
# Makefile.am / configure.ac, builds with -j4 and packs $W/hybrid-stage + $W/hybrid.sums.
# Run through run-m5.sh (build slot). KIT=<target kit root> sets the compiled-in paths:
#   cmrt SYSCONFDIR      = $KIT/etc     (cmrt reads $KIT/etc/cmrt.conf)
#   hybrid VA_DRIVERS_PATH = $KIT/lib/va
set -euo pipefail
W=/mnt/command-os/work/claude-intel-gl; S=$W/src; P=$W/va-prefix; B=$W/hybrid-build
L=$W/lane; PD=$L/patches/hybrid
H=/var/tmp/intel74/mbp/hardware/hasvk; SR=$H/m27/glsys64
KIT=${KIT:-~/claude-intel-gl/kit-hybrid}
export PATH=$H/host/usr/bin:$PATH PYTHONPATH=$H/host/usr/lib/python3/dist-packages
J=${J:-4}

# --- cross file + pkg-config wrapper (same approach as build-va.sh) -------------------------
mkdir -p $B $W/bin
X=$B/cross-hybrid.ini
cat > $X <<INI
[binaries]
c = 'x86_64-linux-gnu-gcc'
cpp = 'x86_64-linux-gnu-g++'
ar = 'x86_64-linux-gnu-ar'
strip = 'x86_64-linux-gnu-strip'
pkg-config = '$W/bin/pkg-config'
[properties]
needs_exe_wrapper = true
pkg_config_libdir = ['$B/cmrt-prefix/lib/pkgconfig','$P/lib/pkgconfig','$SR/usr/lib/x86_64-linux-gnu/pkgconfig','$SR/usr/share/pkgconfig']
[host_machine]
system='linux'
cpu_family='x86_64'
cpu='x86_64'
endian='little'
[built-in options]
c_args=['-march=haswell','-isystem','$SR/usr/include/x86_64-linux-gnu','-isystem','$SR/usr/include']
cpp_args=['-march=haswell','-isystem','$SR/usr/include/x86_64-linux-gnu','-isystem','$SR/usr/include']
c_link_args=['-L$P/lib','-L$SR/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$SR/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$P/lib']
cpp_link_args=['-L$P/lib','-L$SR/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$SR/usr/lib/x86_64-linux-gnu','-Wl,-rpath-link,$P/lib']
INI
cat > $W/bin/pkg-config <<PC
#!/bin/sh
exec /usr/bin/pkg-config --define-variable=prefix_unused=1 "\$@" | sed -e 's# -I/usr/include# -I$SR/usr/include#g' -e 's# -L/usr/lib# -L$SR/usr/lib#g' -e 's#^-I/usr/include#-I$SR/usr/include#' -e 's#^-L/usr/lib#-L$SR/usr/lib#'
PC
chmod +x $W/bin/pkg-config; export PATH=$W/bin:$PATH

# --- patched source copies (never touch $S in place) ----------------------------------------
prep() { n=$1; rm -rf $B/$n; rsync -a --exclude .git $S/$n/ $B/$n/
  for p in $(ls $PD/$n/*.patch 2>/dev/null | sort); do
    git -C $B/$n apply -p1 --whitespace=nowarn "$p" || { echo "PATCH FAILED $p"; exit 1; }
    echo "applied $n/$(basename $p)"; done; }
prep cmrt; prep intel-hybrid-driver

mb() { n=$1; rm -rf $B/$n-build
  meson setup $B/$n-build $B/$n --cross-file $X --prefix=${2:-$B/$n-prefix} --libdir=lib --buildtype=plain > $B/$n.setup.log 2>&1 || { tail -30 $B/$n.setup.log; exit 1; }
  ninja -C $B/$n-build -j$J > $B/$n.ninja.log 2>&1 || { grep -E -B2 -A6 'error|FAILED' $B/$n.ninja.log | head -120; exit 1; }
  ninja -C $B/$n-build install > $B/$n.install.log 2>&1 || { tail -20 $B/$n.install.log; exit 1; }
  echo "BUILT $n $(git -C $S/$n log -1 --format=%h) warnings=$(grep -c 'warning:' $B/$n.ninja.log || true)"; }

# --- cmrt: src/Makefile.am + configure.ac ---------------------------------------------------
# CMRT-API 0.10.1, package 1.0.6; libtool -version-info 1002:0:1001 -> libcmrt.so.1.1001.0
cat > $B/cmrt/meson.build <<'MB'
project('cmrt', 'c', 'cpp', version : '1.0.6', meson_version : '>= 0.60')
drm = dependency('libdrm', version : '>= 2.4.23')
drm_intel = dependency('libdrm_intel')
va = dependency('libva', version : '>= 0.34')
cc = meson.get_compiler('c')
deps = [drm, drm_intel, va, dependency('threads'), cc.find_library('m'), cc.find_library('dl')]
# AM_CPPFLAGS + cmrt_cflags; cmrt does not include config.h, so the defines live here.
common = ['-D_DEBUG', '-DPTHREADS', '-DSYSCONFDIR="' + get_option('sysconfdir_abs') + '"',
  '-g', '-O2', '-Wall', '-Wno-missing-braces', '-fvisibility=default', '-DLINUX',
  '-msse', '-msse2', '-msse3', '-mssse3', '-msse4.1', '-msse4.2', '-msse4', '-fPIC']
srcs = files('src/debugger.cpp', 'src/hal_cm.cpp', 'src/hal_cm_g75.cpp', 'src/hal_cm_g8.cpp',
  'src/hal_cm_g9.cpp', 'src/hw_interface_base.c', 'src/hw_interface.c', 'src/hw_interface_g75.c',
  'src/hw_interface_g8.c', 'src/hw_interface_g9.c', 'src/os_utilities.c', 'src/os_interface.c',
  'src/hw_cmd.c', 'src/os_util_debug.c', 'src/oscl_impl_linux.c', 'src/hw_cmd_g9.c',
  'src/cm_device.cpp', 'src/cm_buffer.cpp', 'src/cm_event.cpp', 'src/cm_array.cpp',
  'src/cm_basic_list.cpp', 'src/cm_basic_queue.cpp', 'src/cm_perf.cpp', 'src/cm_kernel.cpp',
  'src/cm_kernel_data.cpp', 'src/cm_surface_manager.cpp', 'src/cm_surface.cpp', 'src/cm_task.cpp',
  'src/cm_task_internal.cpp', 'src/cm_program.cpp', 'src/cm_thread_space.cpp',
  'src/cm_group_space.cpp', 'src/cm_queue.cpp', 'src/cm_surface_2d.cpp',
  'src/cm_surface_2d_up.cpp', 'src/readconf.cpp')
shared_library('cmrt', srcs, dependencies : deps, install : true,
  c_args : common, cpp_args : common + ['-fpermissive'],
  link_args : ['-Wl,--no-undefined'],
  soversion : '1', version : '1.1001.0')
install_headers('src/cm_rt.h', 'src/cm_rt_linux.h')
install_data('src/cmrt.conf', install_dir : get_option('sysconfdir'))
pc = configuration_data()
pc.set('prefix', get_option('prefix'))
pc.set('exec_prefix', '${prefix}')
pc.set('libdir', '${prefix}/lib')
pc.set('includedir', '${prefix}/include')
pc.set('CMRT_API_VERSION', '0.10.1')
configure_file(input : 'pkgconfig/libcmrt.pc.in', output : 'libcmrt.pc', configuration : pc,
  install_dir : get_option('libdir') / 'pkgconfig')
MB
echo "option('sysconfdir_abs', type : 'string', value : '/etc')" > $B/cmrt/meson_options.txt
sed -i "s#value : '/etc'#value : '$KIT/etc'#" $B/cmrt/meson_options.txt
mb cmrt

# --- intel-hybrid-driver: src/Makefile.am + src/vp9hdec/Makefile.am + configure.ac ---------
VAMAJ=$(sed -n 's/^#define VA_MAJOR_VERSION *//p' $P/include/va/va_version.h)
VAMIN=$(sed -n 's/^#define VA_MINOR_VERSION *//p' $P/include/va/va_version.h)
cat > $B/intel-hybrid-driver/meson.build <<'MB'
project('intel-hybrid-driver', 'c', 'cpp', version : '2.0.0', meson_version : '>= 0.60')
drm = dependency('libdrm', version : '>= 2.4.45')
drm_intel = dependency('libdrm_intel', version : '>= 2.4.45')
va = dependency('libva', version : '>= 1.0.0')
va_drm = dependency('libva-drm')
cmrt = dependency('libcmrt', version : '>= 0.10.0')
cc = meson.get_compiler('c')
deps = [drm, drm_intel, va, cmrt, dependency('threads'), cc.find_library('m'), cc.find_library('dl')]
va_ver = va.version().split('.')
conf = configuration_data()
conf.set('INTEL_DRIVER_MAJOR_VERSION', 2)
conf.set('INTEL_DRIVER_MINOR_VERSION', 0)
conf.set('INTEL_DRIVER_MICRO_VERSION', 0)
conf.set('INTEL_DRIVER_PRE_VERSION', 0)
conf.set('VA_DRIVER_INIT_FUNC', '__vaDriverInit_@0@_@1@'.format(va_ver[0], va_ver[1]))
conf.set('HAVE_VA_DRM', 1)        # libva-drm found and <drm_fourcc.h> present
conf.set('HAVE_LOG2F', 1)
conf.set('HAVE_LIBM', 1)
conf.set('STDC_HEADERS', 1)
conf.set_quoted('PACKAGE', 'libva-intel-driver')
conf.set_quoted('PACKAGE_NAME', 'intel_driver')
conf.set_quoted('PACKAGE_VERSION', '2.0.0')
conf.set_quoted('PACKAGE_STRING', 'intel_driver 2.0.0')
conf.set_quoted('PACKAGE_BUGREPORT', 'haihao.xiang@intel.com')
conf.set_quoted('PACKAGE_TARNAME', 'libva-intel-driver')
conf.set_quoted('VERSION', '2.0.0')
configure_file(output : 'config.h', configuration : conf)
inc = include_directories('.', 'src', 'src/vp9hdec')
# --disable-x11 --disable-wayland: no HAVE_VA_X11, media_drv_output_dri.c not built.
common = ['-DHAVE_CONFIG_H', '-DPTHREADS', '-Wall', '-fvisibility=hidden', '-O2', '-g']
vp9 = static_library('vp9hdec', files('src/vp9hdec/decode_hybrid_vp9.cpp',
  'src/vp9hdec/intel_hybrid_hostvld_vp9.cpp', 'src/vp9hdec/intel_hybrid_hostvld_vp9_loopfilter.cpp',
  'src/vp9hdec/intel_hybrid_hostvld_vp9_parser.cpp', 'src/vp9hdec/intel_hybrid_hostvld_vp9_engine.cpp',
  'src/vp9hdec/intel_hybrid_hostvld_vp9_context.cpp', 'src/vp9hdec/intel_hybrid_vp9_kernel_g75.cpp',
  'src/vp9hdec/intel_hybrid_vp9_kernel_g8.cpp', 'src/vp9hdec/intel_hybrid_vp9_kernel_g9.cpp',
  'src/vp9hdec/intel_hybrid_vp9_kernel_g8lp.cpp', 'src/vp9hdec/intel_hybrid_debug_dump.cpp'),
  include_directories : inc, dependencies : deps, pic : true,
  c_args : common + ['-Wno-unused-variable', '-D__linux__', '-DLINUX'],
  cpp_args : common + ['-Wno-unused-variable', '-D__linux__', '-DLINUX', '-fpermissive'])
drv_args = common + ['-DVA_DRIVERS_PATH="' + get_option('va_drivers_path') + '"']
shared_module('hybrid_drv_video', files('src/dso_utils.c', 'src/object_heap.c',
  'src/media_drv_util.c', 'src/media_drv_gpe_utils.c', 'src/media_drv_batchbuffer.c',
  'src/media_drv_common.c', 'src/media_drv_driver.c', 'src/media_drv_encoder.c',
  'src/media_drv_encoder_vp8.c', 'src/media_drv_encoder_vp8_g7.c', 'src/media_drv_hw.c',
  'src/media_drv_hwcmds.c', 'src/media_drv_hwcmds_g8.c', 'src/media_drv_hw_g9.c',
  'src/media_drv_hw_g8.c', 'src/media_drv_hw_g75.c', 'src/media_drv_hw_g7.c',
  'src/media_drv_init.c', 'src/media_drv_kernels.c', 'src/media_drv_kernels_g7.c',
  'src/media_drv_render.c', 'src/media_drv_surface.c', 'src/media_drv_decoder.c',
  'src/media_drv_gen75_render.c', 'src/media_drv_gen8_render.c', 'src/media_drv_gen9_render.c',
  'src/media_drv_hybrid_vp9_common.cpp'),
  name_prefix : '', include_directories : inc, dependencies : deps, link_whole : vp9,
  c_args : drv_args, cpp_args : drv_args + ['-fpermissive'],
  link_args : ['-Wl,--no-undefined'], build_rpath : '', install_rpath : '$ORIGIN/..',
  install : true, install_dir : get_option('libdir') / 'va')
MB
echo "option('va_drivers_path', type : 'string', value : '$KIT/lib/va')" > $B/intel-hybrid-driver/meson_options.txt
mb intel-hybrid-driver
echo "VA_DRIVER_INIT_FUNC=__vaDriverInit_${VAMAJ}_${VAMIN}"

# --- kit ------------------------------------------------------------------------------------
R=$W/hybrid-stage; rm -rf $R; mkdir -p $R/lib/va $R/etc
cp -a $B/cmrt-prefix/lib/libcmrt.so* $R/lib/
cp -a $B/intel-hybrid-driver-prefix/lib/va/hybrid_drv_video.so $R/lib/va/
cp -a $B/cmrt-prefix/etc/cmrt.conf $R/etc/ 2>/dev/null || cp -a $B/cmrt/src/cmrt.conf $R/etc/
x86_64-linux-gnu-strip --strip-debug $R/lib/libcmrt.so.1.1001.0 $R/lib/va/hybrid_drv_video.so
(cd $R && find . -type f | sort | xargs sha256sum) > $W/hybrid.sums

# --- checks ---------------------------------------------------------------------------------
D=$R/lib/va/hybrid_drv_video.so
echo "== NEEDED/RUNPATH hybrid"; x86_64-linux-gnu-readelf -d $D | grep -E 'NEEDED|RUNPATH|RPATH|SONAME'
echo "== NEEDED/SONAME cmrt"; x86_64-linux-gnu-readelf -d $R/lib/libcmrt.so.1.1001.0 | grep -E 'NEEDED|SONAME'
echo "== exported __vaDriverInit"; x86_64-linux-gnu-nm -D --defined-only $D | grep __vaDriverInit || echo "MISSING __vaDriverInit"
echo "== exported dynamic symbols (hybrid)"; x86_64-linux-gnu-nm -D --defined-only $D | awk '{print $3}' | grep -v '^_init$\|^_fini$' | head -20
und() { x86_64-linux-gnu-nm -D --undefined-only "$1" | awk '{print $2}' | sed 's/@.*//' | sort -u; }
defs() { for l in "$@"; do x86_64-linux-gnu-nm -D --defined-only "$l" | awk '{print $3}'; done | sed 's/@.*//' | sort -u; }
CROSS=/usr/x86_64-linux-gnu/lib
SYSL="$CROSS/libc.so.6 $CROSS/libm.so.6 $(ls $CROSS/libstdc++.so.6 $CROSS/libgcc_s.so.1 2>/dev/null) $SR/usr/lib/x86_64-linux-gnu/libdrm.so.2 $SR/usr/lib/x86_64-linux-gnu/libdrm_intel.so.1 $P/lib/libva.so.2"
echo "== hybrid undefined symbols not in libc/libm/libstdc++/libgcc_s/libdrm/libdrm_intel/libva/libcmrt:"
comm -23 <(und $D) <(defs $SYSL $R/lib/libcmrt.so.1.1001.0) | grep -v '^__gmon_start__$\|^_ITM_\|^_Jv_' || echo "(none)"
echo "== cmrt undefined symbols not in libc/libm/libstdc++/libgcc_s/libdrm/libdrm_intel/libva:"
comm -23 <(und $R/lib/libcmrt.so.1.1001.0) <(defs $SYSL) | grep -v '^__gmon_start__$\|^_ITM_\|^_Jv_' || echo "(none)"
echo "== SYSCONFDIR string"; grep -ao '[[:print:]]*kit-hybrid[[:print:]]*' $R/lib/libcmrt.so.1.1001.0 $D | sort -u || true
echo "== kit"; (cd $R && find . | sort); cat $W/hybrid.sums
