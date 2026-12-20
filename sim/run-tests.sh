#!/usr/bin/env bash
# Builds and tests the native simulation:
#   1. core unit tests (headless C++)
#   2. the same scenario through the standalone runner twice (must be identical)
#   3. the same scenario through the Godot binding (state hash must match 2)
#   4. the Godot adapter, the client controller and menu tests, and the real
#      client and menu running on the native backend
# A checkout without the exported data, the native libraries, godot-cpp or Godot fails at
# once (scripts/check-test-setup.sh; RT-3: such a run skipped its real tests and looked
# green); COMMAND_TESTS_ALLOW_MISSING=1 runs it anyway, steps 3 and 4 then skipped with a
# notice, and every skipped Godot test is counted and named in the summary.
set -Eeuo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
source "$ROOT/scripts/godot-bin.sh"
GODOT_BIN="$(godot_find || true)"
GODOT_CPP_DIR="${GODOT_CPP_DIR:-$ROOT/tmp/godot-cpp}"
SCENARIO="$ROOT/sim/scenarios/flat_smoke.json"
scripts/check-test-setup.sh || { echo "BARSIM_SUITE_SETUP_FAIL (above)" >&2; exit 1; }
# Skips are counted, not taken for passes (RT-3): a part or Godot test that skipped is named
# in the summary at the end; if every Godot test that could skip skipped, the run fails.
source "$ROOT/scripts/test-skips.sh"
# (a .godot cloned from another checkout may list an extension that is not in this project:
# scripts/prune-extension-list.py)
python3 -I scripts/prune-extension-list.py godot

