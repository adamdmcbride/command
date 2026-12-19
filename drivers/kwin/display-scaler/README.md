# Display scaler: the last upscale step for free (R-0670)

The world is drawn at its internal size and the display hardware scales it to the output. Nothing on the GPU writes an output-size world image. This folder holds the probe, the run scripts, the measurements on both machines and a KWin patch. The Studio side is on Command-Engine `claude/upscale-display`.

## What the hardware can do

| Machine | Scaler | Scales one plane | Alpha plane above it | HUD at native size via planes |
|---|---|---|---|---|
| Iris 5100 (i915, Haswell) | panel fitter, whole pipe, PF_CTL 0x68080, medium 3x3 filter | no, sprites cannot scale | no per-pixel plane blend (only the 256x256 cursor) | **no** |
| Pi 5 (vc4, BCM2712 HVS) | polyphase scaler on every plane | yes (seen: 1280x720 buffer on a 1920x1080 plane) | yes, ARGB planes with zpos | yes, if the compositor assigns overlays |

The Pi r26 kernel's vc4 planes expose no `SCALING_FILTER` property. The HVS uses its default filter. No kernel change was needed for anything below.

## The finding that matters most: clients ignored VK_SUBOPTIMAL_KHR

KWin 6.6.2 and Hyprland 0.57 both scan a fullscreen client out directly. They send a scanout tranche in linux-dmabuf feedback once the window is a scanout candidate whose buffer cannot go to a plane. Mesa's Wayland WSI then returns `VK_SUBOPTIMAL_KHR`. A client that treats that as success keeps its render-only buffers (on the Iris Y-tiled, which Haswell cannot scan out) and stays composited forever. Godot does exactly that on purpose (`rendering_device_driver_vulkan.cpp`, for Android rotation). The probe first did too.

After rebuilding the swap chain once on `VK_SUBOPTIMAL_KHR`:

* **Pi, KWin**: debugfs shows the client's own XR24 buffer on plane 87 instead of KWin's AB30 buffer. KWin's GPU time per frame fell from 5.4-9.7 ms to 0. With `whole` the plane takes a 1280x720 buffer to 1920x1080: the HVS scales it.
* **Iris, Hyprland**: `directScanoutTo` names the client, wp_presentation reports ZERO_COPY on 360 of 360 frames, and the primary plane holds the client's X-tiled 1920x1080 buffer with the panel fitter taking it to 2560x1600.

The fix for Godot is `studio/engine/suboptimal-swapchain.patch` on the engine branch.

**For the standards and video lane:** KWin 6.6.2 never sets `WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY` (flags are always 0x7, `src/wayland/presentationtime.cpp`). So `zero_copy=0` from vaplane is not evidence of composition on KWin. Use the debugfs plane state (`/sys/kernel/debug/dri/2/state`: whose buffer, which format, src and dst size) or KWin's GPU time from fdinfo. The missing scanout tranche was also the client side: a tranche is only sent when the candidate's buffer does not fit the plane, and the client must reallocate on `VK_SUBOPTIMAL_KHR`. The P030 SAND video case additionally fails in KWin's GL import and was not checked here.

`kwin/0001-wp-presentation-zero-copy.patch` (KWin v6.6.2, C++, 49 lines) makes KWin report ZERO_COPY for every surface it scanned out in a frame that was presented as prepared. Studio's qualifier needs it to grant the display provider under KWin. Not built and not installed.

## Measurements

Probe: `probe/scanout_probe.cpp`, a Wayland + Vulkan client with a Command-like HUD (1-pixel strokes and a checker, sharp only at 1:1) and a panning lit terrain at the same framing at any size. FIFO, load 3, output 1920x1080, world 1280x720 unless the mode is native. App GPU time is the Vulkan timestamp median. All at 60 Hz.

### Pi 5, KWin 6.6.2, r26, fan at maximum, 200 timed frames

