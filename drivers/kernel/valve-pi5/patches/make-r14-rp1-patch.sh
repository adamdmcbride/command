#!/bin/bash
# Builds patches/r14-rp1-pio: RP1 PIO, RP1 firmware mailbox, Pi's dw-axi-dmac (RP1 DMA), WS2812-PIO and PIO UART.
# usage (builder VM): make-r14-rp1-patch.sh <valve src at r13 state> <pi linux-source-6.18> <out dir>
# The Valve tree is left unmodified; the work happens on a copy of the touched files.
set -euo pipefail
V=$(realpath "$1"); P=$(realpath "$2"); OUT=$(realpath -m "$3"); W=$(mktemp -d)
new=(drivers/firmware/rp1-fw.c drivers/mailbox/rp1-mailbox.c drivers/misc/rp1-pio.c drivers/misc/rp1-fw-pio.h
     drivers/misc/ws2812-pio-rp1.c drivers/tty/serial/rp1-pio-uart.c include/linux/rp1-firmware.h
     include/linux/pio_rp1.h include/linux/pio_instructions.h include/uapi/misc/rp1_pio_if.h)
repl=(drivers/dma/dw-axi-dmac/dw-axi-dmac-platform.c drivers/dma/dw-axi-dmac/dw-axi-dmac.h)
edit=(drivers/firmware/Kconfig drivers/firmware/Makefile drivers/mailbox/Kconfig drivers/mailbox/Makefile
      drivers/misc/Kconfig drivers/misc/Makefile drivers/tty/serial/Kconfig drivers/tty/serial/Makefile
      arch/arm64/boot/dts/broadcom/rp1-common.dtsi include/uapi/linux/serial_core.h)
for f in "${edit[@]}" "${repl[@]}"; do mkdir -p "$W/a/$(dirname $f)" "$W/b/$(dirname $f)"; cp "$V/$f" "$W/a/$f"; cp "$V/$f" "$W/b/$f"; done
for f in "${new[@]}"; do mkdir -p "$W/b/$(dirname $f)"; cp "$P/$f" "$W/b/$f"; done
for f in "${repl[@]}"; do cp "$P/$f" "$W/b/$f"; done
B=$W/b
# Mailbox/firmware depend on the downstream MFD in Pi's tree; Valve uses MISC_RP1 (and a DT-described bus).
python3 - "$B" "$P" <<'P'
import sys,re
B,P=sys.argv[1:]
def rd(f): return open(f).read()
def wr(f,s): open(f,'w').write(s)
def pick(src,start,end_pat=r'\n(?=config |endmenu|endif|menu )'):
    s=rd(P+'/'+src); m=re.search(r'^config '+start+r'\n.*?(?='+end_pat+r'|\Z)',s,re.S|re.M)
    return m.group(0).rstrip('\n')+'\n'
