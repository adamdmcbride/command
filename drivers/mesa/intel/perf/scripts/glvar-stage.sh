#!/bin/bash
# glvar-stage.sh VARIANT... (M3): copy pgo-gl/kit-gl-<v> from the M5 to the MacBook as kits/kit-gl<v> in the
# lib64 layout drv_env expects (lib64/{*.so,dri,gbm}, egl.json); glb = the R-0687 bundle's own kit/gl.
set -eu; MAC=(ssh -F $HOME/.ssh/command_mbp.conf command-mbp); S=$(mktemp -d /private/tmp/claude-501/s/452722004588/scratchpad/glst.XXXX)
EGL='{"file_format_version":"1.0.0","ICD":{"library_path":"libEGL_mesa.so.0"}}'
for v in "$@"; do
  if [ $v = b ]; then
    "${MAC[@]}" "set -e; k=~/claude-intel-perf/kits/kit-glb; rm -rf \$k; mkdir -p \$k; cp -a ~/command-hardware-test/bundle/20261219b-r0687/kit/gl/lib \$k/lib64; echo '$EGL' > \$k/egl.json; cd \$k && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS; du -sh \$k"
    continue; fi
  rm -rf $S/k; mkdir -p $S/k
  ssh m5 "tar -C ~/Developer/command-build/command-os/work/claude-intel-perf/pgo-gl/kit-gl-$v/gl -cf - lib" | tar -C $S/k -xf - 2>/dev/null
  mv $S/k/lib $S/k/lib64; echo "$EGL" > $S/k/egl.json; (cd $S/k && find . -type f ! -name SHA256SUMS | sort | xargs shasum -a 256 > SHA256SUMS)
  "${MAC[@]}" "rm -rf ~/claude-intel-perf/kits/kit-gl$v"; COPYFILE_DISABLE=1 tar --no-xattrs -C $S -cf - k | "${MAC[@]}" "cd ~/claude-intel-perf/kits && mkdir -p .st-$v && tar -C .st-$v -xf - && mv .st-$v/k kit-gl$v && rmdir .st-$v && cd kit-gl$v && sha256sum -c --quiet SHA256SUMS && cp -a ../kit-glb/lib64/libexpat.so.1 lib64/ 2>/dev/null; find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS; du -sh ."  # same libexpat as the bundle GL kit
done; rm -rf $S