| Path | fps | App GPU ms | KWin GPU ms/frame | Plane 87 holds |
|---|---:|---:|---:|---|
| native 1080, composited (old client) | 27.7 | 34.3 | 9.6 | KWin AB30 1920x1080 |
| native 1080, direct scanout | 37.0 | 25.7 | 0 | client XR24 1920x1080 |
| shader 720 to 1080 + HUD, composited (old client) | 42.8 | 17.0 | 7.5 | KWin AB30 |
| **shader 720 to 1080 + HUD, direct scanout** | **57.5** | **15.2** | **0** | client XR24 1920x1080 |
| world 720 on its own surface + native HUD subsurface | 43.8 | 13.7 | 7.8 | KWin AB30 (composited) |
| world 720 + HUD as 5 panel subsurfaces | 49.1 | 18.5 | 6.4 | KWin AB30 (composited) |
| **whole frame at 720, HVS scales it** | **57.9** | **11.5** | **0** | client XR24 1280x720 to 1920x1080 |

The HVS route draws the world 3.7 ms cheaper than the shader route (11.5 vs 15.2). With the HUD on an overlay plane at native size the HUD costs its own draw on top. KWin composites that two-surface case today: overlays are off in 6.6.2 unless `KWIN_USE_OVERLAYS=1` (`compositor.cpp`, on by default only from patch release 80), a fullscreen overlay item is left to the primary plane, and `scanoutCandidates(1)` returns nothing when two surfaces cover the output. `proposed/30-overlays.conf` is the session drop-in that turns overlays on. With it the HUD panels (split mode) are overlay candidates and the world can take the primary plane. **Not tried:** it needs the Plasma session restarted, which other sessions on the Pi use.

### Iris 5100, Hyprland 0.57, HasVK 27 7fb148e3, GPU clock pinned at 800 MHz, 360 timed frames

GPU busy time per frame is from rc6 residency and includes Hyprland. Mode 1920x1080; the panel fitter takes it to the 2560x1600 panel in every row.

| Path | fps | App GPU ms | Total GPU busy ms/frame | ZERO_COPY |
|---|---:|---:|---:|---:|
| native 1080, composited | 59.8 | 5.98 | 12.13 | 0/361 |
| native 1080, direct scanout | 59.8 | 5.98 | 8.95 | 360/360 |
| shader 720 to 1080 + HUD, composited | 59.8 | 3.69 | 9.80-9.87 | 0/361 |
| **shader 720 to 1080 + HUD, direct scanout** | **59.8** | **3.55** | **6.58-6.62** | **360/360** |
| world 720 surface + native HUD subsurface | 59.8 | 3.27 | 10.75 | 0/361 (Hyprland: OPAQUE, SURFACES) |
| mode 1280x720, everything at 720, fitter scales the pipe | 59.8 | 2.68 | 5.66-6.00 | 360/360 |

Direct scanout saves about 3.2 ms of GPU per frame here. The last row is the cheapest but scales the HUD with the world, so it is not used: quality first.

## HUD sharpness

* Still: in the chosen routes the HUD is drawn at 1:1 into the buffer that goes to the plane. The Iris primary plane shows src = dst = 1920x1080 of the client buffer. The Pi plane 87 shows src = dst = 1920x1080 of the client buffer (shader route).
* Moving: the probe's HUD has a moving blip and a tooltip; the Iris kept ZERO_COPY on all 360 frames. On the Pi the plane state was sampled once mid-run.
* No pixel capture of the scanout was taken (a vc4 writeback or i915 CRC capture needs DRM master). That is the open check, and it would also give the HVS filter a picture score.

## Reproduce

Build in the M5 Linux VM: `probe/build.sh aarch64|x86_64 SYSROOT OUT` against the target's own libvulkan and libwayland-client. Compile the shaders with `glslangValidator -V -Iprobe`. Run `scripts/pi-run2.sh TAG "MODE WORLD LOAD"...` under `flock ~/claude-gpu.lock command-fan-max --` on the Pi, and `scripts/iris-run.sh TAG "KMSMODE MODE WORLD LOAD [DS]"...` on the Iris through `systemd-run --user`. The Iris script takes the run and cooling locks, stops at 85 C, pins and restores the GPU clock, and restores the mode and `direct_scanout=0`. Raw logs: `runs/`.