# firmware
k=B+'/drivers/firmware/Kconfig'; s=rd(k)
blk=pick('drivers/firmware/Kconfig','FIRMWARE_RP1').replace('depends on MBOX_RP1','depends on MBOX_RP1 || COMPILE_TEST')
anchor='config FW_CFG_SYSFS'
assert anchor in s
wr(k,s.replace(anchor,blk+'\n'+anchor,1))
wr(B+'/drivers/firmware/Makefile',rd(B+'/drivers/firmware/Makefile').replace('obj-$(CONFIG_RASPBERRYPI_FIRMWARE)','obj-$(CONFIG_FIRMWARE_RP1)\t+= rp1-fw.o\nobj-$(CONFIG_RASPBERRYPI_FIRMWARE)',1))
# mailbox
k=B+'/drivers/mailbox/Kconfig'; s=rd(k)
blk=pick('drivers/mailbox/Kconfig','MBOX_RP1').replace('depends on MFD_RP1','depends on ARCH_BCM2835 || COMPILE_TEST')
i=s.rindex('endif')
wr(k,s[:i]+blk+'\n'+s[i:])
m=B+'/drivers/mailbox/Makefile'; wr(m,rd(m).rstrip('\n')+'\n\nobj-$(CONFIG_MBOX_RP1)\t\t+= rp1-mailbox.o\n')
# misc
k=B+'/drivers/misc/Kconfig'; s=rd(k)
blk=pick('drivers/misc/Kconfig','RP1_PIO')+'\n'+pick('drivers/misc/Kconfig','WS2812_PIO_RP1')
a='config AD525X_DPOT\n'; assert a in s
wr(k,s.replace(a,blk+'\n'+a,1))
m=B+'/drivers/misc/Makefile'; wr(m,rd(m).replace('obj-$(CONFIG_AD525X_DPOT)\t','obj-$(CONFIG_RP1_PIO)\t\t+= rp1-pio.o\nobj-$(CONFIG_WS2812_PIO_RP1)\t+= ws2812-pio-rp1.o\nobj-$(CONFIG_AD525X_DPOT)\t',1))
# serial
k=B+'/drivers/tty/serial/Kconfig'; s=rd(k)
blk=pick('drivers/tty/serial/Kconfig','SERIAL_RP1_PIO_UART')
a='endmenu'; i=s.rindex(a)
wr(k,s[:i]+blk+'\n'+s[i:])
m=B+'/drivers/tty/serial/Makefile'; wr(m,rd(m).rstrip('\n')+'\n\nobj-$(CONFIG_SERIAL_RP1_PIO_UART)\t+= rp1-pio-uart.o\n')
P
python3 - "$B" <<'P'
import sys
f=sys.argv[1]+'/include/uapi/linux/serial_core.h'; s=open(f).read()
a='/* Generic type identifier'
assert a in s
open(f,'w').write(s.replace(a,'/* RP1 PIO UART */\n#define PORT_RP1_PIO\t125\n\n'+a,1))
P
# Device tree: RP1 mailbox, DMA, PIO and firmware nodes, inside the RP1 PCI endpoint bus.
python3 - "$B" <<'P'
import sys
f=sys.argv[1]+'/arch/arm64/boot/dts/broadcom/rp1-common.dtsi'
s=open(f).read()
nodes='''
	rp1_mbox: mailbox@40008000 {
		compatible = "raspberrypi,rp1-mbox";
		reg = <0x00 0x40008000 0x0 0x4000>;
		interrupts = <58 IRQ_TYPE_LEVEL_HIGH>;
		#mbox-cells = <1>;
	};

	rp1_dma: dma@40188000 {
		compatible = "snps,axi-dma-1.01a";
		reg = <0x00 0x40188000 0x0 0x1000>;
		interrupts = <40 IRQ_TYPE_LEVEL_HIGH>;
		clocks = <&rp1_clocks RP1_CLK_DMA>, <&rp1_clocks RP1_CLK_SYS>;
		clock-names = "core-clk", "cfgr-clk";
		#dma-cells = <1>;
		dma-channels = <8>;
		snps,dma-masters = <1>;
		snps,dma-targets = <64>;
		snps,data-width = <4>; // (8 << 4) == 128 bits
		snps,block-size = <0x40000 0x40000 0x40000 0x40000 0x40000 0x40000 0x40000 0x40000>;
		snps,priority = <0 1 2 3 4 5 6 7>;
		snps,axi-max-burst-len = <8 8 4 4 4 4 4 4>;
		snps,chan-flags = <RP1_DMA_FLAG_HEAVY RP1_DMA_FLAG_HEAVY 0 0 0 0 0 0>;
	};

	rp1_sram: sram@40400000 {
		compatible = "mmio-sram";
		reg = <0x00 0x40400000 0x0 0x10000>;
		#address-cells = <1>;
		#size-cells = <1>;
		ranges = <0 0x00 0x40400000 0x10000>;

		rp1_fw_shmem: shmem@ff00 {
			compatible = "raspberrypi,rp1-shmem";
			reg = <0xff00 0x100>; // firmware mailbox buffer
		};
	};

	rp1_firmware: rp1-firmware {
		compatible = "raspberrypi,rp1-firmware", "simple-mfd";
		mboxes = <&rp1_mbox 0>;
		shmem = <&rp1_fw_shmem>;
	};

	rp1_pio: pio@40178000 {
		compatible = "raspberrypi,rp1-pio";
		reg = <0x00 0x40178000 0x0 0x20>;
		firmware = <&rp1_firmware>;
		interrupts = <50 IRQ_TYPE_EDGE_RISING>, <51 IRQ_TYPE_EDGE_RISING>;
		dmas = <&rp1_dma (RP1_DMA_PIO_CH0_TX | RP1_DMA_FLAG_HEAVY)>,
		       <&rp1_dma (RP1_DMA_PIO_CH0_RX | RP1_DMA_FLAG_HEAVY)>,
		       <&rp1_dma (RP1_DMA_PIO_CH1_TX | RP1_DMA_FLAG_HEAVY)>,
		       <&rp1_dma (RP1_DMA_PIO_CH1_RX | RP1_DMA_FLAG_HEAVY)>,
		       <&rp1_dma (RP1_DMA_PIO_CH2_TX | RP1_DMA_FLAG_HEAVY)>,
		       <&rp1_dma (RP1_DMA_PIO_CH2_RX | RP1_DMA_FLAG_HEAVY)>,
		       <&rp1_dma (RP1_DMA_PIO_CH3_TX | RP1_DMA_FLAG_HEAVY)>,
		       <&rp1_dma (RP1_DMA_PIO_CH3_RX | RP1_DMA_FLAG_HEAVY)>,
		       <&rp1_dma RP1_DMA_PIO_CH0_TX>, <&rp1_dma RP1_DMA_PIO_CH0_RX>,
		       <&rp1_dma RP1_DMA_PIO_CH1_TX>, <&rp1_dma RP1_DMA_PIO_CH1_RX>,
		       <&rp1_dma RP1_DMA_PIO_CH2_TX>, <&rp1_dma RP1_DMA_PIO_CH2_RX>,
		       <&rp1_dma RP1_DMA_PIO_CH3_TX>, <&rp1_dma RP1_DMA_PIO_CH3_RX>;
		dma-names = "tx0", "rx0", "tx1", "rx1", "tx2", "rx2", "tx3", "rx3",
			    "tx0l", "rx0l", "tx1l", "rx1l", "tx2l", "rx2l", "tx3l", "rx3l";
	};
'''
defs='''
/* Raspberry Pi RP1 DMA request numbers and the heavy-channel flag (Pi bcm2712-rpi.dtsi) */
#define RP1_DMA_FLAG_HEAVY 0x100
#define RP1_DMA_PIO_CH0_TX 0x38
#define RP1_DMA_PIO_CH0_RX 0x39
#define RP1_DMA_PIO_CH1_TX 0x3a
#define RP1_DMA_PIO_CH1_RX 0x3b
#define RP1_DMA_PIO_CH2_TX 0x3c
#define RP1_DMA_PIO_CH2_RX 0x3d
#define RP1_DMA_PIO_CH3_TX 0x3e
#define RP1_DMA_PIO_CH3_RX 0x3f
'''
a='#include <dt-bindings/clock/raspberrypi,rp1-clocks.h>\n'
assert a in s
s=s.replace(a,a+defs,1)
i=s.rindex('};')
s=s[:i]+nodes.lstrip('\n').join(['\n',''])+s[i:]
open(f,'w').write(s)
P
mkdir -p "$OUT"; rm -f "$OUT"/*.patch
( cd "$W"; for f in "${edit[@]}" "${repl[@]}"; do diff -u a/$f b/$f || true; done > "$OUT/0001-rp1-pio-firmware-dma.patch"
  for f in "${new[@]}"; do { diff -uN /dev/null b/$f || true; } | sed "1s#.*#--- /dev/null#" ; done >> "$OUT/0001-rp1-pio-firmware-dma.patch" )
sed -i 's#^--- a/#--- a/#' "$OUT/0001-rp1-pio-firmware-dma.patch"
rm -rf "$W"; wc -l "$OUT/0001-rp1-pio-firmware-dma.patch"
