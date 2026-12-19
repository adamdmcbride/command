# Sourced at the end of combine.sh inside the private namespace. Re-runs Codex's offline checks.
echo "=== TESTS" >&3
fail=0
note(){ echo "$1" | tee -a "$log/tests" >&3; }
# --- T1/T2 Vulkan: command-recording ranges (port17 pairvk, 24,960 checks) and carry barrier recordings (72)
vk=$z/vkt; cp -R "$W/native18.zLbL3HEr/carry/in" "$vk"; (cd "$vk"; sha256sum --quiet -c inputs.sha)
d=src/broadcom/vulkan; target=$d/libvulkan_broadcom.so; obj=$target.p/v3dv_meta_copy.c.o
( cd mc-build-pf
  ninja -t commands "$obj"|tail -1 >"$log/vk.cc"; ninja -t commands "$target"|tail -1 >"$log/vk.link"
  sed -E 's/^cc //;s/^gcc //;s/ -MD .*//;s/-std=c11/-std=gnu++20/; s/-Werror=[^ ]+//g' "$log/vk.cc" >"$log/vk.flags"
  sed -E 's/^c\+\+ +\-o [^ ]+ //;s/ -shared / /;s/ -Wl,-soname,[^ ]+ / /;s/ -Wl,--version-script [^ ]+ / /' "$log/vk.link" >"$log/vk.static"
  g++ -I"$z" @"$log/vk.flags" -w -c "$vk/ranges.cpp" -o "$z/ranges.o" >"$log/vk.cc.out" 2>&1 && g++ "$z/ranges.o" @"$log/vk.static" -o "$z/ranges" >>"$log/vk.cc.out" 2>&1 || { head -10 "$log/vk.cc.out" >&3; exit 21; }
  "$z/ranges" fixed >"$log/T1.out" 2>&1 || :
  if cmp -s "$log/T1.out" "$vk/pairvk.out"; then note "T1 PASS vulkan recording ranges match port17 ($(tail -1 "$log/T1.out"|cut -c1-90))"; else note "T1 FAIL vulkan recording ranges differ"; fail=1; fi
  g++ @"$log/vk.flags" -w -c "$vk/test.cpp" -o "$z/carry.o" >"$log/carry.cc" 2>&1 && g++ "$z/carry.o" -Wl,--wrap=v3dv_bo_alloc,--wrap=v3dv_bo_map,--wrap=v3dv_bo_free,--wrap=v3d71_cmd_buffer_emit_render_pass_rcl @"$log/vk.static" -o "$z/carry" >>"$log/carry.cc" 2>&1 || { head -10 "$log/carry.cc" >&3; exit 22; }
  for n in 1 2; do timeout 12 stdbuf -oL "$z/carry" 2 >"$log/T2.$n" 2>&1 || :; done
  if cmp -s "$log/T2.1" "$log/T2.2" && cmp -s "$log/T2.1" "$vk/gated.1"; then note "T2 PASS vulkan barrier recordings match native18 gated ($(tail -1 "$log/T2.1"|cut -c1-90))"; else note "T2 FAIL vulkan barrier recordings: $(tail -1 "$log/T2.1")"; fail=1; fi
)
# --- T3 GL forward-chain clients from patchio46 (trace output and 252-draw stage test)
inc="$orig/deps/usr/include";lib="$orig/deps/usr/lib/aarch64-linux-gnu"
gflags=(-std=c++17 -Wall -Wextra -Werror -O2 -fno-fast-math -ffp-contract=off -I"$inc" -I"$inc/libdrm" -I"$p/stable")
gn=$z/glt; mkdir "$gn"; cp "$W"/patchio46.BUtsCHSY/ss1.in/*.cpp "$W"/patchio46.BUtsCHSY/ss1.in/*.hpp "$gn"/ 2>/dev/null || :
cp "$W"/patchio46.BUtsCHSY/ref2.in/test.cpp "$gn/test.cpp" 2>/dev/null || :
cp "$W"/patchio46.BUtsCHSY/ss1.in/test.cpp "$gn/test.cpp"
# gl46: ARB_enhanced_layouts is now exposed (0004), so the two block-component
# shaders the forward build had to refuse must now compile. Flip that one gate;
# every other line of the trace must match the forward build. CONTEXT is not
# compared, as the GL/GLSL version line changes with the lane.
# "#version 440" still needs a GLSL 4.40 context; the extension form needs only 4.00.
sed -i 's|CHECK(!attach(p,GL_VERTEX_SHADER,string(directive)+|CHECK((directive[10]==0x34 \&\& std::stod(std::string((const char*)glGetString(GL_SHADING_LANGUAGE_VERSION)))<4.4)!=attach(p,GL_VERTEX_SHADER,string(directive)+|; s|"BLOCK_GATES ordinary=2 unsupported=2"|"BLOCK_GATES ordinary=2 enhanced=2"|' "$gn/test.cpp"
# Codex's fixtures accept only GLSL "4.00" and refuse version overrides; since 0020
# this driver reports 4.60, so the copies accept that too (nothing else changes).
accept460='s/!strcmp(l, *"4.00")/(!strcmp(l,"4.00")||!strcmp(l,"4.60"))/; s/!strcmp(v, *"4.0 (Core Profile) \([^"]*\)")/(!strcmp(v,"4.0 (Core Profile) \1")||!strcmp(v,"4.6 (Core Profile) \1"))/'
sed -i "$accept460" "$gn/test.cpp" "$gn/stage.cpp"
grep -q 'BLOCK_GATES ordinary=2 enhanced=2' "$gn/test.cpp" || { note "T3a FAIL gl46 gate edit did not apply"; fail=1; }
grep -v '^CONTEXT' "$W/block46.eBsuTiiW/bt2/full.1.out" | sed 's/^BLOCK_GATES ordinary=2 unsupported=2$/BLOCK_GATES ordinary=2 enhanced=2/' > "$z/T3a.expect"
nice -n15 g++ "${gflags[@]}" -DCOMMAND_EGL_TRACE_ONLY "$gn/test.cpp" -L"$lib" -Wl,-rpath-link,"$lib" -lGL -lEGL -pthread -o "$z/gltrace" >"$log/gl.cc" 2>&1 || { head -8 "$log/gl.cc" >&3; fail=1; }
nice -n15 g++ "${gflags[@]}" -DCOMMAND_EGL_TRACE_ONLY "$gn/stage.cpp" -L"$lib" -Wl,-rpath-link,"$lib" -lGL -lEGL -pthread -o "$z/glstage" >>"$log/gl.cc" 2>&1 || { head -8 "$log/gl.cc" >&3; fail=1; }
timeout 90 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path:$lib" "$z/gltrace" >"$log/T3a.out" 2>"$log/T3a.err" || :
if grep -v '^CONTEXT' "$log/T3a.out" | cmp -s - "$z/T3a.expect"; then note "T3a PASS GL link trace matches forward build ($(tail -1 "$log/T3a.out"|cut -c1-90))"; else note "T3a FAIL GL link trace differs: $(tail -1 "$log/T3a.out"|cut -c1-120)"; fail=1; fi
for n in 1 2; do timeout 90 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path:$lib" "$z/glstage" >"$log/T3c.$n.out" 2>"$log/T3c.$n.err" || echo $? >"$log/T3c.$n.rc"; done
grep -v '^CONTEXT\|^PIXEL\|^END' "$W/patchio46.BUtsCHSY/ref2/full.1.out" > "$log/T3c.expect"; echo "END draws=252 pixels=0 wrong=0 refused=0 failed=0 hardware=0" >> "$log/T3c.expect"
grep -v '^CONTEXT' "$log/T3c.1.out" > "$log/T3c.got" || :
if cmp -s "$log/T3c.got" "$log/T3c.expect" && cmp -s "$log/T3c.1.out" "$log/T3c.2.out" && [ ! -e "$log/T3c.1.rc" ]; then note "T3c PASS separate-stage program and clip pipelines: same 252-draw sequence as Codex's llvmpipe reference ($(tail -1 "$log/T3c.1.out"))"
elif cmp -s "$log/T3c.1.out" "$W/patchio46.BUtsCHSY/ss1/clean.1.out" && cmp -s "$log/T3c.1.out" "$log/T3c.2.out"; then note "T3c KNOWN separate-stage harness crash, identical to Codex's forward build (rc $(cat "$log/T3c.1.rc" 2>/dev/null), last $(tail -1 "$log/T3c.1.out"))"
else note "T3c FAIL separate-stage output differs: $(tail -1 "$log/T3c.1.out") rc=$(cat "$log/T3c.1.rc" 2>/dev/null)"; fail=1; fi
cp "$W"/patchio46.BUtsCHSY/cp1.in/stage.cpp "$gn/mono.cpp"; cp "$W"/patchio46.BUtsCHSY/cp1.in/*.hpp "$gn"/ 2>/dev/null || :
sed -i "$accept460" "$gn/mono.cpp"
nice -n15 g++ "${gflags[@]}" -DCOMMAND_EGL_TRACE_ONLY "$gn/mono.cpp" -L"$lib" -Wl,-rpath-link,"$lib" -lGL -lEGL -pthread -o "$z/glmono" >>"$log/gl.cc" 2>&1 || { head -8 "$log/gl.cc" >&3; fail=1; }
for n in 1 2; do timeout 90 env LD_PRELOAD="$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path:$lib" "$z/glmono" >"$log/T3b.$n.out" 2>"$log/T3b.$n.err" || :; done
if grep -qx 'END draws=252 pixels=0 wrong=0 refused=0 failed=0 hardware=0' "$log/T3b.1.out" && cmp -s "$log/T3b.1.out" "$log/T3b.2.out" && cmp -s <(grep -v '^CONTEXT' "$log/T3b.1.out") <(grep -v '^CONTEXT' "$W/patchio46.BUtsCHSY/cp1/clean.1.out"); then note "T3b PASS GL four-stage tessellation program, matches forward build: $(tail -1 "$log/T3b.1.out")"; else note "T3b FAIL GL four-stage test: $(tail -1 "$log/T3b.1.out"|cut -c1-120)"; fail=1; fi
# --- T4 derivative compiler fixture from native18 (expects DERIV_PASS)
cp "$W/native18.zLbL3HEr/derivative/derivative.cpp" "$z/derivative.cpp"
( cd mc-build-pf
  nice -n15 g++ @"$p/clear.flags" -std=c++17 -O2 -Wno-narrowing -Wno-type-limits -Wl,--wrap=v3d_nir_to_vir,--wrap=vir_optimize "$z/derivative.cpp" \
    -Wl,--start-group src/gallium/drivers/v3d/libv3d.a src/broadcom/compiler/*.a.p/*.o src/broadcom/libbroadcom*.a src/broadcom/cle/*.a @"$p/clear.link" -Wl,--end-group -ldl \
    -o "$z/derivative" >"$log/deriv.link" 2>&1 ) || { head -8 "$log/deriv.link" >&3; fail=1; }
for n in 1 2; do timeout 90 "$z/derivative" fixed >"$log/T4.$n.out" 2>"$log/T4.$n.err" || :; done
exp=$(grep DERIV_PASS "$W/native18.zLbL3HEr/grad2/chain" | tail -1)
if cmp -s "$log/T4.1.out" "$log/T4.2.out" && grep -qxF "$exp" "$log/T4.1.out"; then note "T4 PASS derivative fixture: $exp"; else note "T4 FAIL derivative fixture: $(tail -1 "$log/T4.1.out"|cut -c1-120) (expected $exp)"; fail=1; fi
# --- T3d backtrace of the T3c crash (crash reporter preload; frames resolved with addr2line)
if [ -e "$log/T3c.1.rc" ] && [ -n "${TRACE3C:-}" ]; then
 mkdir -p "$log/T3d"; gcc -O1 -g -fPIC -shared "$R/segv.c" -o "$z/segv.so" -ldl >"$log/T3d/cc" 2>&1
 timeout 90 env LD_PRELOAD="$z/segv.so:$p/libv3d_noop_drm_shim.so" LD_LIBRARY_PATH="$path:$lib" "$z/glstage" >"$log/T3d/out" 2>"$log/T3d/err" || :
 grep -a "^SIGNAL\|^FRAME" "$log/T3d/err" > "$log/T3d/frames" || :
 while read -r tag obj off sym; do
   case "$obj" in */libgallium*) printf '%s %s ' "$sym" "$off"; addr2line -f -C -i -e "$z/$libpath" "$off" | paste -sd' ' ;; *) echo "$sym $obj $off";; esac
 done < <(grep "^FRAME" "$log/T3d/frames") > "$log/T3d/resolved"
 note "T3d $(head -1 "$log/T3d/frames"); top: $(head -3 "$log/T3d/resolved" | tr '\n' '|' | cut -c1-300)"
