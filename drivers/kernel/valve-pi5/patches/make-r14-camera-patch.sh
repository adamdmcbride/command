#!/bin/bash
# Builds patches/r14-camera: Pi-only camera sensor and lens drivers, plus the Pi 5 camera DT labels and regulators
# (so Raspberry Pi camera overlays resolve). The CFE (rp1-cfe) and PiSP BE drivers are Valve's own (newer, upstream).
# usage (builder VM): make-r14-camera-patch.sh <valve src at r13 state> <pi linux-source-6.18> <out dir>
set -euo pipefail
V=$(realpath "$1"); P=$(realpath "$2"); OUT=$(realpath -m "$3"); W=$(mktemp -d)
new=(arducam_64mp.c arducam-pivariety.c arducam-pivariety.h imx477.c imx500.c imx519.c imx708.c mira220.c ov2311.c sony-starvis2.c irs1125.c irs1125.h bu64754.c)
edit=(drivers/media/i2c/Kconfig drivers/media/i2c/Makefile arch/arm64/boot/dts/broadcom/bcm2712-rpi-5-b.dts
      include/uapi/linux/media-bus-format.h include/uapi/linux/videodev2.h include/uapi/linux/v4l2-controls.h
      drivers/media/v4l2-core/v4l2-ioctl.c drivers/media/platform/raspberrypi/rp1-cfe/cfe-fmts.h lib/earlycpio.c)
for f in "${edit[@]}"; do mkdir -p "$W/a/$(dirname $f)" "$W/b/$(dirname $f)"; cp "$V/$f" "$W/a/$f"; cp "$V/$f" "$W/b/$f"; done
mkdir -p "$W/b/drivers/media/i2c"
for f in "${new[@]}"; do cp "$P/drivers/media/i2c/$f" "$W/b/drivers/media/i2c/$f"; done
python3 - "$W/b" "$P" <<'P'
import sys,re
B,P=sys.argv[1:]
rd=lambda f:open(f).read()
def blk(name):
    s=rd(P+'/drivers/media/i2c/Kconfig'); m=re.search(r'^config '+name+r'\n.*?(?=^config |^endmenu|^endif|^menu |^comment |^if |\Z)',s,re.S|re.M)
    return m.group(0).rstrip('\n')+'\n'
k=B+'/drivers/media/i2c/Kconfig'; s=rd(k)
sensors=['ARDUCAM_64MP','ARDUCAM_PIVARIETY','IMX477','IMX500','IMX519','IMX708','MIRA220','OV2311','SONY_STARVIS2','IRS1125']
a='config VIDEO_IMX219\n'; assert a in s
s=s.replace(a,'\n'.join(blk('VIDEO_'+n) for n in sensors)+'\n'+a,1)
a='config VIDEO_AK7375\n'; assert a in s
s=s.replace(a,blk('VIDEO_BU64754')+'\n'+a,1)
open(k,'w').write(s)
mk=rd(P+'/drivers/media/i2c/Makefile'); add=''
for n,o in [('ARDUCAM_64MP','arducam_64mp'),('ARDUCAM_PIVARIETY','arducam-pivariety'),('IMX477','imx477'),('IMX500','imx500'),('IMX519','imx519'),('IMX708','imx708'),('MIRA220','mira220'),('OV2311','ov2311'),('SONY_STARVIS2','sony-starvis2'),('IRS1125','irs1125'),('BU64754','bu64754')]:
    add+='obj-$(CONFIG_VIDEO_%s)\t+= %s.o\n'%(n,o)
m=B+'/drivers/media/i2c/Makefile'; mk0=rd(m); open(m,'w').write(mk0.rstrip('\n')+'\n'+add)
def sub(f,a,b):
    s=rd(B+'/'+f); assert s.count(a)==1,(f,a); open(B+'/'+f,'w').write(s.replace(a,b,1))