## KWin P030 import for 10-bit video (0002)

`kwin/0002-p030-yuv-import.patch` (KWin v6.6.2, 35 lines) lets KWin accept P030 SAND128 buffers from the Pi 5 HEVC decoder. It does **not** add P030 to the per-plane table `s_drmConversions` / `FormatInfo::yuvConversion`. That table imports each plane as its own image and converts in KWin's shader, which cannot work for P030: no single-sample GL format matches three 10-bit samples per 32-bit word, and Mesa V3D accepts SAND128 per-plane imports only for R8, GR88, R16 and GR1616. Instead P030 is listed as driver-converted. It is advertised in the external-only tranche, and `testImportBuffer` imports the whole buffer as one external-only EGLImage, which Mesa already supports. `SurfaceItem` already binds that as `GL_TEXTURE_EXTERNAL_OES`.

* Applies cleanly to v6.6.2, alone or after 0001.
* `scripts/kwin-compile-check.sh` ran `g++ -fsyntax-only` in the M5 builder VM on both changed `.cpp` files: `drm_format_helper.cpp` and `eglbackend.cpp`. It used the Pi's own Qt6, KF6, epoxy, libdrm and GL headers, a generated `config-kwin.h`, and a syntax-only stub of one generated protocol header. Both passed. Not linked, not built as KWin, not installed, not run.
* 0002 alone treats P030 as non-YUV for `wp_color_representation`, and Mesa then converts with BT.601 limited range. 0003 fixes both.
* The video case is not the game's case. The game went to the **primary** plane by direct scanout, which KWin 6.6.2 does by default. A video window normally sits under the desktop, so taking it to the HVS without a GPU copy needs an **overlay** plane. KWin 6.6.2 has those off unless `KWIN_USE_OVERLAYS=1` (`proposed/30-overlays.conf`). Without overlays the patch only makes the video importable and composited by GL (Mesa converts SAND30 to RGB on the GPU each frame). A fullscreen video with nothing above it could still take the primary plane. That depends on the HVS taking P030 on the primary plane (vc4 lists P030 with SAND128) and on KWin's colour pipeline being identity for it. Neither was tested.

## KWin P030 colour hints (0003) and HVS scanout (0004)

The standards lane tested 0002 on real 4K Main10 frames. Colours were right only with EGL hints. Compositing cost 20.8 ms of V3D per frame (import plus one draw), so it cannot hold 60 fps.

**0003, `kwin/0003-p030-egl-colour-hints.patch` (87 lines, after 0002):**
* Passes `EGL_YUV_COLOR_SPACE_HINT_EXT` (BT.601, BT.709 or BT.2020) and `EGL_SAMPLE_RANGE_HINT_EXT` (narrow or full) from the surface's colour representation when the whole P030 buffer is imported.
* A surface without `wp_color_representation` gets KWin's P010 default: BT.2020, limited range, BT2020PQ.
* The hinted image has its own cache key, so the hint-less image from `testImportBuffer` is never shown.
* KWin's shader skips its own YUV matrix for a driver-converted texture.
* `wp_color_representation` now accepts YUV coefficients for P030.
* Fixes a bug found on the way: `updateDmabufTexture` bound whole-buffer images to `GL_TEXTURE_2D`. An external-only image must be bound to its `GL_TEXTURE_EXTERNAL_OES` texture, so with 0002 alone every frame after the first would stay stale.
* NV12 and P010 do not share this path. They import per plane (R8/GR88, R16/GR1616) and KWin's own shader already applies the surface's matrix and range, so they are unchanged.

