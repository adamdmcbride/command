#!/bin/bash
# Pi: (EGL variant of pi-cts-vk.sh) a dEQP-EGL case list on one or more drivers in one lock hold; one deqp-vk run per driver,
# restarted after the last finished case if it crashes. Prints Pass/Fail/NotSupported/other per driver
# and the cases whose result differs from the first driver.
#   pi-cts-vk.sh LIST OUT NAME=KIT|PREFIX ...
set -u
list=$(readlink -f "$1"); out=$2; shift 2; mkdir -p "$out"; out=$(cd "$out" && pwd)
suite=$HOME/claude-perf/deqp-egl
for nv in "$@"; do n=${nv%%=*}; d=${nv#*=}; o=$out/$n; mkdir -p "$o/home"
  lib=$(cd "$d" && pwd); [ -e "$lib/libgallium-27.0.0-devel.so" ] || lib=$lib/lib
  mkdir -p "$o/lib"; ln -sf "$lib"/libEGL_mesa.so.0* "$lib"/libgallium-27.0.0-devel.so "$lib"/libgbm.so.1* "$o/lib/" 2>/dev/null
  [ -e "$o/lib/libEGL_mesa.so.0" ] || ln -sf "$lib/libEGL_mesa.so.0.0.0" "$o/lib/libEGL_mesa.so.0"
  echo "{\"file_format_version\":\"1.0.0\",\"ICD\":{\"library_path\":\"$o/lib/libEGL_mesa.so.0\"}}" > "$o/egl.json"
  cp "$list" "$o/todo"; k=0
  while [ -s "$o/todo" ] && [ $k -lt 20 ]; do
    (cd "$suite" && env HOME=$o/home __EGL_VENDOR_LIBRARY_FILENAMES=$o/egl.json LD_LIBRARY_PATH=$o/lib EGL_PLATFORM=surfaceless MESA_SHADER_CACHE_DISABLE=true \
      timeout 900 ./deqp-egl --deqp-caselist-file="$o/todo" --deqp-log-filename="$o/part-$k.qpa" --deqp-log-images=disable \
      --deqp-log-shader-sources=disable --deqp-watchdog=enable > "$o/part-$k.out" 2>&1)
    python3 -I - "$o" "$k" <<'PY'
import sys, re, glob
o, k = sys.argv[1], sys.argv[2]
res = {}
for f in sorted(glob.glob(o + "/part-*.qpa")):
    cur = None
    for line in open(f, errors="replace"):
        m = re.match(r"#beginTestCaseResult (\S+)", line)
        if m: cur = m.group(1); res[cur] = "Crash"; continue
        m = re.search(r'<Result StatusCode="(\w+)"', line)
        if m and cur: res[cur] = m.group(1); cur = None
todo = [l.strip() for l in open(o + "/todo") if l.strip() and l.strip() not in res]
open(o + "/todo", "w").write("\n".join(todo) + ("\n" if todo else ""))
open(o + "/results.tsv", "w").write("".join(f"{c}\t{r}\n" for c, r in sorted(res.items())))
PY
    k=$((k+1)); done
  echo "CTS $n $(cut -f2 "$o/results.tsv" | sort | uniq -c | awk '{printf "%s=%s ", $2, $1}') left=$(wc -l < "$o/todo") parts=$k"
done | tee "$out/summary.txt"
first=${1%%=*}
for nv in "${@:2}"; do n=${nv%%=*}; echo "DIFF $first vs $n: $(join -t$'\t' "$out/$first/results.tsv" "$out/$n/results.tsv" | awk -F'\t' '$2!=$3' | tee "$out/diff-$n.tsv" | wc -l)"; head -5 "$out/diff-$n.tsv"; done | tee -a "$out/summary.txt"
