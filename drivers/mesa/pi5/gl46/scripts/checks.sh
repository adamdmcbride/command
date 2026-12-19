# Sourced by build.sh inside the guest namespace after tests.sh: gl46 lane checks under the
# no-device shim. Builds tests/probe.c, runs it (no pixels) with a GL 4.5 override so the
# 4.5 shaders compile, link and draw through the real compiler. Results in $log/gl46.
mkdir -p "$log/gl46"
gcc -O1 -Wall -Werror -I"$inc" "$R/probe.c" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -lm -o "$z/probe" 2>"$log/gl46/probe.cc" || { head -5 "$log/gl46/probe.cc" >&3; }
cp "$z/probe" "$log/out/probe" 2>/dev/null || :
gcc -O1 -Wall -Werror -I"$inc" "$R/probe16k.c" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -lm -o "$z/probe16k" 2>>"$log/gl46/probe.cc" && cp "$z/probe16k" "$log/out/probe16k" || note "G1 FAIL probe16k does not build"
gcc -O1 -Wall -Werror -I"$inc" "$R/stageprobe.c" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -o "$z/stageprobe" 2>>"$log/gl46/probe.cc" && cp "$z/stageprobe" "$log/out/stageprobe" || note "G1 FAIL stageprobe does not build"
gcc -O1 -Wall -Werror -I"$inc" "$R/shaderops.c" -L"$dl" -Wl,-rpath-link,"$dl" -lGL -lEGL -o "$z/shaderops" 2>>"$log/gl46/probe.cc" && cp "$z/shaderops" "$log/out/shaderops" || note "G1 FAIL shaderops does not build"
PROBE_NOGPU=1 timeout 120 "$shim" "$z/shaderops" >"$log/gl46/shaderops.out" 2>&1 || echo "rc=$?" >> "$log/gl46/shaderops.out"
note "G1 shaderops (compile/link only): $(grep -h '^CASE\|^SKIP\|^END\|rc=' "$log/gl46/shaderops.out" | tr '\n' ' ' | cut -c1-1200)"
for n in 1 2; do
 PROBE_NOGPU=1 MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450 timeout 120 "$shim" "$z/probe" >"$log/gl46/probe.$n.out" 2>"$log/gl46/probe.$n.err" || echo "rc=$?" >> "$log/gl46/probe.$n.out"
done
if cmp -s "$log/gl46/probe.1.out" "$log/gl46/probe.2.out" && grep -q '^END .*failed=0' "$log/gl46/probe.1.out"; then
 note "G1 PASS gl46 probe compiles, links and draws every program: $(tail -1 "$log/gl46/probe.1.out")"
else note "G1 FAIL gl46 probe: $(grep -m3 'FAIL\|rc=' "$log/gl46/probe.1.out" | tr '\n' ' ' | cut -c1-200)"; fi
# G2 (timing only, not gating): fp64 builtin compile + first draw under the shim
if test "${NOG2:-0}" != 1; then
: > "$log/gl46/fp64time.out"
for c in determinant_dmat4 inverse_dmat3 inverse_dmat4 inversesqrt_dvec4 refract_dvec4 sqrt_dvec3 sqrt_dvec4 mix_dvec4; do
 FP64ONLY=$c PROBE_NOGPU=1 python3 -c '
import resource, subprocess, sys
rc = subprocess.call(sys.argv[2:], stdout=open(sys.argv[1], "a"), stderr=subprocess.STDOUT)
print("RSS", sys.argv[1].split("/")[-1], rc, resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss // 1024, "MB")
' "$log/gl46/fp64time.out" timeout "${G2_LIMIT:-240}" "$shim" "$z/probe" fp64time >> "$log/gl46/fp64rss.out" 2>&1
 grep -q "^TIME fp64time.$c " "$log/gl46/fp64time.out" || echo "TIME fp64time.$c rc=limit (${G2_LIMIT:-240} s)" >> "$log/gl46/fp64time.out"
 sed -i "\$s/fp64time.out/$c/" "$log/gl46/fp64rss.out"
done
note "G2 fp64 compile times: $(grep -h '^TIME\|rc=' "$log/gl46/fp64time.out" | sed 's/fp64time\.//' | awk '{print $2"="$4}' | tr '\n' ' ' | cut -c1-300)"
note "G2 peak memory (MB): $(awk '{print $2"="$4}' "$log/gl46/fp64rss.out" | tr '\n' ' ')"
fi
# G3 (optional, PROFILE=<fp64time case>): sample where compile time goes (sigprof.c)
if test -n "${PROFILE:-}"; then
 gcc -O1 -shared -fPIC "$R/sigprof.c" -o "$z/sigprof.so" 2>"$log/gl46/sigprof.cc" || note "G3 FAIL sigprof does not build"
 # the wrapper's own LD_PRELOAD wins, so put both libraries in one list
 sed "s|LD_PRELOAD=\"|LD_PRELOAD=\"$z/sigprof.so:|" "$z/shim" > "$z/shimprof"; chmod +x "$z/shimprof"
 FP64ONLY="$PROFILE" SIGPROF_OUT="$log/gl46/prof.raw" PROBE_NOGPU=1 timeout "${G3_LIMIT:-600}" "$z/shimprof" "$z/probe" fp64time >"$log/gl46/prof.out" 2>&1 || echo "rc=$?" >> "$log/gl46/prof.out"
 python3 "$R/sigprof-report.py" "$log/gl46/prof.raw" 60 >"$log/gl46/prof.txt" 2>&1 || :
 note "G3 profile $PROFILE: $(grep -h '^TIME' "$log/gl46/prof.out" | cut -c1-120) $(head -1 "$log/gl46/prof.txt")"
fi
# G4: generated code of every probe program (V3D_DEBUG=shaderdb: instruction, thread,
# spill and fill counts per shader), sorted. Compare with the previous build's
# shaderdb.txt: compiler speedups must leave it identical.
V3D_DEBUG=shaderdb PROBE_NOGPU=1 MESA_GL_VERSION_OVERRIDE=4.5 MESA_GLSL_VERSION_OVERRIDE=450 timeout 300 "$shim" "$z/probe" >/dev/null 2>"$log/gl46/shaderdb.raw" || :
FP64ONLY=determinant_dmat4 V3D_DEBUG=shaderdb PROBE_NOGPU=1 timeout 300 "$shim" "$z/probe" fp64time >/dev/null 2>>"$log/gl46/shaderdb.raw" || :
grep -i 'instructions\|threads\|spill' "$log/gl46/shaderdb.raw" | sed 's/^.*MESA: info: //; s/^.*SHADER-DB-[^ ]* - //' | sort > "$log/gl46/shaderdb.txt"
note "G4 shaderdb $(wc -l < "$log/gl46/shaderdb.txt") lines, sha $(sha256sum "$log/gl46/shaderdb.txt" | cut -c1-12)"
# G5 (optional): CTS case lists under the shim run after the build with scripts/cts-shim.sh.