**0004, `kwin/0004-p030-sand-scanout.patch` (28 lines, after 0002):**
* KWin builds the scanout tranche as the render tranches intersected with the plane's `IN_FORMATS` (`LinuxDmaBufV1Feedback::createScanoutTranches`). P030 was missing from the tranche the lane saw only because no render tranche had it.
* 0002 puts P030 SAND128 in the external-only tranche, so the scanout tranche now offers P030 SAND128 wherever vc4 lists it. P010 stays out, because the HVS cannot scan it out.
* The remaining filter was the modifier match. The Pi 5 decoder can tag buffers `DRM_FORMAT_MOD_BROADCOM_SAND128_COL_HEIGHT(h)`, while `IN_FORMATS` and Mesa list plain SAND128.
* KWin compared modifiers exactly in two places:
  * `prepareDirectScanout`, so the buffer never reached a plane.
  * `EglDisplay::isExternalOnly`, which gates `testImportBuffer` and picks the external texture target.
* Both now match Broadcom SAND modifiers on the base modifier, as vc4 and v3d themselves do (`modifierListAccepts`).
* Plane colour: KWin already sets the plane's `COLOR_ENCODING` (BT.601/709/2020) and `COLOR_RANGE` from the same surface description.

**Where scanout still falls back to compositing:**
* **Non-fullscreen video:** needs overlay planes, `KWIN_USE_OVERLAYS=1` (`proposed/30-overlays.conf`). The game used the primary plane, but a video window normally does not.
* **HDR10 (BT2020PQ) video on an SDR output:** needs a non-identity colour pipeline. vc4 planes have no colour pipeline property, so `DrmPipeline` rejects that commit and KWin composites.
  * Scanout then holds only for SDR video on an SDR output, or HDR video on an HDR output.
  * This is correct behaviour: the HVS cannot tone-map.

**Checks:**
* Patches 0001-0004 apply cleanly to v6.6.2 in order. 0002-0004 also apply without 0001, and 0004 applies after 0002 alone.
* `scripts/kwin-compile-check.sh` ran `g++ -std=c++23 -fsyntax-only` in the M5 VM on every `.cpp` file the four patches touch, with all four applied. That is 11 files: `drm_format_helper`, `eglbackend`, `egldisplay`, `surfaceitem`, `itemrenderer_opengl`, `colorrepresentation_v1`, `surface`, `compositor`, `renderbackend`, `presentationtime` and `surfaceitem_wayland`. All 11 passed.
* The check used the Pi's own Qt6, KF6, epoxy, libdrm and GL headers, and protocol headers generated on the Pi with its `qtwaylandscanner` and `wayland-scanner`. A `destroy_global` hook was added to them, which this KWin expects and the Pi's Qt does not generate.

**Not verified here:** installation and running on the Pi desktop. The full build, tests and package are in the next section. Also not checked:
* that Mesa's P030 conversion honours both hints;
* that vc4 accepts a P030 SAND128 commit with BT.2020 encoding at 4K60;
* the HVS bandwidth at 4K.

## Full KWin build, tests and package (0001-0005)

`scripts/build-kwin.sh WORK PATCHDIR KWIN_SRC ECM_SRC [stages]` builds KWin 6.6.2 with 0001-0005 for the Pi 5 in the M5's aarch64 builder VM. Nothing is installed on the Pi.

