#!/bin/bash
# From the Mac: build the bundle on the M5 (SPIR-V and NIS data, the same build the M5 check used),
# copy it to a device's ~/claude-upnext, and with --start queue its job there.
#   deploy.sh pi [--start]      Pi 5 (ssh pi5-command)
#   deploy.sh iris [--start]    Iris 5100 MacBook (ssh command-mbp)
#   deploy.sh pi|iris --bundle-only   build the bundle in ~/Developer/command-build/claude-upnext only
# Copying is not GPU work; --start only queues: the job waits for the device's lock itself.
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd); WHO=${1:?pi or iris}; START=${2:-}
CB=${CB:-$HOME/Developer/command-build/claude-upnext}; B=$CB/bundle-$WHO; IN=${IN720:-$CB/inputs/in720.rgba}
case $WHO in pi) HOST=${HOST:-pi5-command} ;; iris) HOST=${HOST:-command-mbp} ;; *) echo "pi or iris"; exit 1 ;; esac
rsync -a --delete "$H/" m5:Developer/command-build/claude-upnext/next/
rsync -ac "$H"/../spatial.glsl "$H"/../post.glsl "$H"/../fullscreen.vert m5:Developer/command-build/claude-upnext/
ssh m5 'export PATH=$HOME/VulkanSDK/1.4.363.1/macOS/bin:/usr/bin:/bin; cd ~/Developer/command-build/claude-upnext && rm -rf bundle-out && ./next/build-next.sh bundle-out > build-next.log && tail -1 build-next.log && rm -rf bundle-out/src'
rm -rf "$B"; mkdir -p "$B/bin"
rsync -a m5:Developer/command-build/claude-upnext/bundle-out/ "$B/bin/"
mv "$B/bin/SPV_SHA256" "$B/SPV_SHA256"
cp "$H"/jobs/common.sh "$H"/jobs/$WHO-*.sh "$H"/jobs/start-$WHO.sh "$H/upchain_next.cpp" "$H/upchain.h" "$H/next.spec.in" "$B/"
cp -R "$H/checkerboard" "$B/checkerboard"
[ $WHO = pi ] && cp -R "$H/godot" "$B/godot"
[ $WHO = iris ] && cp "$IN" "$B/in720.rgba"
( cd "$B/bin" && shasum -a 256 -c --quiet ../SPV_SHA256 )
[ "$START" = --bundle-only ] && { echo "BUNDLE $B ($(ls "$B/bin" | wc -l | tr -d ' ') files in bin)"; exit 0; }
ssh -o ControlPath=none "$HOST" 'mkdir -p ~/claude-upnext/bin ~/claude-upnext/runs'
rsync -a -e "ssh -o ControlPath=none" --exclude runs "$B/" "$HOST:claude-upnext/"
echo "DEPLOYED $WHO to $HOST:~/claude-upnext ($(ls "$B/bin" | wc -l | tr -d ' ') files in bin)"
if [ "$START" = --start ]; then
	if [ $WHO = pi ]; then ssh -o ControlPath=none "$HOST" 'cd ~/claude-upnext && setsid nohup ./start-pi.sh > start.log 2>&1 < /dev/null & sleep 60; cat ~/claude-upnext/start.log'
	else ssh -o ControlPath=none "$HOST" '~/claude-upnext/start-iris.sh'; fi
fi