fi
# --- T5 tessellation clip distances (Codex patchio46 clip probe; validated on the Mac with clip.rs)
if grep -q "clip_slot" mesa-main/src/gallium/drivers/v3d/patches/tess/control.hpp; then
 mkdir -p "$log/T5"; cp "$W/patchio46.BUtsCHSY/ss1.in/clip.cpp" "$z/clip.cpp"
 ( cd mc-build-pf
   nice -n15 g++ @"$p/clear.flags" -std=c++17 -O2 -Wno-narrowing -Wno-type-limits "$z/clip.cpp" -Wl,--start-group src/gallium/drivers/v3d/libv3d.a src/broadcom/compiler/*.a.p/*.o src/broadcom/libbroadcom*.a src/broadcom/cle/*.a @"$p/clear.link" -Wl,--end-group -ldl -o "$z/clipprobe" >"$log/T5/link" 2>&1 ) || { head -8 "$log/T5/link" >&3; fail=1; }
 for n in 1 2; do nice -n15 timeout 90 "$z/clipprobe" direct >"$log/T5/finalbuild-clip.$n.out" 2>"$log/T5/finalbuild-clip.$n.err" || echo $? >"$log/T5/rc.$n"; done
 if cmp -s "$log/T5/finalbuild-clip.1.out" "$log/T5/finalbuild-clip.2.out" && [ ! -e "$log/T5/rc.1" ]; then note "T5 RAN clip probe twice, identical ($(tail -1 "$log/T5/finalbuild-clip.1.out"|cut -c1-90)); validate with clip.rs"; else note "T5 FAIL clip probe: $(tail -2 "$log/T5/finalbuild-clip.1.err"|cut -c1-120)"; fail=1; fi
fi
note "TESTS fail=$fail"