cmake -S sim -B sim/build.nosync -G Ninja >/dev/null
BUILD_OUT="$(cmake --build sim/build.nosync 2>&1)" || { echo "$BUILD_OUT" | grep -E 'error|FAILED|^NEW |^UNPLACED |LAYER_CHECK' >&2; echo "BARSIM_BUILD_FAIL sim/build.nosync" >&2; exit 1; }
sim/build.nosync/barsim_tests | tail -1
# 0 A.D. compatibility, part one (ZAD-1, docs/ZEROAD_COMPAT.md): templates, fixed point, mod files, replays
sim/build.nosync/zeroad_tests | tail -1
# the layering of sim/ (the build checks it too; tests/layer_rules.json), the
# checker's and the corpus runner's planted faults, then every third recording of
# each kind in four modes at 1 and 4 threads against tests/corpus/manifest.json
# (gate G-self; all of them: sim/tests/corpus_run.py without --quick). Without
# the recordings (tmp/sim-oracle) the last two print ..._SKIPPED, listed as skipped parts in
# the summary; COMMAND_TESTS_REQUIRE_CORPUS=1 makes a missing corpus a failure.
python3 -I sim/tests/layer_check.py | tail -1
SELFTEST_OUT="$(python3 -I sim/tests/corpus_selftest.py)" || { echo "$SELFTEST_OUT" >&2; exit 1; }
echo "$SELFTEST_OUT"
if grep -q CORPUS_SELFTEST_SKIPPED <<<"$SELFTEST_OUT"; then suite_part_skipped corpus_selftest "$(grep CORPUS_SELFTEST_SKIPPED <<<"$SELFTEST_OUT" | head -1)"; fi
# the desync report comparison (R-0412 item 18; sections only since c2b3d0549)
python3 -I sim/tools/test_desync_compare.py 2>&1 | tail -1
# the oracle comparison's RNG gate and the PvE comparison's own checks (WP-CX-7, from
# Codex; the PvE gate itself, sim/oracle/test_pve_readiness.py, fails until the PvE
# recordings match: docs/PVE_READINESS.md)
(cd sim/oracle && python3 -I test_rng_gate.py 2>&1 | tail -1 && python3 -I test_pve_comparison.py 2>&1 | tail -1 && python3 -I test_safe_output.py 2>&1 | tail -1)
CORPUS_OUT="$(python3 -I sim/tests/corpus_run.py --quick)" || { grep -v '^OK' <<<"$CORPUS_OUT" >&2; echo "BARSIM_CORPUS_FAIL" >&2; exit 1; }
tail -1 <<<"$CORPUS_OUT"
if grep -q CORPUS_RUN_SKIPPED <<<"$CORPUS_OUT"; then suite_part_skipped corpus "$(grep CORPUS_RUN_SKIPPED <<<"$CORPUS_OUT" | head -1)"; fi
# unit tags (WP-PA-15); with sim/data.nosync, BAR's data and its variants
# resolve to the named build lists and category masks (TAGS_EQUIVALENCE lines)
TAG_DIRS=()
for d in sim/data.nosync sim/data.nosync/variants/*; do [[ -f "$d/defs.json" ]] && TAG_DIRS+=("$d"); done
sim/build.nosync/barsim_tags_tests ${TAG_DIRS[@]+"${TAG_DIRS[@]}"} | grep -E '^FAIL|^TAGS_EQUIVALENCE|^BARSIM_TAGS'
# Command's fair AI against SimpleAI: the same hashes at 1 and 4 threads, a whole economy and an attack (AI-FAIR)
python3 -I sim/tests/fair_ai_check.py
# the frame's systems: their order and declarations (tests/data/systems.txt)
sim/build.nosync/barsim_systems_tests sim/tests/data/systems.txt | tail -1
# the hash chain of Recoil's sync checksum
sim/build.nosync/barsim_sync_writes_tests | tail -1
# every field the state hash says is the one the sources have (tests/state_hash_fields.inc)
python3 -I sim/tests/state_hash_fields.py --check
# threads, views and what makes a step cheap
sim/build.nosync/barsim_lowend_tests | tail -1
# shared paths for groups (an option)
sim/build.nosync/barsim_group_path_tests | tail -1
# what a snapshot says, made on the step's thread
sim/build.nosync/barsim_published_tests | tail -1
# what a machine says about heat, power and memory
sim/build.nosync/machine_state_tests | tail -1
[[ ! -x sim/build.nosync/apple_device_tests ]] || sim/build.nosync/apple_device_tests | tail -1
# the COB unit-script engine; its BAR-data part prints ..._SKIPPED without
# sim/data.nosync (see sim/oracle/export_scripts.py)
sim/build.nosync/barsim_cob_tests sim/data.nosync | grep -E '^FAIL|_SKIPPED|^BARSIM_COB_TESTS'
# the Lua VM (Recoil's fork: numerics against values recorded from Recoil) and
# the Lua host that runs BAR's own gadgets; its BAR-data parts print
# ..._SKIPPED without sim/data.nosync (sim/oracle/export_lua_vfs.py,
# sim/lua/oracle/run_lua_oracle.py defs)
sim/build.nosync/barsim_lua_tests sim/data.nosync sim/tests/lua_numerics_command_engine.tsv | grep -E '^FAIL|_SKIPPED|^BARSIM_LUA'

# what a match password is proved with: the draft's and RFCs' vectors, an
# independent reference, a fuzz; without libsodium's source (sim/net_crypto) it is
# left out and the game has no passwords
BUILD_OUT="$(cmake -S sim/net_crypto -B sim/build-net-crypto.nosync -G Ninja 2>&1 && cmake --build sim/build-net-crypto.nosync 2>&1)" || { echo "$BUILD_OUT" | grep -E 'rror|FAILED' >&2; echo "BARSIM_BUILD_FAIL sim/build-net-crypto.nosync" >&2; exit 1; }
if grep -q 'libsodium 1.0.22 is not in' <<<"$BUILD_OUT" || [[ ! -x sim/build-net-crypto.nosync/net_crypto_tests ]]; then
	echo "NET_CRYPTO_TESTS_SKIPPED no_libsodium"
else
	sim/build-net-crypto.nosync/net_crypto_tests | tail -1
	python3 -I sim/net_crypto/tests/cpace_reference.py sim/build-net-crypto.nosync/net_crypto_tests 200
fi

# the add-ons vendored in godot/addons (Sky3D R-0387, GodotOceanWaves R-0394): exactly the
# files of their manifests
python3 -I tools/vendor/vendor_manifest.py --check || { echo "VENDOR_MANIFEST_FAIL" >&2; exit 1; }

# the internet transport without Godot (127.0.0.1 only): descriptions, connections,
# who is not whom he says, floods, bad lines, relays, port mapping against a router
# made up there; left out without its sources (sim/net_rtc)
BUILD_OUT="$(cmake -S sim/net_rtc -B sim/build-net-rtc.nosync -G Ninja 2>&1 && cmake --build sim/build-net-rtc.nosync 2>&1)" || { echo "$BUILD_OUT" | grep -E 'rror|FAILED' >&2; echo "BARSIM_BUILD_FAIL sim/build-net-rtc.nosync" >&2; exit 1; }
if grep -q "libdatachannel's sources are not in" <<<"$BUILD_OUT" || [[ ! -x sim/build-net-rtc.nosync/net_rtc_tests ]]; then
	echo "NET_RTC_TESTS_SKIPPED no_sources"
else
	NET_RTC_OUT="$(sim/build-net-rtc.nosync/net_rtc_tests)" || { echo "$NET_RTC_OUT" >&2; exit 1; }
	tail -1 <<<"$NET_RTC_OUT"
fi

# the vendors' upscalers (FSR 3/4, XeSS, DLSS through its adapter) against stand-ins of
# their files: loading, what is handed over, failures, letting go (sim/upscale_native)
BUILD_OUT="$(cmake -S sim/upscale_native -B sim/build-upscale.nosync -G Ninja 2>&1 && cmake --build sim/build-upscale.nosync 2>&1)" || { echo "$BUILD_OUT" | grep -E 'rror|FAILED' >&2; echo "BARSIM_BUILD_FAIL sim/build-upscale.nosync" >&2; exit 1; }
sim/build-upscale.nosync/upscale_test sim/build-upscale.nosync | tail -1

HASH_A="$(sim/build.nosync/barsim_run "$SCENARIO" | tail -1 | sed -E 's/.*"hash":"([0-9a-f]+)".*/\1/')"
HASH_B="$(sim/build.nosync/barsim_run "$SCENARIO" | tail -1 | sed -E 's/.*"hash":"([0-9a-f]+)".*/\1/')"
if [[ -z "$HASH_A" || "$HASH_A" != "$HASH_B" ]]; then
	echo "BARSIM_RUNNER_FAIL repeat runs differ: $HASH_A vs $HASH_B" >&2
	exit 1
