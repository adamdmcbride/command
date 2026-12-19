run_wayland() (
set -euo pipefail
umask 077
ulimit -c 0
ROOT=$PWD; ID=$1; D=$ROOT/$ID
mkdir "$D"
cp "$ROOT/$3/hashes.sha256" "$D/loaded.sha256"

date
flock -n 9 || exit 44
date
test "$(cat native31/rc)" = 6 && cmp native31/pre.throttle native31/post.throttle && grep -q 'thermal_end .* pauses=3 .* rc=6' native31/run.log || exit 49
test "$(cat native23/rc)" = 0 || exit 49;(cd "$ROOT/$3";sha256sum -c hashes.sha256)
test "$(cat /sys/class/dmi/id/product_name)" = MacBookPro11,1
pkg=
for sensor in /sys/class/thermal/thermal_zone*;do
 if [ "$(cat "$sensor/type")" = x86_pkg_temp ];then
  test -z "$pkg";pkg="$sensor"
 fi
done
test -n "$pkg" && test -r "$pkg/temp" || exit 52
echo "sensor=$pkg" > "$D/package.log"
uname -r >> "$D/package.log"
test "$(cat "$pkg"/type)" = x86_pkg_temp
exec 8</run/command-cooling.request;flock -s 8
sleep 25
for i in $(seq 1 85); do
  test "$(cat "$pkg"/temp)" -le 60000 && break
  sleep 2
done
test ! -e ../iris16/iris47/pause && test ! -e ../iris16/iris47/cancel-current && test ! -e ../iris16/iris31/pause && test ! -e ../iris16/iris31/cancel-current || exit 45
test "$(cat /sys/class/power_supply/ADP1/online)" = 1
test "$(cat "$pkg"/temp)" -le 60000
for i in $(seq 1 10);do
  if awk '/^MemAvailable:/ {exit($2 < 5767168)}' /proc/meminfo && ! pgrep -x 'deqp-vk|q2rtx|shader_runner' >/dev/null;then break;fi
  sleep 2
done
test ! -e ../iris16/iris47/pause && test ! -e ../iris16/iris47/cancel-current && test ! -e ../iris16/iris31/pause && test ! -e ../iris16/iris31/cancel-current || exit 45
test "$(cat /sys/class/power_supply/ADP1/online)" = 1
test "$(cat "$pkg"/temp)" -le 60000
./aperture 1920 | tee "$D/aperture.log"
awk '/^MemAvailable:/ {print; exit($2 < 5767168)}' /proc/meminfo | tee "$D/memory.log"
if pgrep -x 'deqp-vk|q2rtx|shader_runner' >/dev/null;then exit 47;fi
fuser -v /dev/dri/renderD128 >"$D/clients.log" 2>&1 || :
if grep -Eq 'compare|deqp-vk|q2rtx|shader_runner' "$D/clients.log";then exit 47;fi
PREV=$ROOT/../cq92
(cd "$PREV";sha256sum --quiet -c loaded.sha256)
m=$HOME/.local/share/command-os/iris/mesa27-7fb148e3-native-v
(cd "$m";sha256sum -c --quiet installed.sums)
ps -C omarchy-screens,Hyprland -o pid,comm,%cpu,etime >"$D/idle.log" || :
export XDG_RUNTIME_DIR="/run/user/$(id -u)" WAYLAND_DISPLAY=wayland-1
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
test "$(loginctl show-session 1 --property=Active --value)" = yes
test "$(loginctl show-session 1 --property=LockedHint --value)" = no
unset DISPLAY XAUTHORITY
export WAYLAND_DISPLAY=wayland-1
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
mp=
trap '[ -n "$mp" ] && kill "$mp" 2>/dev/null || :' EXIT
trap 'exit 70' HUP INT TERM
echo "Wayland direct $(date)"
for i in $(seq 1 55);do
  mc=$(cat "$pkg"/temp)
  echo "window_wait=$i mc=$mc" >>"$D/package.log"
  test "$mc" -lt 81000 || exit 53
  test "$mc" -le 62000 && break
  sleep 2
done
test "$(cat "$pkg"/temp)" -lt 69000
test ! -e ../iris16/iris47/pause && test ! -e ../iris16/iris47/cancel-current && test ! -e ../iris16/iris31/pause && test ! -e ../iris16/iris31/cancel-current || exit 45
test "$(cat /sys/class/power_supply/ADP1/online)" = 1
export LD_LIBRARY_PATH="$m/lib64:$PREV/pkg/usr/lib/x86_64-linux-gnu" VK_DRIVER_FILES="$m/hasvk.json" VK_ICD_FILENAMES="$m/hasvk.json" XDG_CACHE_HOME="$ROOT/cache"
mkdir -p "$D/tmp" "$ROOT/cache"
export PATH="$PREV/pkg/usr/bin:$PATH" HOME="$D" XDG_DATA_HOME="$D" XDG_CONFIG_HOME="$D" TMPDIR="$D/tmp"
export SDL_VIDEODRIVER=wayland SDL_AUDIODRIVER=dummy ALSOFT_DRIVERS=null
printf "Wayland %s\n" "$WAYLAND_DISPLAY" >"$D/device.log"
export VK_INSTANCE_LAYERS=VK_LAYER_COMMAND_compute VK_LAYER_PATH="$ROOT/$3" COMMAND_QUERY_LOG="$D/layer.log"
export COMMAND_QUERY_INITIALIZE_IMAGES=1 COMMAND_QUERY_SMALL_HEAP=1 COMMAND_QUERY_PAGES=1 COMMAND_QUERY_DEVICE_BUILD=1 COMMAND_QUERY_ENABLE=1 COMMAND_MESA_ORDER=1 COMMAND_QUERY_ADAPTIVE=1 COMMAND_QUERY_OPTIONAL_STATISTICS=1
test "$4" = timing;export COMMAND_QUERY_PROOF=0;export COMMAND_QUERY_PROFILE=1
export COMMAND_QUERY_RAMP=1 COMMAND_QUERY_FRAME_COST=1
printf '%s %s %s\n' "$3" "$4" "$2" >"$D/settings"
exec >"$D/run.log" 2>&1
(cd "$VK_LAYER_PATH";sha256sum --quiet -c hashes.sha256)

"$ROOT/$3/thermal-run" --test-pacing
"$ROOT/$3/thermal-run" --self-test
"$ROOT/$3/layer-lifetime" "$ROOT/$3/libcommand_compute.so"

export COMMAND_QUERY_FULL_GROUPS=1 COMMAND_QUERY_WIDE_STORAGE=1 COMMAND_QUERY_FRAME_PERIOD_MS=$2
export MESA_DEBUG=1 VK_LOADER_DEBUG=error,warn
cd "$PREV/q2rtx"
date
rc=0
cat /sys/devices/system/cpu/cpu0/thermal_throttle/package_throttle_count >"$D/pre.throttle"
(while sleep 5; do python3 "$ROOT/hctl.py" j/monitors | tr -d "\n" | grep -oE '"(width|height|scale|directScanoutTo|solitary|activelyTearing)": [^,]*' | tr "\n" " "; echo; done) >"$D/mon.log" 2>&1 & mp=$!
nice -n 12 timeout -k 5 345 "$ROOT/$3/thermal-run" "$pkg"/temp /sys/class/power_supply/ADP1/online "$ROOT"/../iris16/iris{31,47}/{pause,cancel-current} -- taskset -c 0 ./q2rtx +set basedir "$PWD" +set pt_primbuf 65536 +set vid_geometry 640x360 +set in_grab 0 +set vid_fullscreen 0 +set vid_vsync 0 +set s_enable 0 +set sli 0 +set ray_tracing_api query +set pt_num_bounce_rays 1 +set viewsize 50 +set drs_enable 0 +set pt_caustics 1 ${5:-} +set developer 1 +set logfile 2 +set timedemo 1 +demo q2demo1 +wait 12 +screenshot +wait 45 +screenshot +wait 153 +screenshot +wait 190 +screenshot +wait 200 +screenshot +wait 64 +quit || rc=$?
cat /sys/devices/system/cpu/cpu0/thermal_throttle/package_throttle_count >"$D/post.throttle"
echo "$rc" >"$D/rc"
date
test "$rc" -eq 0 || exit "$rc"

)
verify_run() {
    test "$(cat "$1/rc")" = 0
    grep -q 'errors=0$' "$1/layer.log"
    grep -q '^frame_cost ' "$1/layer.log"
    grep -q '^profile samples=.*missing=0 overflow=0 result=0' "$1/layer.log"
    grep '^thermal_end ' "$1/run.log"
    awk -F'[= ]+' '/^thermal_end / {ok=($5<=82000 && $7<=2 && $9<=200 && $11==0)} END{exit !ok}' "$1/run.log"
}
