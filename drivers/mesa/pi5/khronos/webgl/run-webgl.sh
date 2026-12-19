#!/bin/bash
# Pi/Mac: one WebGL CTS part in official Firefox (private profile) on the private GLES/EGL driver. With
# WAYLAND_DISPLAY set (scripts/with-weston.sh, a private headless Weston) Firefox runs as a Wayland window,
# because --headless never gets WebGL: its gfx probe (glxtest) only tests X11/Wayland. Otherwise --headless.
# Usage: run-webgl.sh <name> <version 1.0.4|2.0.0|probe> [include regex] [timeout s]
# Result text: ~/claude-khronos/logs/webgl/<name>.txt; browser log <name>.log. Run inside the GPU lock.
set -u
K=$HOME/claude-khronos; N=$1; VER=$2; INC=${3:-}; T=${4:-1050}; O=$K/logs/webgl; mkdir -p $O
P=$K/webgl/profile-$N; rm -rf $P; mkdir -p $P; PORT=$((8300 + RANDOM % 600))
cat > $P/user.js <<EOP
user_pref("webgl.force-enabled", true);
user_pref("webgl.disable-fail-if-major-performance-caveat", true);
user_pref("webgl.enable-privileged-extensions", true);
user_pref("gfx.webrender.software", false);
user_pref("browser.shell.checkDefaultBrowser", false);
user_pref("datareporting.policy.dataSubmissionEnabled", false);
user_pref("toolkit.telemetry.enabled", false);
user_pref("app.update.enabled", false);
user_pref("browser.startup.homepage_override.mstone", "ignore");
user_pref("dom.max_script_run_time", 0);
user_pref("dom.disable_beforeunload", true);
EOP
[ -n "${EXTRA_PREFS:-}" ] && printf "%s\n" "$EXTRA_PREFS" >> $P/user.js
rm -f "${O:?}/${N:?}.txt" "${O:?}/${N:?}.txt.fails"
python3 -I $K/webgl/serve.py $K/src/WebGL/sdk/tests $PORT $O/$N.txt & SP=$!
sleep 1
if [ $VER = probe ]; then U="http://127.0.0.1:$PORT/probe"
else EI=$(python3 -I -c "import sys,urllib.parse; print(urllib.parse.quote(sys.argv[1], safe=''))" "$INC")
  U="http://127.0.0.1:$PORT/webgl-conformance-tests.html?version=$VER&run=1&postResults=1&quiet=1${INC:+&include=$EI}"; fi
if [ -n "${WAYLAND_DISPLAY:-}" ]; then MODE="MOZ_ENABLE_WAYLAND=1"; HL=; else MODE="MOZ_HEADLESS=1"; HL=--headless; fi
env $MODE MOZ_CRASHREPORTER_DISABLE=1 MOZ_LOG=${MOZ_LOG:-} setsid $K/firefox/firefox/firefox $HL --no-remote --profile $P "$U" > $O/$N.log 2>&1 & FP=$!
for ((i = 0; i < T; i += 2)); do kill -0 $SP 2>/dev/null || break; sleep 2; done
kill -TERM -$FP 2>/dev/null; sleep 2; kill -KILL -$FP 2>/dev/null; kill $SP 2>/dev/null; wait 2>/dev/null
# The profile (~170 MB of caches) is scratch: drop it unless KEEP_PROFILE=1 (MacBook disk is tight).
[ -n "${KEEP_PROFILE:-}" ] || rm -rf -- "${K:?}/webgl/profile-${N:?}"
if [ -s $O/$N.txt ]; then echo "WEBGL $N done $(grep -E '^(Total|Passed|Failed|Timeout|Skipped)' $O/$N.txt | tr '\n' ' ')"; else echo "WEBGL $N no result (timeout ${T}s)"; fi
