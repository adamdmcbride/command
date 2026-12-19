# Raspberry Pi 5 display fixes

Apply these two independent corrections after the Command board patches on a private ARM64 source tree. Both are in Raspberry Pi's kernel. Keep the existing running system and normal Raspberry Pi OS boot configuration intact.

## Diagnostic crash

[The Raspberry Pi callback fix](https://github.com/raspberrypi/linux/commit/b7c3a4d70068151f4d1b5463185810c3650d8bce) accesses the DRM entry passed by the debugfs registration. R13 reset during a coordinator read on 2026-12-12 at 18:11:29 UTC. The persisted record identifies a kernel NULL dereference at 0x628 in vc6_hvs_debugfs_dlist+0x5c/0x200. A similar event is mentioned in R5.md. Keep hvs_dlists and raw register dumps out of data collection. No physical access is required to check either patch.

## Corrupted picture

[The D0 buffer switch fix](https://github.com/raspberrypi/linux/commit/10a0113e0925ecfda65e3c6506498f9c353f8215) extends the two-word framebuffer address update from C0 to D0. The Pi OS boot log names the bcm2712d0 firmware overlay. In the test below, the original D0 path overwrote state and retained the old low address word. This is a candidate explanation for the monitor photos. We have no same-frame measurement of the asynchronous flip flag and the physical picture.

## Offline regression

Run `bash apply.sh /path/to/staged/kernel --check` from this directory. It copies two source files to a temporary directory, validates the debugfs callback and compiles the actual buffer update function with mock device state. Cases include offsets, a carry across 4 GiB, neighboring words, hardware and CPU copies, and low and high addresses. The unpatched comparison is intentional. An already patched tree must be reviewed before rerunning the series.

On the Valve tree, Linux 7.2 and the prepared 7.4-rc6 tree, the original D0 branch failed 14 of 14 cases per tree. Each fixed tree passed all 42 checks across Gen 5, 6C and 6D. Use `--apply` only on an unpatched private staging tree. R17e includes both fixes, a Cortex-A76 tuned build, and the prior r17c board configuration. A virtual boot exercised two CPUs and four Binder endpoints. An emulated machine cannot establish HDMI picture quality.

For physical validation use a supervised, temporary boot with recovery available. Correlate the exact launcher, kernel, GPU stack, display mode, presentation choice, monitor and primary-plane observations from the same run. Include startup, live battle and return to idle. Keep captures separate from timing samples. Count an affected run as a visual failure even when app screenshots and tick hashes agree.
