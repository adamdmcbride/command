#!/bin/bash
# claude-upgp: headless doctest runs, then one shared GPU turn of windowed FSR / forced-SUBOPTIMAL runs. One verdict line.
set -u
CB=$HOME/Developer/command-build; J=$CB/claude-upgp-job; G=$CB/claude-upgp-godot
export PATH=/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin
BIN=$(ls -t $G/bin/godot.macos.template_debug.arm64* | head -1)
APP="$HOME/Applications/Command Engine Studio.app"
R=$J/results.txt; L=$J/logs; rm -rf $L $J/shots $J/home-*; mkdir -p $L $J/shots; : > $R
# headless tests (no GPU turn); get_temp_path() needs HOME/Library/Caches to exist
mkdir -p $J/home-t/Library/Caches
( cd $G && HOME=$J/home-t nice timeout 900 "$BIN" --headless --test --source-file='*servers/rendering*' > $L/test-rendering.log 2>&1 ); echo "doctest rendering rc=$? $(sed 's/\x1b\[[0-9;]*m//g' $L/test-rendering.log | grep -aE '^\[doctest\] (test cases|assertions)' | tr '\n' ' ')" >> $R
( cd $G && HOME=$J/home-t nice timeout 1500 "$BIN" --headless --test > $L/test-all.log 2>&1 ); echo "doctest all rc=$? $(sed 's/\x1b\[[0-9;]*m//g' $L/test-all.log | grep -aE '^\[doctest\] (test cases|assertions)' | tr '\n' ' ')" >> $R
# windowed runs (env goes after /usr/bin/timeout: SIP strips DYLD_* when exec-ing a protected binary)
VKENV=(VK_DRIVER_FILES="$APP/Contents/Resources/vulkan/icd.d/kosmic.json" VK_ICD_FILENAMES="$APP/Contents/Resources/vulkan/icd.d/kosmic.json"
  DYLD_LIBRARY_PATH="$APP/Contents/Frameworks" VK_LAYER_PATH=$J/layer VK_ADD_LAYER_PATH=$J/layer
  VK_INSTANCE_LAYERS=VK_LAYER_CLAUDE_suboptimal VK_LOADER_LAYERS_ENABLE=VK_LAYER_CLAUDE_suboptimal COMMAND_HDR=0)
run() { local n=$1; shift; mkdir -p $J/shots/$n
  ( timeout 120 env HOME=$J/home-$n OUT=$J/shots/$n "${VKENV[@]}" "$@" "$BIN" --path $J/proj --rendering-driver vulkan --resolution 1280x720 --script res://chk.gd > $L/$n.log 2>&1 ); local rc=$?
  echo "run $n rc=$rc swapchains=$(grep -c 'create_swapchain' $L/$n.log) created_at=[$(grep -o 'create_swapchain n=[0-9]* at_present=[0-9]*' $L/$n.log | sed 's/.*at_present=//' | tr '\n' ',')] forced=$(grep -o 'forced_total=[0-9]*' $L/$n.log | tail -1) errors=$(grep -c -E '^(ERROR|SCRIPT ERROR)' $L/$n.log) crash=$(grep -c -E 'handle_crash|Program crashed|Segmentation' $L/$n.log)" >> $R
  grep -E '^FSRCHK|SUBOPT_LAYER loaded' $L/$n.log | sed "s/^/  $n: /" >> $R
  grep -E '^(ERROR|SCRIPT ERROR)' $L/$n.log | sort | uniq -c | head -5 | sed "s/^/  $n err: /" >> $R; }
$CB/gpu-turn.sh share claude-upgp "FSR half/full + forced SUBOPTIMAL functional runs" >/dev/null
trap '$CB/gpu-turn.sh release claude-upgp >/dev/null' EXIT
run fsr_half_first FSR_HALF=1 RESIZE_AT=200 QUIT_AT=300
run fsr_full_first FSR_HALF=0 QUIT_AT=300
run subopt_at FSR_HALF=1 SUBOPT_AT=120,240 QUIT_AT=320
run subopt_from FSR_HALF=1 SUBOPT_FROM=120 QUIT_AT=420
$CB/gpu-turn.sh release claude-upgp >/dev/null; trap - EXIT
base=$(grep '^run fsr_full_first' $R | sed 's/.*swapchains=\([0-9]*\).*/\1/'); at=$(grep '^run subopt_at' $R | sed 's/.*swapchains=\([0-9]*\).*/\1/'); fr=$(grep '^run subopt_from' $R | sed 's/.*swapchains=\([0-9]*\).*/\1/')
echo "UPGP_TEST_VERDICT base_swapchains=$base subopt_at_rebuilds=$((at-base)) (want 2) subopt_from_rebuilds=$((fr-base)) (want 1) diff_lines=$(grep -c 'FSRCHK diff' $R) done_runs=$(grep -c 'FSRCHK done' $R) rc0=$(grep -c '^run .* rc=0 ' $R)/4" >> $R
echo done > $J/test.verdict
