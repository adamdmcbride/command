#!/bin/bash
# Everything that must hold before a change lands. Last line: GATE PASS, or GATE FAIL and what.
cd "$(dirname "$0")" || exit 1
renice 15 $$ >/dev/null; export CARGO_BUILD_JOBS=${CARGO_BUILD_JOBS:-4} # others work on this machine too
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
BAD=()
try() { local NAME=$1; shift; if "$@" >"$T/out" 2>&1; then echo "ok   $NAME"; else echo "BAD  $NAME"; tail -15 "$T/out"; BAD+=("$NAME"); fi; }
fresh() { dist/ces new_game "{\"project\":\"$T/game\",\"name\":\"Gate\"}" && mkdir "$T/game/tests" && cp template/tests/* "$T/game/tests/" && dist/ces check "{\"project\":\"$T/game\"}" &&
  dist/ces play "{\"project\":\"$T/game\",\"headless\":true,\"steps\":[{\"poke\":300}]}"; }
alone() { [[ $(otool -L dist/ces | grep -vE '^dist|/System/|/usr/lib/' | wc -l) -eq 0 ]]; }
light() { [[ $(if command -v xz >/dev/null; then xz -6 -T4 -c dist/ces; else python3 -c "import lzma, sys; sys.stdout.buffer.write(lzma.compress(open(sys.argv[1], \"rb\").read(), preset=6))" dist/ces; fi | wc -c) -lt 40000000 ]]; }
quick() { local S=$(perl -MTime::HiRes=time -e 'print time'); dist/ces check "{\"project\":\"$T/game\"}" && perl -MTime::HiRes=time -e "exit(time-$S > 3)"; }
broken() { printf 'extends Node2D\nfunc _ready():\n\tprint(deg2rad(1))\n' > "$T/game/main.gd"; ! dist/ces check "{\"project\":\"$T/game\"}" >"$T/b" && grep -q deg_to_rad "$T/b"; }
try "tests" cargo test -q --release --offline
# Insert after the full cargo test in studio/gate.sh. Require the macOS host.
bar_host() (
  [[ -n "$T" && -d "$T" ]] || exit 1
  unset CES_TEST_BAR_CHILD
  name=tools::gameplay::bar_play_tests::registered_legacy_play_stops_before_dispatch_but_replay_runs
  RUST_TEST_THREADS=2 cargo test --release --locked --offline --lib "$name" -- --exact --color never --test-threads=2 >"$T/bar-host" 2>&1
  status=$?
  cat "$T/bar-host"
  [[ $status == 0 ]] && grep -Fxq "test $name ... ok" "$T/bar-host" &&
    grep -q '^test result: ok\. 1 passed; 0 failed; 0 ignored;' "$T/bar-host"
)
bar_direct() (
  [[ -n "$T" && -d "$T" ]] || exit 1
  NO_COLOR=1 python3 -IB addons/bar-recoil/test_runner.py -v >"$T/bar-direct" 2>&1
  status=$?
  cat "$T/bar-direct"
  [[ $status == 0 ]] && grep -Fxq OK "$T/bar-direct" &&
    grep -Eq '^test_play_refused_before_session_or_player .*\.\.\. ok$' "$T/bar-direct" &&
    grep -Eq '^test_replay_without_player_checks_native_answers .*\.\.\. ok$' "$T/bar-direct"
)
try "BAR host" bar_host
try "BAR direct" bar_direct
try "tidy" cargo clippy -q --release --offline --all-targets -- -D warnings
try "one copy of each part" tests/parts.sh
try "steady on made-up machines" eval 'clang++ -std=c++20 tests/steady.cpp -o "$T/steady" && "$T/steady"'
try "builds" ./build.sh
try "stands alone" alone
try "download under 40 MB" light
try "new game" fresh
try "checks it within 3 s" quick
try "says what is wrong" broken
page() { dist/ces new_game "{\"project\":\"$T/js\",\"kind\":\"js\"}" && mkdir "$T/js/tests" && cp template/js/tests/* "$T/js/tests/" && dist/ces check "{\"project\":\"$T/js\"}" && dist/ces build "{\"project\":\"$T/js\",\"kind\":\"page\"}" &&
  { printf 'export function step() { nothing(); }\n' > "$T/js/game.js"; ! dist/ces check "{\"project\":\"$T/js\"}" >"$T/b"; } && grep -q game.js "$T/b"; }
try "what a red team broke" tests/attacks.py
try "a model made anew, in a running game" tests/renew.sh
try "JavaScript game, and a page" page
try "same in a browser" tests/web/run.sh
# (graphics/world/tests/all.sh checks Studio One/Vulkan in a window separately)
far() { local PLAY=(dist/ces --headless --fixed-fps 60 --path graphics/world --script res://tests/far.gd); HOME=$T "${PLAY[@]}" && ! HOME=$T "${PLAY[@]}" -- sabotage; }
try "far out it draws less" far
for GAME in examples/*/; do [[ -f $GAME/project.godot ]] && try "${GAME%/}" dist/ces check "{\"project\":\"$PWD/${GAME%/}\"}"; done
if ((${#BAD[@]})); then echo "GATE FAIL: ${BAD[*]}"; exit 1; fi
echo "GATE PASS"
