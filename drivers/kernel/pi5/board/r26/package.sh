set -euo pipefail
B=$PWD; tc=/dev/shm/command74-coord635e; out="$tc/out-f"
test ! -e r26/run/pkg-n
release=7.4.0-rc6-command-pi5-r26
test "$(cat "$out/include/config/kernel.release")" = "$release"
test -s "$out/arch/arm64/boot/Image.gz"
test -s "$out/arch/arm64/boot/dts/broadcom/bcm2712-rpi-5-b.dtb"
test -s "$out/arch/arm64/boot/dts/broadcom/bcm2712-d-rpi-5-b.dtb"
cp -R recipes-b r26/run/recipes-n
sed -i -e 's/command-pi5-r17b/command-pi5-r26/' -e '/^make .*modules_install$/c cp -a "$build/stage26/lib/modules/." "$tmp/stage/lib/modules/"' r26/run/recipes-n/valve-kernel/package-pi5.sh
(
source "$tc/env.sh"
grep -Fx 'CONFIG_ANDROID_BINDER_IPC_RUST=y' "$out/.config"
grep -E 'rust_binderfs|rust_binder_ctl_ioctl|binderfs_binder_ctl_create' "$out/System.map"|head -4 || :
grep -qE 'rust_binderfs|rust_binder_ctl_ioctl|binderfs_binder_ctl_create|binderfs_init' "$out/System.map"
make -j2 -s -C pi74f O="$out" ARCH=arm64 LLVM=-19 KCFLAGS=-mtune=cortex-a76 INSTALL_MOD_PATH="$out/stage26" INSTALL_MOD_STRIP=1 modules_install
)
sudo -n bash "$B/r26/run/recipes-n/valve-kernel/package-pi5.sh" "$B/pi74f" "$out" "$B/r26/run/pkg-n"
cmp "$out/.config" r26/r26.config
grep -F -- '-mtune=cortex-a76' "$out/init/.main.o.cmd" >r26/run/cc-m.txt
cp "$out/drivers/android/binder/.rust_binder_main.o.cmd" r26/run/rust-m.txt
grep -q 'aarch64-unknown-none-softfloat' r26/run/rust-m.txt
pi74f/scripts/diffconfig r13.config r26/r26.config >r26/run/r13-74m.diff
for name in brcmfmac brcmutil crypto_user pkcs8_key_parser hid_nintendo hid_wiimote hid_logitech_dj btusb uas raspberrypi_hwmon bfq kyber_iosched mq_deadline; do
  modinfo -b "$out/stage26" -k "$release" -F vermagic "$name" | grep -F "$release"
  test -n "$(modinfo -b "$out/stage26" -k "$release" -F signer "$name")"
done
df -h /dev/shm

set -euo pipefail
source /dev/shm/command74-coord635e/env.sh
src="$PWD/pi74f"; d=$src/arch/arm64/boot/dts/broadcom
dtc="$tc/out-f/scripts/dtc/dtc"
dst=r26/run/pkg-n-direct-n
test ! -e "$dst"; mkdir -p "$dst" r26/run/dt-direct-n
(cd r26/run/pkg-n; sha256sum -c SHA256SUMS)
cp r26/run/pkg-n/{kernel8.img,config,modules.tar.zst,initrd.gz,release} "$dst/"
grep -Fx '# CONFIG_BCM2712_IOMMU is not set' r26/run/pkg-n/config
for name in bcm2712-rpi-5-b bcm2712-d-rpi-5-b;do
 file=$name.dtb
 cp "r26/run/pkg-n/$file" "$dst/$file"
 hvs=$(fdtget "r26/run/pkg-n/$file" /__symbols__ hvs)
 test "$hvs" = /hvs@107c580000
 test "$(fdtget "r26/run/pkg-n/$file" "$hvs" iommus)" = "$(fdtget "r26/run/pkg-n/$file" /axi/iommu@1000005200 phandle)"
 fdtput -d "$dst/$file" "$hvs" iommus
 if fdtget "$dst/$file" "$hvs" iommus 2>/dev/null; then exit 10;fi
 test "$(fdtget "$dst/$file" "$hvs" status)" = okay
 "$dtc" -q -q -I dtb -O dts "r26/run/pkg-n/$file" >"r26/run/dt-direct-n/$name.old"
 "$dtc" -q -q -I dtb -O dts "$dst/$file" >"r26/run/dt-direct-n/$name.new"
 diff -u "r26/run/dt-direct-n/$name.old" "r26/run/dt-direct-n/$name.new" > "r26/run/dt-direct-n/$name.diff" || test $? = 1
 grep -E '^[-+][^+-]' "r26/run/dt-direct-n/$name.diff"
 test "$(grep -Ec '^[-+][^+-]' "r26/run/dt-direct-n/$name.diff")" = 1
 grep -E '^-[[:space:]]+iommus = ' "r26/run/dt-direct-n/$name.diff"
done
(cd "$dst"; sha256sum bcm*.dtb config kernel8.img initrd.gz modules.tar.zst release >SHA256SUMS; sha256sum -c SHA256SUMS)
echo DT_DIRECT_BOTH_PASS


python3 -B pi-rp1/bar2/verify-bar2.py r26/run/pkg-n-direct-n/*.dtb
for f in r26/run/pkg-n-direct-n/*.dtb;do
  dma=$(fdtget "$f" /__symbols__ dma40)
  test "$(fdtget -t x "$f" "$dma" brcm,dma-channel-mask)" = 7c0
  for o in hdmi0 hdmi1;do
    path=$(fdtget "$f" /__symbols__ "$o")
    test "$(fdtget "$f" "$path" dma-names)" = audio-rx
    test "$(fdtget -t x "$f" "$path" dmas |cut -d' ' -f1)" = "$(fdtget -t x "$f" "$dma" phandle)"
  done
done
echo R26_AUDIO_DT_OK
grep -aFq 'PCM22 stop ch=' "$out/arch/arm64/boot/Image"
grep -aFq 'PCM22 prepare' "$out/arch/arm64/boot/Image"
grep -aFq 'PCM22 clock' "$out/arch/arm64/boot/Image"
for f in bcm2712-rpi-5-b.dtb bcm2712-d-rpi-5-b.dtb;do
 cmp "$dst/$f" "pkg-m-direct-m/$f"
done
for f in RSEQ SCHED_MM_CID PREEMPT HZ_1000 HIGH_RES_TIMERS;do grep -Fx "CONFIG_$f=y" "$dst/config";done
cmp r26/r26.config "$dst/config"
python3 -B r26/overlay.py --verify pi74f
echo R26_DT_BOTH_MATCH_R25
sha256sum "$dst/SHA256SUMS" "$dst/config" "$out/arch/arm64/boot/Image" r26/command-r26.patch
