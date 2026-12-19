# HVS6 UIF scanout (hw lane, LOG E15) — prepared, not built, not installed

- `0001-vc4-hvs6-uif-scanout.patch`: against raspberrypi/linux rpi-6.12.y `drivers/gpu/drm/vc4/vc4_plane.c`
  (sha256 3075bc07…). The r26 kernel source was not on this machine, so the patch may need fuzz or a
  rebase onto the r26 tree. Kernel code stays C (vc4 is a C driver).
  - `vc6_plane_mode_set`: a `DRM_FORMAT_MOD_BROADCOM_UIF` case that sets `SCALER6_CTL0_ADDR_MODE_UIF`, for 32bpp
    single-plane, whole-buffer scanout from (0,0) only. The UIF start-pixel addressing is unknown.
  - Pointer Word 2 for UIF is undocumented. The module parameter `vc4.uif_pitch_mode` (0644) picks one of
    four readings: 0 column height in lines (the default, as the SAND modes do), 1 in UIF blocks, 2 the raster
    byte stride, 3 the column stride in bytes.
  - The column height is computed as Mesa's v3d lays it out (`v3d_get_ub_pad`). XOR layouts (height in blocks a
    multiple of 32, for example 768 and 1024 lines) are refused, so they fall back to linear.
  - `vc4_format_mod_supported`: on gen 6 the plane advertises UIF for XRGB/ARGB/XBGR/ABGR8888 and stops advertising
    VC4_T_TILED, which HVS6 cannot read. Gen 4/5 never advertise UIF.
  - The modifier list gains `DRM_FORMAT_MOD_BROADCOM_UIF`.
- `uifscan.cpp`, `uifscan.sh`: the scanout test.
  - It allocates a vc4 dumb buffer (CMA), imports it into V3D as UIF and renders a test card into it.
  - It adds the buffer as a UIF framebuffer and shows it for 5 s per `uif_pitch_mode`, then restores the
    previous framebuffer.
  - It needs the patched kernel, root, and no compositor on the display. That is the owner's or the Pi
    session's step.
  - `uifscan --dry` makes no modeset: it renders into the UIF import, checks the dumb buffer's bytes against the
    UIF model, tries AddFB2 (expect -EINVAL on an unpatched kernel) and exits.
- `0001-vc4-hvs6-uif-scanout-r26.patch`: the same change ported to the Command OS r26 kernel tree by the Pi
  session (`pitch[0]` → `pitch0`; UIF inserted into r26's modifier list, which still uses SAND128/64/256 without
  COL_HEIGHT). Reviewed by the hw lane on 2026-12-19:
  - No other change: diffed against the rpi-6.12 patch; it applies -F0 to r26 `vc4_plane.c`.
  - The patched file is byte-identical to r27-src's.
  - UIF is accepted only on HVS6 (`gen >= VC4_GEN_6_C`, the same test that routes atomic_check to
    `vc6_plane_mode_set`) and refused on gen 4/5.
  - The pitch0 encoding and the column height are the same as in the rpi patch; Pointer Word 2 writes pitch0
    for UIF.
  - r27 built from it is reported to compile with 0 vc4_plane.c warnings and to pass the QEMU smoke. The hw lane
    did not re-run that compile.
  - No hardware test yet.
- `0002-v3d-csd-hw-progress-r28.patch` and `0003-v3d-userptr-r28.patch`: against the Command r28 kernel tree
  (`pi-kernel-r27/trees/r28-src`, Linux 7.4-rc6 + Command patches), for the kernel after r28. They apply in
  that order, -F0. Build-tested only on 2026-12-19 by `kbuild-hw.sh` in the idle r27 kernel VM on the M5
  (copies of `/build/src/r28` and `/build/out-r28` in `/build/claude-hw`; LLVM 19):
  - `make W=1 drivers/gpu/drm/v3d/`: 0 warnings.
  - full `Image.gz dtbs modules`: KBUILD_PASS in 351 s, release `7.4.0-rc6-command-pi5-r28`, 8 warnings
    (the same count as plain r28; none in v3d). `vmlinux` has `v3d_userptr_ioctl`, `v3d_csd_watch_arm`,
    `__param_csd_timeout_ms` and `__param_csd_hw_progress`.
  - Not booted and not run on the GPU: kernel boots belong to the Pi session.
  - **0002, CSD progress.** The timeout handler now also counts `V3D_CSD_STATUS` changes as progress. With no
    progress it reads performance counter slot 31, set to the QPU executed-instruction event (7.1: 83
    QPU-active; 4.2: 16). The slot is set only while no perfmon owns the counters, and it is re-checked
    against the enable mask and source on each tick, so a perfmon that takes the counters gives "unknown",
    never "stalled".
    - Instructions executing: wait, up to `v3d.csd_timeout_ms` (default 5000; 0 = no limit).
    - None in a 500 ms period: reset as before.
    - Unknown or `v3d.csd_hw_progress=N`: busy, bounded by the limit.
    - Both params are 0644, so they can be changed at runtime in `/sys/module/v3d/parameters/`.
  - **0003, userptr.** `DRM_V3D_PARAM_SUPPORTS_USERPTR` 0x100, `DRM_IOCTL_V3D_USERPTR` 0x20
    (`struct drm_v3d_userptr`), the Vulkan lane's uAPI plus the optional `DRM_V3D_USERPTR_READ_ONLY`.
    - Pages are pinned long term, `dma_map_sgtable` runs once, and the BO is mapped in the MMU like a shmem
      BO. The pages are unpinned when the BO is freed.
    - DRM mmap and dma-buf export are refused.
    - The cache rules are in the `v3d_drm.h` comment.
  - Tests on the Pi once it is booted:
    - 0002: a compute shader whose single workgroup runs about 2 s should finish without a reset, and one in
      an endless loop should reset after about 5 s.
    - 0003: the Vulkan lane's 0074 / `VK_EXT_external_memory_host` CTS group.