**How it matches the Pi's own package (`pacman -Qi kwin`: 6.6.2-1, SteamOS CI):**
* The build runs in a chroot made from the Pi's own `/usr`, so it uses the Pi's gcc 15.2.1, cmake 4.2.3, Qt 6.10.2, KF6 6.23.0, Plasma 6.6.2 libraries and Mesa headers. Only ECM is built: it is not installed on the Pi, so `v6.23.0` is built from source into the chroot.
* The chroot lives on an ext4 image file (`kwin-build.ext4`), because the VM's `/mnt/command-os` share is the Mac's case-insensitive disk.
* Configure: Arch's PKGBUILD options (`-DCMAKE_INSTALL_LIBEXECDIR=lib -DBUILD_TESTING=OFF`, no build type), with `/etc/makepkg.conf`'s CFLAGS, CXXFLAGS and LDFLAGS plus `-flto=auto`, as the Pi's `OPTIONS=(... lto)` does. `/etc/arch-release` makes ECM pick `lib`, not `lib64`.
* The package is made by the Pi's own `makepkg` from `kwin/PKGBUILD`, which copies the Pi package's metadata. It is `kwin-6.6.2-1.1`, so pacman sees it as a rebuild of 6.6.2-1.
* Result: the package's file list is identical to `pacman -Qlq kwin` on the Pi (1741 files). The installed size is 35.1 MB against 33.58 MiB. `kwin_wayland` links the same libraries as the Pi's, and so does `libkwin.so.6.6.2`.
* KF6DocTools is not on the Pi, so the HTML handbook can't be built. The package carries the Pi's unchanged 6.6.2-1 handbook files, copied from the Pi (`pi-kwin-docs.tar.zst`).
* `makepkg` warns that it can't read `/etc/pacman.conf` (left out because it holds private repository URLs). Only the installed-package list in `.BUILDINFO` is missing.

**Tests, `BUILD_TESTING=ON` tree, same flags without LTO:**
* New test `testP030Formats` (`kwin/0005-p030-tests.patch`, `autotests/test_p030_formats.cpp`), 25 cases, all passed in the VM:
  * `FormatInfo::get(DRM_FORMAT_P030)`: 10 bits per colour, no alpha.
  * Import selection: NV12, P010 and XYUV8888 stay per-plane; P030 is driver-converted only; XRGB8888 is neither.
  * `modifierListAccepts`: SAND128 with column heights 1088 and 2176 matches a plain SAND128 list. SAND64 and SAND256 do not. A listed column height must match exactly. UIF, LINEAR, Intel Y-tiled and INVALID behave as before.
  * `eglYuvHints` for BT.2020, BT.709, BT.601 and identity, with limited and full range. 0003 now keeps this mapping in one inline function in `opengl/eglbackend.h` so it can be tested.
* Whole suite in the VM (offscreen, throwaway HOME, no GPU, no DRM device): 159 tests, 127 passed. Unpatched 6.6.2, built and run the same way: 158 tests, 126 passed. The extra test is `testP030Formats`.
  * The same 30 tests fail on both trees, for reasons outside the patches: no X server, no render node, no DRM device, no input devices.
  * Four tests failed on only one tree in the parallel run. Rerun one at a time, three of them passed on both trees. `kwayland-testServerSideDecoration` flips between pass and abort on both trees.
  * Summaries: `runs/kwin-build/`.
* Tests that need a render node skip in the VM, among them `testSceneOpenGLES`, `testSceneOpenGL`, `testDrm*` and `testColorspaces`'s shader cases. `scripts/pi-kwin-gpu-tests.sh` runs those on the Pi 5 from a private copy of the test build. Each test starts its own KWin on the virtual backend with its own Wayland socket and D-Bus session. It runs under `flock ~/claude-gpu.lock command-fan-max --`. `testDrm*` is left out on the Pi: it needs the KMS device that the desktop's KWin holds.
* **On the Pi 5 (v3d render node, virtual backend, fan 4/4, 46-51 C).** Results are in `runs/kwin-build/pi5-gpu-tests.txt`:
  * `testP030Formats`: 25 of 25 passed.
  * `testSceneOpenGLES` (2/2), `testSceneOpenGL` (2/2) and `testSubsurface` (3/3) passed. These draw client surfaces through `SurfaceItem` and `ItemRendererOpenGL`, which 0003 changes.
  * `testFifo` (wp_presentation feedback, which 0001 changes): 8 of 9 cases on the first run. The failing case is `testFifo(24Hz)`, which waits only 100 ms for a frame at 41.7 ms per frame. A/B over five runs each (`scripts/pi-kwin-ab.sh`): patched 3 of 5 runs all-pass, unpatched 4 of 5. Both fail only the same 24Hz case, so the case is flaky on the Pi on both trees. It passed on both trees in the VM. Five runs can't rule out a small timing change, but on the virtual backend no surface is scanned out, so 0001 takes the same code path as stock KWin there.
  * `testColorspaces` crashes the same way on patched and unpatched builds, on the Pi and in the VM. Its non-GL cases pass (19), then `eglInitialize` fails for its surfaceless display and the test calls into the null display. That is a test and environment problem, and no patched code is involved.
