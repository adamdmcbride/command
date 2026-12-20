#!/bin/bash
# R-0687 Pi: unpack one bundle and start the unattended full run.   start.sh RUN
# Expects ~/claude-perf/full/RUN/in/{prefix.tar.zst,kit-cl.tar.zst?,manifest/}. Builds F/kit (prefix, flat kit/ with
# egl.json for the lanes' probes, icd.json, OpenCL vendor dir, Vulkan loader from ~/cts-combined/bin), the plan, a konsole
# on the live screen following the progress (command-kde-run), and the systemd --user unit claude-perf-chainfull-RUN.
set -euo pipefail
RUN=${1:?}; F=$HOME/claude-perf/full/$RUN; B=$HOME/claude-perf/full/bin; K=$F/kit
test -s "$F/in/prefix.tar.zst"; mkdir -p "$K" "$F/home" "$F/rt"; chmod 700 "$F/rt"
if [ ! -d "$K/lib" ]; then
  t=$(mktemp -d "$F/unpack.XXXX"); tar --zstd -xf "$F/in/prefix.tar.zst" -C "$t"
  p=$(dirname "$(find "$t" -name libvulkan_broadcom.so | head -1)"); mv "$p"/* "$K/lib.tmp" 2>/dev/null || { mkdir "$K/lib.tmp"; mv "$p"/* "$K/lib.tmp"/; }
  mv "$K/lib.tmp" "$K/lib"; rm -rf "$t"
fi
L=$K/lib
echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$L/libEGL_mesa.so.0\"}}" > "$K/egl.json"
echo "{\"file_format_version\":\"1.0.1\",\"ICD\":{\"api_version\":\"1.4.335\",\"library_arch\":\"64\",\"library_path\":\"$L/libvulkan_broadcom.so\"}}" > "$K/icd.json"
mkdir -p "$K/vkloader" "$K/kit" "$K/icd"; ln -sfn "$HOME/cts-combined/bin/libvulkan.so.1" "$K/vkloader/libvulkan.so.1"
for f in "$L"/*.so*; do ln -sfn "$f" "$K/kit/$(basename "$f")"; done; ln -sfn "$L/dri" "$K/kit/dri"; ln -sfn "$L/gbm" "$K/kit/gbm"
cp "$K/egl.json" "$K/kit/egl.json"; cp "$K/icd.json" "$K/kit/icd.json"
if [ -s "$F/in/kit-cl.tar.zst" ] && [ ! -d "$K/kit-cl" ]; then tar --zstd -xf "$F/in/kit-cl.tar.zst" -C "$K"; fi
[ -e "$K/kit-cl/libRusticlOpenCL.so.1" ] && echo "$K/kit-cl/libRusticlOpenCL.so.1" > "$K/icd/rusticl.icd"
(cd "$L" && sha256sum libgallium-*.so libvulkan_broadcom.so libEGL_mesa.so.0* 2>/dev/null | cut -c1-16,65-) > "$F/kit.sha"
[ -s "$F/plan.tsv" ] || python3 -I "$B/plan.py" "$F" | tee "$F/plan.out"
python3 -I "$B/summary.py" "$F" --check-plan
cp -n "$F/in/manifest/"* "$F/" 2>/dev/null || :
{ echo; echo "Pi run start $(date -u +%FT%TZ): kernel $(uname -r); kit $(tr '\n' ' ' < "$F/kit.sha")"; } >> "$F/MANIFEST.txt"
u=claude-perf-chainfull-$RUN
systemctl --user is-active -q "$u" && { echo "already running: $u"; exit 0; }
systemd-run --user --unit="$u" --collect --same-dir --setenv=UNIT="$u" "$B/full-run.sh" "$F"
sleep 3; pid=$(systemctl --user show -p MainPID --value "$u"); touch "$F/progress.log"
"$HOME/claude-perf/tests/show.sh" "$F/progress.log" "$pid" "R-0687 full run $RUN" || :
echo "UNIT $u STATUS $F/STATUS SUMMARY $F/SUMMARY.txt"
