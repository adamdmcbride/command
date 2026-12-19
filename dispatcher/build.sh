#!/usr/bin/env bash
# Builds the dispatcher, runs its tests and puts its plugin into godot/bin. GODOT_CPP_DIR: a godot-cpp checkout.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
build="$root/sim/build-dispatcher.nosync"
cpp=${GODOT_CPP_DIR:-$root/tmp/godot-cpp}
args=()
[ -f "$cpp/CMakeLists.txt" ] && args=(-DGODOT_CPP_DIR="$cpp")
cmake -S "$root/dispatcher" -B "$build" -G Ninja ${args[@]+"${args[@]}"} > /dev/null
cmake --build "$build"
(cd "$root/dispatcher" && "$build/test_dispatcher" tests/machines)
if [ ${#args[@]} -gt 0 ]; then
	mkdir -p "$root/godot/bin"
	# (a library that is loaded must not be written over in place: macOS then ends whoever uses it)
	rm -f "$root/godot/bin/libdispatcher_gdextension.dylib"
	cp "$build/out/libdispatcher_gdextension.dylib" "$root/godot/bin/"
	cp "$root/dispatcher/godot/dispatcher.gdextension" "$root/godot/bin/"
	echo "DISPATCHER_BUILD_OK $root/godot/bin/libdispatcher_gdextension.dylib"
else
	echo "DISPATCHER_BUILD_OK without the plugin: no godot-cpp"
fi