# Pi's sensor drivers use Pi's sensor ancillary-data format; teach Valve's (upstream) CFE and the V4L2 core about it.
sub('include/uapi/linux/media-bus-format.h','#define MEDIA_BUS_FMT_METADATA_FIXED\t\t0x7001\n','#define MEDIA_BUS_FMT_METADATA_FIXED\t\t0x7001\n\n/* Sensor ancillary metadata formats (Raspberry Pi) */\n#define MEDIA_BUS_FMT_SENSOR_DATA\t\t0x7002\n')
sub('include/uapi/linux/videodev2.h',"#define V4L2_META_FMT_RPI_FE_STATS","#define V4L2_META_FMT_SENSOR_DATA\tv4l2_fourcc('S', 'E', 'N', 'S') /* Sensor Ancillary metadata */\n#define V4L2_META_FMT_RPI_FE_STATS")
sub('include/uapi/linux/v4l2-controls.h','#define V4L2_CID_USER_MALI_C55_BASE\t\t(V4L2_CID_USER_BASE + 0x1230)\n','#define V4L2_CID_USER_MALI_C55_BASE\t\t(V4L2_CID_USER_BASE + 0x1230)\n\n/* The base for IMX500 driver controls (Raspberry Pi). We reserve 16 controls. */\n#define V4L2_CID_USER_IMX500_BASE\t\t(V4L2_CID_USER_BASE + 0x2000)\n')
sub('drivers/media/v4l2-core/v4l2-ioctl.c','\tcase V4L2_META_FMT_GENERIC_8:\tdescr = "8-bit Generic Metadata"; break;\n','\tcase V4L2_META_FMT_GENERIC_8:\tdescr = "8-bit Generic Metadata"; break;\n\tcase V4L2_META_FMT_SENSOR_DATA:\tdescr = "Sensor Ancillary Metadata"; break;\n')
sub('drivers/media/v4l2-core/v4l2-ioctl.c','\t\tcase V4L2_META_FMT_GENERIC_8:\n','\t\tcase V4L2_META_FMT_GENERIC_8:\n\t\tcase V4L2_META_FMT_SENSOR_DATA:\n')
sub('drivers/media/platform/raspberrypi/rp1-cfe/cfe-fmts.h','\t/* Embedded data formats */\n','''\t/* Embedded data formats */
\t{
\t\t.fourcc = V4L2_META_FMT_SENSOR_DATA,
\t\t.code = MEDIA_BUS_FMT_SENSOR_DATA,
\t\t.depth = 8,
\t\t.csi_dt = MIPI_CSI2_DT_EMBEDDED_8B,
\t\t.flags = CFE_FORMAT_FLAG_META_CAP,
\t},
''')
# imx500 loads its firmware from a cpio archive
sub('lib/earlycpio.c','#include <linux/earlycpio.h>\n','#include <linux/earlycpio.h>\n#include <linux/export.h>\n')
e=rd(B+'/lib/earlycpio.c').rstrip('\n')+'\nEXPORT_SYMBOL_GPL(find_cpio_data);\n'; open(B+'/lib/earlycpio.c','w').write(e)
d=B+'/arch/arm64/boot/dts/broadcom/bcm2712-rpi-5-b.dts'; s=rd(d)
s=s.rstrip('\n')+'''

/*
 * Raspberry Pi labels, camera regulators and clocks so that Pi camera, PIO and
 * other overlays (imx219, imx477, imx708, ws2812-pio, rp1-pio-uart, ...) resolve.
 */
/ {
	cam1_clk: cam1_clk {
		compatible = "fixed-clock";
		#clock-cells = <0>;
		status = "disabled";
	};

	cam0_clk: cam0_clk {
		compatible = "fixed-clock";
		#clock-cells = <0>;
		status = "disabled";
	};

	cam0_reg: cam0_reg {
		compatible = "regulator-fixed";
		regulator-name = "cam0_reg";
		enable-active-high;
		gpio = <&rp1_gpio 34 0>;  // CD0_IO0_MICCLK, to MIPI 0 connector
	};

	cam1_reg: cam1_reg {
		compatible = "regulator-fixed";
		regulator-name = "cam1_reg";
		enable-active-high;
		gpio = <&rp1_gpio 46 0>;  // CD1_IO0_MICCLK, to MIPI 1 connector
	};

	cam_dummy_reg: cam_dummy_reg {
		compatible = "regulator-fixed";
		regulator-name = "cam-dummy-reg";
	};
};

gpio: &rp1_gpio { };
pio: &rp1_pio { };
i2c_csi_dsi0: &rp1_i2c6 { }; // MIPI 0 connector
i2c_csi_dsi1: &rp1_i2c4 { }; // MIPI 1 connector
i2c_csi_dsi: &rp1_i2c4 { };  // alias for compatibility
csi0: &rp1_csi0 { };
csi1: &rp1_csi1 { };
'''
open(d,'w').write(s)
P
mkdir -p "$OUT"; rm -f "$OUT"/*.patch
( cd "$W"; for f in "${edit[@]}"; do diff -u a/$f b/$f || true; done > "$OUT/0001-pi-camera-sensors-and-dt.patch"
  for f in "${new[@]}"; do { diff -uN /dev/null b/drivers/media/i2c/$f || true; } | sed "1s#.*#--- /dev/null#;2s#^+++ b/drivers/media/i2c/#+++ b/drivers/media/i2c/#"; done >> "$OUT/0001-pi-camera-sensors-and-dt.patch" )
rm -rf "$W"; wc -l "$OUT/0001-pi-camera-sensors-and-dt.patch"
