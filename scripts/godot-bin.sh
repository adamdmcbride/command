#!/usr/bin/env bash
# Keep the sourced and standalone interfaces in sync.
godot_find() {
  local root
  root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)" || return 1
  python3 -B "$root/scripts/studio-runtime.py"
}

godot_version_of() {
  local selected
  selected="$(godot_find)" || return 1
  [[ "$selected" == "$1" ]] || return 1
  "$selected" --version
}

GODOT_HELP="Select a verified Command Engine Studio build on 4.8 stable."
if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
  godot_find || exit 1
fi
