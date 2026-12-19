set -euo pipefail
o=/dev/shm/command74-coord635e/out-f
test -w r26/run && test -w "$o" || exit 1
python3 -B r26/overlay.py --verify pi74f
cmp "$o/.config" r25/r25.config
cmp "$o/arch/arm64/boot/Image.gz" pkg-m-direct-m/kernel8.img
cp r26/r26.config "$o/.config"
(
source /dev/shm/command74-coord635e/env.sh
args=(-C pi74f O="$o" ARCH=arm64 LLVM=-19 KCFLAGS=-mtune=cortex-a76)
make -s "${args[@]}" olddefconfig
cmp "$o/.config" r26/r26.config
make "${args[@]}" -j3 Image.gz dtbs modules >r26/run/full.log 2>&1 || { tail -15 r26/run/full.log;exit 1; }
grep -F 'drivers/clk/clk-rp1.o' r26/run/full.log
grep -Fx 7.4.0-rc6-command-pi5-r26 "$o/include/config/kernel.release"
cmp "$o/.config" r26/r26.config
echo R26_LINK_OK
)
bash r26/package.sh >r26/run/package.log 2>&1 || { tail -15 r26/run/package.log;exit 1; }
tail -6 r26/run/package.log
