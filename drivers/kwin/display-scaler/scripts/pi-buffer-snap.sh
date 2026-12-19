#!/bin/bash
# Read-only snapshot of who holds GPU buffers on the Pi 5: KWin's and Xwayland's v3d fd counters,
# their open dma-buf fds (each LinuxDmaBuf client buffer KWin keeps owns one fd per plane), the
# kernel's dma-buf list and CMA. snap.sh LABEL
L=${1:-snap}
K=$(pgrep -x kwin_wayland | while read p; do grep -q -- --drm /proc/$p/cmdline && echo $p; done | head -1)
X=$(pgrep -x Xwayland | head -1)
echo "## $L $(date +%T) kwin=$K xwayland=$X $(grep -E 'CmaFree' /proc/meminfo | tr -s ' ')"
for P in $K $X; do
  n=0; sz=0; declare -A seen=()
  for fd in $(sudo -n ls /proc/$P/fd); do
    t=$(sudo -n readlink /proc/$P/fd/$fd)
    case "$t" in
      /dev/dri/*) c=$(sudo -n grep -h '^drm-client-id' /proc/$P/fdinfo/$fd | awk '{print $2}')
        [ -z "$c" ] && continue; [ -n "${seen[$c]:-}" ] && continue; seen[$c]=1
        echo "$P fd$fd $t client=$c $(sudo -n grep -hE '^drm-(total|shared|resident)-memory' /proc/$P/fdinfo/$fd | awk '{printf "%s%s%s ", $1, $2, $3}')";;
      *dmabuf*) n=$((n+1)); s=$(sudo -n awk '/^size:/{print $2}' /proc/$P/fdinfo/$fd); sz=$((sz+s));;
    esac
  done
  echo "$P dmabuf_fds=$n dmabuf_fd_bytes=$((sz/1024))KiB"
  unset seen
done
sudo -n awk 'NR>2 && $1 ~ /^[0-9]+$/ {n++; s+=$1; e[$NF]++} /^Total/ {print "bufinfo", $0} END{printf "bufinfo objects=%d bytes=%dKiB\n", n, s/1024}' /sys/kernel/debug/dma_buf/bufinfo 2>/dev/null