* `testColorManagement` is skipped upstream in 6.6.2 ("v1 is forced because v2 breaks Firefox"), so the colour-representation protocol has no running upstream test.

**Artifact (built, not installed).** On the M5 it is in `~/Developer/command-build/command-os/work/claude-kwin-build/artifact/`. A copy is staged, not installed, on the Pi in `~/claude-kwin-artifact/`. `SHA256SUMS` is also in `runs/kwin-build/`.

```
419d8b07ed29c9b92ac655c8317c23e89099ebf36ef9db8817565f80b40e42aa  kwin-6.6.2-1.1-aarch64.pkg.tar.zst
8b7011f970b6d08b36dc691a8edd60dd5a0bdda0fb5676f97f89ad1873f9af3a  kwin_wayland
dd738d34f4874b3a3b0305e5bccd5f23c14dbf929dd4b5d8064aa7e5e36d3f01  libkwin.so.6.6.2
```

Install the whole package, not single files. 0001 and 0003 change the layout of classes in `libkwin` headers that KWin's own plugins also include, so swapping only `libkwin.so.6.6.2` and `kwin_wayland` is not safe. On the Pi, when the owner approves:

```
cd ~/claude-kwin-artifact && sha256sum -c SHA256SUMS
sudo tar -C / -cpf ~/kwin-6.6.2-1-files-backup.tar $(pacman -Qlq kwin | grep -v '/$' | sed 's,^/,,')
sudo pacman -U --noconfirm ~/claude-kwin-artifact/kwin-6.6.2-1.1-aarch64.pkg.tar.zst
sudo systemctl restart command-kde-console.service   # or log out and in: KWin loads at session start
```

Back to the stock package: `sudo pacman -S kwin`, which installs 6.6.2-1 from `extra`. Offline: `sudo tar -C / -xpf ~/kwin-6.6.2-1-files-backup.tar`. The tar restores the files but leaves pacman recording 6.6.2-1.1.

A load check on the Pi ran from a private folder, with no install and no compositor started. `kwin_wayland --version` printed `kwin 6.6.2` against the package's `libkwin.so.6` and the Pi's own libraries.

## KWin keeps old framebuffers (0006, package 1.2)

Reported problem: on the Pi, stock kwin_wayland 6.6.2 ended up holding about 48 1080p
buffers (393 MB of the 512 MB CMA pool) after many fullscreen Xwayland game runs, which
starves 4K video decode.

What holds the buffers, measured read-only on the Pi after the 00:33 KDE restart
(`runs/kwin-buffers/`, scripts `scripts/pi-buffer-snap.sh`, `scripts/pi-xwayland-buffer-run.sh`):

| dma-buf | made | held by | what it is |
|---|---|---|---|
| 22144, 22145 | 01:14:37 | KWin fds 57/64, v3d import, vc4 fb | KWin's current output swapchain (1920x1080 AR30) |
| 17292, 17293 | 00:33 | no process fd; v3d import and vc4 fbs still alive | KWin's previous swapchain, replaced at 01:14:37 and never freed |
| 23208 | after 01:14 | no fd, no importer; Xwayland's own v3d file (fd12, 8112 KiB shared) | Xwayland's own buffer, bounded (1-2, reused) |

