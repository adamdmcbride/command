# Pi 5 board kernel patch r26

`command-r26.patch` (1.3 MB) is the Command OS kernel patch for the Raspberry Pi 5 on Linux 7.4-rc6 (`292ac9b693fa`),
release `7.4.0-rc6-command-pi5-r26`. It is the base of the r26 and later kernels the Pi runs (r28 builds on it). Until
2026-12-19 it was in no Git repository: only loose copies on two Macs (`recovery/command-os-20261214/r26` and the
M5's `pi-kernel-r27/inputs/r26`), both byte-identical (sha256 `b168b137…`, see `SHA256SUMS`; `results.log` is left out).

- `01-rp1-rate.patch`: the RP1 clock-rate fix applied with it.
- `r26.config`: the exact kernel configuration; `overlay.py`, `check.py`, `test_overlay.py`, `test.c.in`: the device-tree
  overlay step and its checks; `combined.json`: what the patch combines; `build.sh`, `package.sh`: how it was built
  (paths are of the build machine at the time).
- `dt-direct-n/*.diff`: device-tree changes for the direct-scan-out variant.
- `followup/`: separate trials after r26 (HDMI PCM step), not part of r26.
