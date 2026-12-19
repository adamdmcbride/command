#!/bin/bash
# Pi (caller holds the GPU lock): dEQP-EGL (coordinator's read-only build ~/claude-perf/deqp-egl, VK-GL-CTS
# opengl-es-cts-3.2.14.1, nullws) on surfaceless against a kit (KIT=kit-f12, or KIT=system for the system driver).
# WL=<wayland socket> runs this lane's Wayland build (~/claude-standards/deqp-eglwl, scripts/build-eglwl.sh) with
# windows instead (results in runs/eglwl-$KIT). Resumable: results go to runs/egl-$KIT/results.txt ("case status"), and each call runs the cases not yet there
# for at most BUDGET seconds (default 1000). A case that crashes the binary is recorded as Crash. Each batch's
# log is kept as batch-*.qpa.gz (the NotSupported reasons). ONLY=<regex> limits the cases.
# SKIP=<regex> drops cases; by default robustness.reset_context.*, which hangs the GPU on purpose and makes kwin
# abort (a V3D reset takes the desktop down). Run those only after the coordinator agrees (SKIP= to include).
P=$HOME/claude-standards; KIT=${KIT:-kit-f12}
if [ -n "${WL:-}" ]; then E=$P/deqp-eglwl; O=$P/runs/eglwl-$KIT${TAG:+-$TAG}; else E=$HOME/claude-perf/deqp-egl; O=$P/runs/egl-$KIT${TAG:+-$TAG}; fi; mkdir -p $O
PL=surfaceless; ST=--deqp-surface-type=pbuffer; [ -n "${WL:-}" ] && { PL=wayland; ST=; }
B=${BUDGET:-1000}; t0=$(date +%s); R=$O/results.txt; touch $R
t=$(mktemp -d /tmp/cstd-egl-XXXX); trap "rm -rf $t" EXIT; mkdir $t/home
V=; if [ $KIT != system ]; then k=$P/$KIT
  ln -s $k/libEGL_mesa.so.0.0.0 $t/libEGL_mesa.so.0; ln -s $k/libgallium-27.0.0-devel.so $t/; ln -s $k/libgbm.so.1.0.0 $t/libgbm.so.1
  printf '{"file_format_version":"1.0.0","ICD":{"library_path":"%s/libEGL_mesa.so.0"}}\n' $t > $t/egl.json
  V="__EGL_VENDOR_LIBRARY_FILENAMES=$t/egl.json LD_LIBRARY_PATH=$t"; fi
while :; do
  [ $(( $(date +%s) - t0 )) -ge $(( B - 30 )) ] && { echo "budget reached"; break; }
  grep "^TEST: " $E/dEQP-EGL-cases.txt | cut -c7- | grep -E "${ONLY:-.}" | grep -vE "${SKIP-\.robustness\.reset_context\.}" | grep -vxFf <(cut -d" " -f1 $R) | head -400 > $t/todo
  [ -s $t/todo ] || { echo "all cases done"; break; }
  rm -f $t/log.qpa
  (cd $E && timeout -k 5 $(( B - ($(date +%s) - t0) + 5 )) env HOME=$t/home MESA_SHADER_CACHE_DISABLE=true ${WL:+WAYLAND_DISPLAY=$WL} EGL_PLATFORM=$PL $V \
     ./deqp-egl --deqp-caselist-file=$t/todo --deqp-log-filename=$t/log.qpa --deqp-log-images=disable \
     --deqp-log-shader-sources=disable --deqp-watchdog=enable $ST > $t/out 2>&1); rc=$?
  [ -e $t/log.qpa ] && gzip -c $t/log.qpa > $O/batch-$(date +%s).qpa.gz
  python3 - $t/log.qpa $R $t/todo $rc <<'PY'
import re,sys
log=open(sys.argv[1],errors="replace").read() if __import__("os").path.exists(sys.argv[1]) else ""
todo=[l.strip() for l in open(sys.argv[3]) if l.strip()]
out=open(sys.argv[2],"a"); done=set()
for m in re.finditer(r'#beginTestCaseResult (\S+)(.*?)(#endTestCaseResult|#terminateTestCaseResult (\S+)|\Z)',log,re.S):
    c=m.group(1); st=re.search(r'StatusCode="(\w+)"',m.group(2))
    if st: s=st.group(1)
    elif m.group(4): s=m.group(4)
    elif sys.argv[4] in ("124","137"): continue  # our budget timeout, not the case: run it again next time
    else: s="Crash"
    out.write(f"{c} {s}\n"); done.add(c)
rest=[c for c in todo if c not in done]
if rest and not done and sys.argv[4] not in ("124","137"): out.write(f"{rest[0]} Crash\n")
PY
done
echo "$(wc -l < $R) of $(grep -c '^TEST: ' $E/dEQP-EGL-cases.txt) cases"; cut -d" " -f2 $R | sort | uniq -c