else
	echo "BARSIM_RUNNER_PASS repeatable=1 final_hash=$HASH_A"
fi

if [[ ! -x "$GODOT_BIN" || ! -f "$GODOT_CPP_DIR/CMakeLists.txt" ]]; then
	echo "BARSIM_GODOT_NATIVE_TEST_SKIPPED godot_or_godot_cpp_missing"
	[[ "${COMMAND_TESTS_ALLOW_MISSING:-0}" == 1 ]] || { echo "BARSIM_SUITE_SETUP_FAIL godot_or_godot_cpp_missing" >&2; exit 1; }
	suite_part_skipped godot "BARSIM_GODOT_NATIVE_TEST_SKIPPED godot_or_godot_cpp_missing (steps 3 and 4)"
	godot_skips_summary || true
	exit 0
fi
cmake -S sim/godot -B sim/build-godot.nosync -G Ninja -DGODOT_CPP_DIR="$GODOT_CPP_DIR" >/dev/null
BUILD_OUT="$(cmake --build sim/build-godot.nosync 2>&1)" || { echo "$BUILD_OUT" | grep -E 'error|FAILED' >&2; echo "BARSIM_BUILD_FAIL sim/build-godot.nosync" >&2; exit 1; }
[[ -e godot/bin/libbarsim_gdextension.dylib || -e godot/bin/libbarsim_gdextension.so ]] || { echo "BARSIM_BUILD_FAIL no godot/bin/libbarsim_gdextension after the build" >&2; exit 1; }
# the Godot tests run in a throwaway HOME, never the owner's, with the maps' cache (8.5 GB made
# anew in each fresh HOME before) cloned in from the shared seed (scripts/throwaway-home.sh):
# HOME the owner's -> a new one, removed at the end; a caller's own throwaway HOME gets the seed
export GODOT_BIN
source "$ROOT/scripts/throwaway-home.sh"
throwaway_home_enter || exit 78
LOG="$(mktemp -t barsim-godot)"
# Every Godot test runs under a time limit (GODOT_TEST_LIMIT_S, 20 minutes by
# default): a script error in a --script test stops its coroutine but not Godot,
# which then idles for ever (PA-WP15, 2026-11-29: 9 h in one shared slot). On the
# limit SIGALRM ends it (exit 142) and the test fails with ..._TIMEOUT.
GODOT_TEST_LIMIT_S="${GODOT_TEST_LIMIT_S:-1200}"
limited() { perl -e 'alarm shift; exec @ARGV or die "exec: $!"' "$GODOT_TEST_LIMIT_S" "$@"; }
timed_out() { (( $1 == 142 )) && echo "BARSIM_GODOT_TEST_TIMEOUT script=$2 limit=${GODOT_TEST_LIMIT_S}s" >&2; return 0; }
# A failing test's whole output is kept (FLAKE-1: a one-off failure's log was gone, only
# its matching lines cut to 600 characters were left): copied to
# COMMAND_TEST_FAILURE_DIR (_recovery/test-failures of this checkout), at most
# 2 x 8 MB of it (its beginning and its end), the newest 30 such logs kept.
keep_failed_log() {
	local dir="${COMMAND_TEST_FAILURE_DIR:-$ROOT/_recovery/test-failures}" name kept size
	mkdir -p "$dir" || return 0
	name="$(basename "$1" .gd)"
	kept="$dir/$(date +%Y%m%d-%H%M%S)-$$-$name.log"
	size="$(wc -c <"$LOG" | tr -d ' ')"
	if (( size <= 16 << 20 )); then
		cp "$LOG" "$kept"
	else
		{ head -c $((8 << 20)) "$LOG"; printf '\n... [%d bytes left out] ...\n' $((size - (16 << 20))); tail -c $((8 << 20)) "$LOG"; } >"$kept"
	fi
	# (the oldest go: a run of failures cannot fill the disk)
	{ ls -1t "$dir"/*.log 2>/dev/null | tail -n +31 | while IFS= read -r old; do rm -f "$old"; done; } || true
	echo "BARSIM_GODOT_TEST_LOG script=$1 kept=$kept" >&2
}
GODOT_RC=0; limited "$GODOT_BIN" --headless --path godot --script res://sim_native/barsim_native_test.gd -- \
	--scenario "$SCENARIO" --expect-hash "$HASH_A" >"$LOG" 2>&1 || GODOT_RC=$?
timed_out "$GODOT_RC" sim_native/barsim_native_test.gd
if grep -Eq 'SCRIPT ERROR:|^ERROR:' "$LOG" || ! grep -q 'BARSIM_GODOT_NATIVE_TEST_PASS' "$LOG"; then
	cat "$LOG" >&2
	echo "BARSIM_GODOT_NATIVE_TEST_FAIL" >&2
	keep_failed_log sim_native/barsim_native_test.gd
	rm -f "$LOG"
	exit 1
else
	grep 'BARSIM_GODOT_NATIVE_TEST_PASS' "$LOG"
fi

# whole-content packs ("Project B"): the maker on a made-up checkout (sources only
# read, PA files only in the pa part, the disk floor, check, zip)
PACK_OUT="$(python3 -I tools/content_pack/make_content_pack_test.py)" || { echo "$PACK_OUT" >&2; echo "MAKE_CONTENT_PACK_TEST_FAIL" >&2; exit 1; }
tail -1 <<<"$PACK_OUT"
# content loading fails loudly (WP-PA-12): seeded broken packs and definitions, and the
# checkout's own data reports nothing but its accepted problems
CHECK_OUT="$(python3 -I tools/content_pack/content_check_test.py)" || { echo "$CHECK_OUT" >&2; echo "CONTENT_CHECK_TEST_FAIL" >&2; exit 1; }
tail -1 <<<"$CHECK_OUT"

# unit scripts (LEGION-2): the BOS compiler against BAR's own compiled scripts, and the
# own-units tools (an S3O and a script made from a skinned model made in the test)
BOS_OUT="$(python3 -I tools/bos/tests/bos2cob_test.py)" || { echo "$BOS_OUT" >&2; echo "BOS2COB_TEST_FAIL" >&2; exit 1; }
tail -1 <<<"$BOS_OUT"
UNITS_OUT="$(python3 -I tools/assetport/tests/faction_units_test.py)" || { echo "$UNITS_OUT" >&2; echo "FACTION_UNITS_TEST_FAIL" >&2; exit 1; }
tail -1 <<<"$UNITS_OUT"

# every text a player sees passes through tr(), and the translators' list is fresh
python3 scripts/generate-translation-template.py --check

# the command deck's import and the Mac packager's parts (tools/deck, tools/macos-game; SHARE-1)
python3 -I tools/deck/tests/import_deck_test.py
# (rezstd.py needs Python 3.14's compression.zstd: its own shebang's Python where there is one)
PKG_PY=/opt/homebrew/bin/python3; [ -x "$PKG_PY" ] || PKG_PY=python3
"$PKG_PY" -I tools/macos-game/tests/packager_test.py
# BAR's start boxes: maps-metadata's arrangements and polygons as BAR draws them (STARTBOX-2)
python3 -I tools/startboxes/test_export_start_boxes.py

# a start that drew no picture is followed by another graphics interface, once
scripts/verify-start-game.sh

# The adapter the game client talks to, and the client controller's own tests
# (which must be unaffected by the native backend being available).
# The last five need the exported BAR data and print ..._SKIPPED without
# it: piece poses from the adapter against the runner's, number by number; a
# match as the menu sets it up against the runner's replay of the same match
# start (state hash; with all of BAR's Lua, with the verified gadgets, and
# with the stand-ins); damage, death, wrecks, craters and self-destruct
# against the runner and in the real client; what the adapter publishes against
# rows made from nothing, and the combat effects the binding draws against the
# client's own; weapons (a scripted battle
# against the runner's hash, the same battle through the client's own order
# controls, a whole match against BAR's SimpleAI to its real end); aircraft;
# the player's controls; BAR's third faction; the network session against
# rubbish, and matches between several client processes (127.0.0.1 only, about
# four minutes); game files sent to a guest who lacks them, and games found in
# the local network (127.0.0.1 only); a guest without the map, through the network
# menu in two windows: the files come, Ready is clicked, the match starts; a whole match an automated player wins from BAR's own
# start through the client's controls, behind the fog of war; then the
# real client and the real menu on the native backend.
for spec in "sim_native/native_sim_adapter_v1_test.gd NATIVE_SIM_ADAPTER_V1_TEST_PASS" \
            "bridge/tests/command_engine_local_play_v1_test.gd RECOIL_LOCAL_PLAY_V1_TEST_PASS" \
            "bridge/tests/command_game_v1_test.gd BAR_GODOT_GAME_MENU_TEST" \
            "bridge/tests/command_menu_additions_v1_test.gd MENU_ADDITIONS_PASS" \
            "bridge/tests/command_ui_red2_test.gd UI_RED2_PASS" \
            "bridge/tests/no_choices_v1_test.gd NO_CHOICES_V1_TEST_PASS" \
            "bridge/tests/command_match_setup_packs_v1_test.gd MATCH_SETUP_PACKS_(PASS|SKIPPED)" \
            "bridge/tests/command_interface_v1_test.gd BAR_INTERFACE_V1_TEST_PASS" \
            "bridge/tests/command_immobile_builder_v1_test.gd BAR_IMMOBILE_BUILDER_V1_TEST_PASS" \
            "bridge/tests/command_helpers_v1_test.gd COMMAND_HELPERS_V1_TEST_PASS" \
            "bridge/tests/command_alerts_v1_test.gd COMMAND_ALERTS_V1_TEST_PASS" \
            "bridge/tests/command_sky_v1_test.gd COMMAND_SKY_V1_TEST_PASS" \
            "bridge/tests/command_fog_explored_v1_test.gd COMMAND_FOG_EXPLORED_V1_TEST_PASS" \
            "bridge/tests/command_sky_cesium_v1_test.gd COMMAND_SKY_CESIUM_V1_TEST_PASS" \
            "bridge/tests/command_ocean_v1_test.gd COMMAND_OCEAN_V1_TEST_PASS" \
            "bridge/tests/command_calm_ui_v1_test.gd COMMAND_CALM_UI_V1_TEST_PASS" \
            "bridge/tests/command_settings_panels_v1_test.gd COMMAND_SETTINGS_PANELS_V1_TEST_PASS" \
            "foundation/tests/texture_load_v1_test.gd TEXTURE_LOAD_PASS" \
            "foundation/tests/bake_materials_v1_test.gd BAKE_MATERIALS_V1_PASS" \
            "foundation/tests/cjk_fonts_v1_test.gd CJK_FONTS_V1_PASS" \
            "foundation/tests/json_cache_audio_space_v1_test.gd JSON_CACHE_AUDIO_SPACE_PASS" \
            "foundation/tests/engine_memory_test.gd ENGINE_MEMORY_PASS" \
            "foundation/tests/mesh_read_v1_test.gd MESH_READ_V1_PASS" \
            "foundation/tests/thread_lift_test.gd THREAD_LIFT_PASS" \
            "foundation/tests/game_mode_v1_test.gd GAME_MODE_PASS" \
            "foundation/tests/file_writer_v1_test.gd FILE_WRITER_V1_PASS" \
            "foundation/tests/build_info_v1_test.gd BUILD_INFO_PASS" \
            "foundation/tests/still_pictures_v1_test.gd STILL_PICTURES_PASS" \
            "deck/tests/player_checks_window_v1_test.gd PLAYER_CHECKS_WINDOW_PASS" \
            "sim_native/native_match_journal_test.gd NATIVE_MATCH_JOURNAL_PASS" \
            "sim_native/native_save_real_test.gd NATIVE_SAVE_REAL_(PASS|SKIPPED)" \
            "bridge/tests/command_engine_ceg_texture_values_v1_test.gd RECOIL_CEG_TEXTURE_VALUES_V1_TEST_PASS" \
            "foundation/tests/audio_limits_v1_test.gd AUDIO_LIMITS_V1_TEST_PASS" \
            "bridge/tests/world_sounds_v1_test.gd WORLD_SOUNDS_V1_TEST_PASS" \
            "foundation/tests/render_caps_api_v1_test.gd RENDER_CAPS_API_PASS" \
            "foundation/tests/night_glow_v1_test.gd NIGHT_GLOW_V1_PASS" \
            "foundation/tests/apple_fix_v1_test.gd APPLE_FIX_PASS" \
            "foundation/tests/upscaler_v1_test.gd UPSCALER_PASS" \
            "foundation/tests/load_trend_v1_test.gd LOAD_TREND_PASS" \
            "foundation/tests/sun_maps_v1_test.gd SUN_MAPS_V1_TEST_PASS" \
            "foundation/tests/render_controller_v1_test.gd RENDER_CONTROLLER_PASS" \
            "foundation/tests/rate_keeper_v1_test.gd RATE_KEEPER_PASS" \
            "foundation/tests/visual_ladder_v1_test.gd VISUAL_LADDER_PASS" \
            "bridge/tests/command_ladder_v1_test.gd COMMAND_LADDER_V1_PASS" \
            "bridge/tests/command_film_grain_clock_v1_test.gd COMMAND_FILM_GRAIN_CLOCK_V1_PASS" \
            "bridge/tests/command_crash_smoke_clock_v1_test.gd COMMAND_CRASH_SMOKE_CLOCK_V1_PASS" \
            "bridge/tests/pipeline_list_once_v1_test.gd PIPELINE_LIST_ONCE_V1_PASS" \
            "bridge/tests/auto60_level_kept_v1_test.gd AUTO60_LEVEL_KEPT_V1_PASS" \
            "bridge/tests/command_photo_denoise_v1_test.gd COMMAND_PHOTO_DENOISE_V1_(PASS|SKIPPED)" \
            "bridge/tests/command_photo_wait_v1_test.gd COMMAND_PHOTO_WAIT_V1_PASS" \
            "foundation/tests/art_style_convert_v1_test.gd ART_STYLE_CONVERT_PASS" \
            "foundation/tests/map_props_v1_test.gd MAP_PROPS_PASS" \
            "bridge/tests/command_ground_materials_v1_test.gd GROUND_MATERIALS_(PASS|SKIP)" \
            "foundation/tests/machine_profile_v1_test.gd MACHINE_PROFILE_PASS" \
            "bridge/tests/graphics_steps_v1_test.gd GRAPHICS_STEPS_PASS" \
            "bridge/tests/compatibility_graphics_v1_test.gd COMPATIBILITY_GRAPHICS_PASS" \
            "bridge/tests/graphics_level_only_v1_test.gd GRAPHICS_LEVEL_ONLY_PASS" \
            "foundation/render_tests/compatibility_look_v1.gd COMPATIBILITY_LOOK_(PASS|SKIPPED)" \
            "foundation/render_tests/screen_shapes_v1.gd SCREEN_SHAPES_PASS" \
            "bridge/tests/graphics_settings_reach_v1_test.gd GRAPHICS_SETTINGS_REACH_PASS" \
            "foundation/tests/upscale_choice_v1_test.gd UPSCALE_CHOICE_PASS" \
            "foundation/tests/best_path_dispatch_v1_test.gd BEST_PATH_DISPATCH_PASS" \
            "foundation/tests/best_path_v1_test.gd BEST_PATH_PASS" \
            "foundation/render_tests/best_path_measure_v1.gd BEST_PATH_MEASURE_(DONE|SKIPPED)" \
            "foundation/tests/msaa_ahead_v1_test.gd MSAA_AHEAD_PASS" \
            "foundation/render_tests/upscale_views_v1.gd UPSCALE_VIEWS_(PASS|SKIPPED)" \
            "sim_native/native_upscale_real_test.gd NATIVE_UPSCALE_REAL_(PASS|SKIPPED)" \
            "foundation/tests/compressed_image_v1_test.gd COMPRESSED_IMAGE_PASS" \
            "bridge/tests/units_godot_feat_v1_test.gd UNITS_GODOT_FEAT_PASS" \
            "foundation/tests/screen_detail_v1_test.gd SCREEN_DETAIL_PASS" \
            "foundation/tests/interface_updates_v1_test.gd INTERFACE_UPDATES_PASS" \
            "sim_native/native_screen_detail_real_test.gd NATIVE_SCREEN_DETAIL_REAL_(PASS|SKIPPED)" \
            "bridge/tests/zoomed_out_v1_test.gd ZOOMED_OUT_PASS" \
            "bridge/tests/planet_far_savings_v1_test.gd PLANET_FAR_SAVINGS_(PASS|SKIPPED)" \
            "sim_native/native_animation_real_test.gd NATIVE_ANIMATION_REAL_(PASS|SKIPPED)" \
            "foundation/tests/device_limits_v1_test.gd DEVICE_LIMITS_PASS" \
            "foundation/tests/content_packs_v1_test.gd CONTENT_PACKS_PASS" \
            "foundation/tests/build_grid_v1_test.gd BUILD_GRID_V1_PASS" \
            "foundation/render_tests/shader_varyings_v1.gd SHADER_VARYINGS_PASS" \
            "foundation/tests/effect_budget_v1_test.gd EFFECT_BUDGET_PASS" \
            "bridge/tests/effect_lod_v1_test.gd EFFECT_LOD_(PASS|SKIPPED)" \
            "bridge/tests/content_review_v1_test.gd CONTENT_REVIEW_(PASS|SKIPPED)" \
            "bridge/tests/screen_pixels_v1_test.gd SCREEN_PIXELS_V1_(PASS|SKIPPED)" \
            "bridge/tests/sharp_marks_v1_test.gd SHARP_MARKS_V1_(PASS|SKIPPED)" \
            "deck/sim_native/native_world_marks_test.gd NATIVE_WORLD_MARKS_PASS" \
            "bridge/tests/ray_ground_v1_test.gd RAY_GROUND_V1_(PASS|SKIPPED)" \
            "bridge/tests/command_engine_projectile_batch_v1_test.gd RECOIL_PROJECTILE_BATCH_V1_TEST_PASS" \
            "bridge/tests/command_blast_fx_v1_test.gd COMMAND_BLAST_FX_V1_TEST_(PASS|SKIPPED)" \
            "sim_native/native_motion_dust_real_test.gd NATIVE_MOTION_DUST_REAL_(PASS|SKIPPED)" \
            "sim_native/native_waves_real_test.gd NATIVE_WAVES_REAL_(PASS|SKIPPED)" \
            "sim_native/native_idle_real_test.gd NATIVE_IDLE_REAL_(PASS|SKIPPED)" \
            "sim_native/native_glance_real_test.gd NATIVE_GLANCE_REAL_(PASS|SKIPPED)" \
            "sim_native/native_wildlife_real_test.gd NATIVE_WILDLIFE_(PASS|SKIPPED)" \
            "sim_native/native_life_real_test.gd NATIVE_LIFE_REAL_(PASS|SKIPPED)" \
            "sim_native/native_factory_orders_real_test.gd NATIVE_FACTORY_ORDERS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_take_real_test.gd NATIVE_TAKE_REAL_(PASS|SKIPPED)" \
            "sim_native/native_net_presence_v1_test.gd NATIVE_NET_PRESENCE_PASS" \
            "sim_native/native_net_presence_real_test.gd NATIVE_NET_PRESENCE_REAL_(PASS|SKIPPED)" \
            "sim_native/native_lua_commands_real_test.gd NATIVE_LUA_COMMANDS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_stun_fx_real_test.gd NATIVE_STUN_FX_REAL_(PASS|SKIPPED)" \
            "sim_native/native_air_jets_real_test.gd NATIVE_AIR_JETS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_unit_lights_real_test.gd NATIVE_UNIT_LIGHTS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_orbs_real_test.gd NATIVE_ORBS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_unit_heat_real_test.gd NATIVE_UNIT_HEAT_REAL_(PASS|SKIPPED)" \
            "sim_native/native_script_fx_real_test.gd NATIVE_SCRIPT_FX_REAL_(PASS|SKIPPED)" \
            "sim_native/native_tree_fire_real_test.gd NATIVE_TREE_FIRE_REAL_(PASS|SKIPPED)" \
            "foundation/tests/motion_v1_test.gd MOTION_PASS" \
            "foundation/render_tests/effect_shaders_v1.gd EFFECT_SHADERS_(PASS|SKIPPED)" \
            "foundation/tests/gpu_adapters_v1_test.gd GPU_ADAPTERS_PASS" \
            "foundation/render_tests/gpu_choice_v1.gd GPU_CHOICE_(PASS|SKIPPED)" \
            "foundation/tests/child_run_v1_test.gd CHILD_RUN_PASS" \
            "foundation/tests/engine_args_v1_test.gd ENGINE_ARGS_PASS" \
            "foundation/tests/render_paths_v1_test.gd RENDER_PATHS_PASS" \
            "foundation/tests/rt_choice_v1_test.gd RT_CHOICE_V1_PASS" \
            "foundation/render_tests/sun_cache_lab_v1.gd SUN_CACHE_(PASS|SKIPPED)" \
            "foundation/render_tests/gpu_detail_lab_v1.gd GPU_DETAIL_(PASS|SKIPPED)" \
            "foundation/render_tests/low_paths_lab_v1.gd LOW_PATHS_(PASS|SKIPPED)" \
            "bridge/tests/command_render_wiring_v1_test.gd RENDER_WIRING_PASS" \
            "bridge/tests/command_unit_icons_hf1_v1_test.gd UNIT_ICONS_HF1_PASS" \
            "foundation/tests/stream_cells_v1_test.gd STREAM_CELLS_PASS" \
            "sim_native/native_piece_pose_real_test.gd NATIVE_PIECE_POSE_REAL_(PASS|SKIPPED)" \
            "sim_native/native_vfs_overlay_test.gd NATIVE_VFS_OVERLAY_PASS" \
            "sim_native/native_recoil_watch_test.gd NATIVE_RECOIL_WATCH_(PASS|SKIPPED)" \
            "sim_native/native_match_start_real_test.gd NATIVE_MATCH_START_REAL_(PASS|SKIPPED)" \
            "sim_native/native_combat_real_test.gd NATIVE_COMBAT_REAL_(PASS|SKIPPED)" \
            "sim_native/native_battle_real_test.gd NATIVE_BATTLE_REAL_(PASS|SKIPPED)" \
            "sim_native/native_published_view_real_test.gd NATIVE_PUBLISHED_VIEW_REAL_(PASS|SKIPPED)" \
            "sim_native/native_publish_verify_real_test.gd NATIVE_PUBLISHED_VIEW_REAL_(PASS|SKIPPED)" \
            "sim_native/native_standins_real_test.gd NATIVE_STANDINS_(PASS|SKIPPED)" \
            "sim_native/native_battle_fx_real_test.gd NATIVE_BATTLE_FX_REAL_(PASS|SKIPPED)" \
            "sim_native/native_fog_real_test.gd NATIVE_FOG_REAL_(PASS|SKIPPED)" \
            "sim_native/native_states_real_test.gd NATIVE_STATES_REAL_(PASS|SKIPPED)" \
            "sim_native/native_air_real_test.gd NATIVE_AIR_REAL_(PASS|SKIPPED)" \
            "sim_native/native_controls_real_test.gd NATIVE_CONTROLS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_box_select_real_test.gd NATIVE_BOX_SELECT_REAL_(PASS|SKIPPED)" \
            "sim_native/native_launch_real_test.gd NATIVE_LAUNCH_REAL_(PASS|SKIPPED)" \
            "sim_native/native_game_menu_real_test.gd NATIVE_GAME_MENU_REAL_(PASS|SKIPPED)" \
            "sim_native/native_replay_real_test.gd NATIVE_REPLAY_REAL_(PASS|SKIPPED)" \
            "sim_native/native_helpers_real_test.gd NATIVE_HELPERS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_hud_real_test.gd NATIVE_HUD_REAL_(PASS|SKIPPED)" \
            "deck/sim_native/native_hud_real_test.gd NATIVE_HUD_REAL_(PASS|SKIPPED)" \
            "deck/sim_native/native_hud_v8_test.gd NATIVE_HUD_V8_(PASS|SKIPPED)" \
            "deck/sim_native/native_hud_v9_test.gd NATIVE_HUD_V9_(PASS|SKIPPED)" \
            "deck/sim_native/native_build_placement_test.gd NATIVE_BUILD_PLACEMENT_(PASS|SKIPPED)" \
            "deck/sim_native/native_units_test.gd NATIVE_UNITS_(PASS|SKIPPED)" \
            "deck/sim_native/native_orders_test.gd NATIVE_ORDERS_(PASS|SKIPPED)" \
            "deck/sim_native/pa1_commander_rescue_test.gd PA1_COMMANDER_RESCUE_(PASS|SKIPPED)" \
            "deck/sim_native/campaign_real_test.gd CAMPAIGN_REAL_(PASS|SKIPPED)" \
            "sim_native/native_minimap_orders_real_test.gd NATIVE_MINIMAP_ORDERS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_gesture_orders_real_test.gd NATIVE_GESTURE_ORDERS_REAL_(PASS|SKIPPED)" \
            "sim_native/native_first_person_real_test.gd NATIVE_FIRST_PERSON_REAL_(PASS|SKIPPED)" \
            "sim_native/native_interface_stress_test.gd NATIVE_INTERFACE_STRESS_(PASS|SKIPPED)" \
            "sim_native/native_audio_real_test.gd NATIVE_AUDIO_(OK|SKIPPED)" \
            "sim_native/native_legion_real_test.gd NATIVE_LEGION_REAL_(PASS|SKIPPED)" \
            "bridge/net/match_pace_v1_test.gd MATCH_PACE_V1_TEST_PASS" \
            "sim_native/native_content_pack_real_test.gd NATIVE_CONTENT_PACK_REAL_(PASS|SKIPPED)" \
            "bridge/net/net_session_v1_test.gd NET_SESSION_V1_TEST_PASS" \
            "bridge/net/net_secure_v1_test.gd NET_SECURE_V1_TEST_PASS" \
            "bridge/net/net_rtc_v1_test.gd NET_RTC_V1_TEST_(PASS|SKIPPED)" \
            "sim_native/native_net_processes_test.gd NATIVE_NET_PROCESSES_PASS" \
            "sim_native/native_net_real_test.gd NATIVE_NET_REAL_(PASS|SKIPPED)" \
            "bridge/net/net_content_transfer_v1_test.gd NET_CONTENT_TRANSFER_V1_TEST_PASS" \
            "sim_native/native_net_content_test.gd NATIVE_NET_CONTENT_(PASS|SKIPPED)" \
            "sim_native/native_net_menu_ready_test.gd NATIVE_NET_MENU_READY_(PASS|SKIPPED)" \
            "optional/tests/net_features_test.gd NET_FEATURES_PASS" \
            "optional/tests/sandbox_test.gd SANDBOX_(PASS|SKIPPED)" \
            "pa_private/pa_bridge/tests/pa_bridge_v1_test.gd PA_BRIDGE_V1_PASS" \
            "optional/tests/tools_test.gd OPTIONAL_TOOLS_PASS" \
            "optional/tests/optional_match_test.gd OPTIONAL_MATCH_(PASS|SKIPPED)" \
            "optional/tests/net_match_test.gd OPTIONAL_NET_MATCH_(PASS|SKIPPED)" \
            "optional/tests/rtc_match_test.gd RTC_MATCH_(PASS|SKIPPED)" \
            "sim_native/native_full_match_test.gd NATIVE_FULL_MATCH_(PASS|SKIPPED)" \
            "sim_native/native_local_play_real_test.gd NATIVE_LOCAL_PLAY_REAL_(PASS|SKIPPED)" \
            "sim_native/native_skirmish_rules_real_test.gd NATIVE_SKIRMISH_RULES_REAL_(PASS|SKIPPED)" \
            "sim_native/native_stai_real_test.gd NATIVE_STAI_REAL_(PASS|SKIPPED)" \
            "sim_native/native_barb_real_test.gd NATIVE_BARB_REAL_(PASS|SKIPPED)" \
            "sim_native/native_pve_modes_real_test.gd NATIVE_PVE_MODES_(PASS|SKIPPED)" \
            "sim_native/native_setup_options_real_test.gd NATIVE_SETUP_OPTIONS_(PASS|SKIPPED)" \
            "sim_native/native_recoil_exact_choice_test.gd NATIVE_RECOIL_EXACT_CHOICE_(PASS|SKIPPED)" \
            "sim_native/native_start_boxes_real_test.gd NATIVE_START_BOXES_(PASS|SKIPPED)" \
            "sim_native/native_start_boxes_polygon_real_test.gd NATIVE_START_BOXES_POLYGON_(PASS|SKIPPED)" \
            "sim_native/native_pregame_build_real_test.gd NATIVE_PREGAME_BUILD_(PASS|SKIPPED)" \
            "sim_native/native_menu_start_real_test.gd NATIVE_MENU_START_REAL_(PASS|SKIPPED)"; do
	script="${spec%% *}"; marker="${spec##* }"
	# (a crash after the marker counts too: CRASH-2's aborts at exit went unseen)
	GODOT_RC=0; limited "$GODOT_BIN" --headless --path godot --script "res://$script" >"$LOG" 2>&1 || GODOT_RC=$?
	timed_out "$GODOT_RC" "$script"
	if grep -Eq 'SCRIPT ERROR:|^ERROR:' "$LOG" || ! grep -Eq "$marker" "$LOG" || (( GODOT_RC >= 128 )); then
		grep -E 'SCRIPT ERROR:|^ERROR:|FAIL|handle_crash|terminating due to' "$LOG" | cut -c1-600 >&2
		echo "BARSIM_GODOT_TEST_FAIL script=$script exit=$GODOT_RC" >&2
		keep_failed_log "$script"
		rm -f "$LOG"
		exit 1
	fi
	grep -E "$marker" "$LOG" | cut -c1-200
	godot_test_counted "$script" "$marker" "$LOG"
done
rm -f "$LOG"
godot_skips_summary || { echo "BARSIM_GODOT_TESTS_ALL_SKIPPED every real test skipped: this checkout lacks their data (scripts/check-test-setup.sh)" >&2; exit 1; }

# Project B in use, when it has been made (scripts/make-content-pack.sh): matches
# from the pack alone in a fresh HOME, the same as the checkout's, and a map and a
# faction of it sent to a guest; CONTENT_PACK_TEST_SKIPPED without the pack
PACK_OUT="$(GODOT_BIN="$GODOT_BIN" scripts/test-content-pack.sh)" || { echo "$PACK_OUT" >&2; echo "CONTENT_PACK_TEST_FAIL" >&2; exit 1; }
grep -E 'CONTENT_PACK_(TEST|CHECK|SAME)|NATIVE_CONTENT_PACK_BASE_(PASS|MATCHES)|NATIVE_NET_CONTENT_PASS' <<<"$PACK_OUT" | cut -c1-300