- KWin side: `src/backends/drm/drm_plane.cpp:249-253` (`DrmPlane::setCurrentBuffer`) keeps
  the last four *distinct* framebuffers of each plane in `m_lastBuffers`
  (`drm_plane.h:113`) and never drops them, also not when the plane is turned off. With a
  two-buffer swapchain, a replaced swapchain is never pushed out of the list. vc4 debugfs
  shows 4 KWin framebuffers (fb 256, 258, 259, 261), only fb 259 on a plane. Across every
  plane KWin has used (primary, and overlays used for direct scanout of client buffers)
  this holds up to four buffers per plane. Upstream fixed it after 6.6.2 in KWin 12cb69bf
  ("backends/drm: make framebuffer caching less aggressive", KDE bug 513538).
- Xwayland side: three fullscreen glxgears runs under Xwayland (01:33-01:34) left KWin's
  counts unchanged (shared 36468 KiB before and after each run). Xwayland's own v3d file
  kept two 1080p buffers (16208 KiB) after the client exited and reused them on the next
  run: bounded, not a leak.
- Not explained by 0006: the previous swapchain's v3d import is still alive although its
  GraphicsBuffers are gone (KWin has no fds for 17292/17293). A framebuffer kept in
  `m_lastBuffers` holds only the vc4 GEM object, not the v3d import. So 0006 frees the
  framebuffer side; whether the CMA comes back also needs the v3d import released, and
  only the 1.2 build running on the Pi can show that (not installed).

0006 (`kwin/0006-drm-plane-framebuffer-release.patch`) backports 12cb69bf to 6.6.2: keep
the framebuffers of the last four page flips, none once the plane is off. It adds
`DrmTest::testFramebufferRelease` to the mock DRM test (swapchain flips, a new swapchain, a
direct-scanout episode, then the plane off; counts live mock framebuffers).

testMockDrm A/B on the Pi (03:12, under `~/claude-gpu.lock`, fan 4/4, 53 C;
`runs/kwin-build/pi5-testMockDrm-ab.txt`, script `scripts/pi-kwin-mockdrm-ab.sh`). The mock
replaces libdrm's KMS calls, so no mode is set and the desktop is untouched:

| build | testFramebufferRelease | whole testMockDrm |
|---|---|---|
| stock DrmPlane (0001-0005) | FAIL: 4 framebuffers live after a new swapchain, expected 2 | 15 pass, 1 fail, 1 skip |
| 0006 | PASS (2, 2, 2, then 0 when the plane is off) | 16 pass, 0 fail, 1 skip |

The skip is upstream's own (`testModeset(enabled)`). In the VM the mock test cannot run
(no /dev/dri). The test's framebuffers get a valid read fence, because `DrmFramebuffer`
otherwise asks the buffer's dma-buf for one and the test has no buffer. That changes only
the test: the 1.2 package binaries are unchanged.

Package 1.2 = 0001-0006, built and tested in the same flow as 1.1 (`scripts/build-kwin.sh`):
`runs/kwin-build/test-all-1.2.summary.txt`, checksums `runs/kwin-build/SHA256SUMS-1.2`.
Full suite: 127/159 pass for both 1.2 and 1.1, with the same 30 environment failures (no
GPU, no input devices, no session in the chroot). Two tests differed each way between the
runs (1.2: testButtonRebind, testKeyboardLayout; 1.1: testLockScreen,
testServerSideDecoration). Rerun one at a time on 1.2, all four pass, so they are flaky in
the parallel run and not caused by 0006.

Install (owner's decision, not done):

```sh
sudo pacman -U --noconfirm ~/claude-kwin-artifact/kwin-6.6.2-1.2-aarch64.pkg.tar.zst
```

### Reproducing package 1.2

The configure step reads [the ordered SHA-256 list](kwin/1.2.sha256).
Keep it with the six patches when copying the patch directory. Patch
0008 is a separate swapchain experiment on top of 0006. Including it in
the same directory used to change the package inputs silently.

December 19 host checks covered all seven patch formats, the six package
hashes, shell syntax and compilation and SPIR-V validation of all five
probe shaders. The Linux builder and device runs above are historical.
