set -e
R=~/Developer/command-build/command-os/work/claude-gl46
cd $R/mesa-main
T=$(mktemp -d /tmp/wt.XXXX); git worktree add -q --detach $T 5040b58; cd $T
c() { git add -A >/dev/null; git -c user.name=l -c user.email=l@l commit -qm "$1"; }
git apply --whitespace=error-all $R/in/Pi5-next.patch
while read p; do [ -z "$p" ] && continue; case $p in 0061*) break;; esac; git apply --whitespace=error-all $R/in/$p; done < $R/in/series-u8
c base60
python3 /tmp/astc_shadow.py $T; python3 /tmp/to_cxx61.py $T; { cat /tmp/0061v2.hdr; echo; git add -A >/dev/null; git diff --cached; } > $R/in/0061-st-astc-hdr-shadow.patch; c v61
python3 /tmp/astc_3d.py $T; { cat /tmp/0062.hdr; echo; git add -A >/dev/null; git diff --cached; } > $R/in/0062-st-astc-3d.patch; c v62
git apply --whitespace=error-all $R/in/0064-glsl-cull-input-layout.patch; c v64
python3 /tmp/gpu_hdr.py $T; { cat /tmp/0065.hdr; echo; git add -A >/dev/null; git diff --cached; } > $R/in/0065-st-astc-hdr-gpu.patch; c v65
python3 /tmp/fbzs.py $T; { cat /tmp/0066.hdr; echo; git add -A >/dev/null; git diff --cached; } > $R/in/0066-v3d-fbfetch-zs.patch; c v66
python3 /tmp/astc_unorm8.py $T; { cat /tmp/0067.hdr; echo; git add -A >/dev/null; git diff --cached; } > $R/in/0067-st-astc-unorm8-gpu.patch; c v67
python3 /tmp/stexp.py $T; { cat /tmp/0068.hdr; echo; git add -A >/dev/null; git diff --cached; } > $R/in/0068-v3d-stencil-export.patch; c v68
python3 /tmp/dclamp.py $T; { cat /tmp/0069.hdr; echo; git add -A >/dev/null; git diff --cached; } > $R/in/0069-v3d-depth-clamp-separate.patch; c v69
git reset -q --hard HEAD~2
python3 /tmp/stx.py $T; { echo "DEBUG ONLY, never in the series: TLB stencil write experiment (ARB_shader_stencil_export)."; echo; git add -A >/dev/null; git diff --cached; } > $R/held/9006-debug-stencil-export.patch
cd $R/mesa-main; git worktree remove --force $T
for s in series-u8stx series-dc; do
  T=$(mktemp -d /tmp/wt.XXXX); git worktree add -q --detach $T 5040b58; cd $T
  git apply --whitespace=error-all $R/in/Pi5-next.patch
  while read p; do [ -z "$p" ] && continue; git apply --whitespace=error-all $R/in/$p; done < $R/in/$s
  echo "$s applies: $(wc -l < $R/in/$s) patches"; cd $R/mesa-main; git worktree remove --force $T
done
