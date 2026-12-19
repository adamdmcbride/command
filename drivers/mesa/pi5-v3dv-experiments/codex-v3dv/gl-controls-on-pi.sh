#!/bin/bash
set -u
root="$HOME/command-build/pi_driver/codex-v3dv"
out="$root/gl-controls-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$out"
for case_id in no-thread no-merge flush; do
    case "$case_id" in
        no-thread) mode=(env mesa_glthread=false);;
        no-merge) mode=(env V3D_DEBUG=no_merge_jobs);;
        flush) mode=(env V3D_DEBUG=always_flush);;
    esac
    "${mode[@]}" bash "$root/matched-gl-on-pi.sh" >"$out/$case_id.txt" 2>&1
    status=$?
    echo "$case_id $status $(tail -1 "$out/$case_id.txt")" >> "$out/status.txt"
done
cat "$out/status.txt"
