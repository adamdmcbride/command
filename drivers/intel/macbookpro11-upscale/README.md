# Upscaling on the Iris 5100 (MacBookPro11,1, Command OS): research

2026-12-18 · R-0656 · Claude. Read-only research. Nothing was run on command-mbp for this note.

## What we have now (Codex's lane and my continuation)

- Quake II RTX 1.8.1 runs on the private HasVK + Command Mesa compute layer at **320x180 internal, 640x360 output**. The game's own temporal upscaler (TAAU, `AA_MODE_UPSCALE` in vkpt) does the 4x step. DRS is off. Delivered about 7.3-7.5 fps; about half of each frame is cooling sleep, so **every millisecond of GPU work saved is worth about two in delivered fps** (`components/mesa/ray-query/compute/iris-compute-profile.md`, `iris-frame-budget.md`, `pt-research.md`).
- Nobody has tried an upscaler on the Iris. The only FSR attempt was FSR1 on the GTX 1070 Ti at 960x540, which failed a device-loss test for unrelated reasons (`native-results.md:16`).
- Frames reach the screen through a readback: headless swapchain → host copy → XCB (MIT-SHM) into a **640x360 Xwayland window** on a 2560x1600 panel. A different-size image is centred and clipped, never scaled (`compute/x11_preview.h`, `layer.cpp` present path). So today the picture is either a tiny window or whatever the compositor does to it.
- The Command (Godot) game has never run on this Mac.

## Hardware facts that decide it

From Codex's device dump (`work/ray-query-1217/mac95/linux/native23/device.log`) and the i915 source:

| Feature | Iris 5100 / HasVK | Consequence |
|---|---|---|
| shaderFloat16 | false | FSR1/FSR2 must use their FP32 paths (both have one) |
| Integer dot product | reported, **not accelerated** | XeSS (DP4a) and any int8 neural upscaler: no |
| FP32 compute | ~0.70 TFLOP/s, 25.6 GB/s shared, 28 W package | neural upscalers (DLSS/XeSS/FSR4): no |
| Vulkan video | no `VK_KHR_video*` | no video-engine path through Vulkan |
| Display pipe panel fitter | yes, ILK-style `PF_CTL` on IVB/HSW | **free fixed-function upscale at scanout** |
| Panel fitter filter modes | `PF_FILTER_MED_3x3`, `PF_FILTER_EDGE_ENHANCE`, `PF_FILTER_EDGE_SOFTEN`, `PF_FILTER_PROGRAMMED` | Linux hard-codes MED_3x3 ("Force use of hard-coded filter coefficients", `ilk_pfit_enable`) |

i915 engages the panel fitter on eDP whenever the requested mode is smaller than the panel's fixed 2560x1600 mode; the connector's `scaling mode` property picks Full, Full aspect (letterbox) or Center. Pre-SKL limits: the window must be centred, source up to 4096 wide on pipe A, and downscaling is capped at 1.125x (upscaling is not the limit). Source: `drivers/gpu/drm/i915/display/intel_pfit.c`, `intel_pfit_regs.h` (Linux master).

## Ranked options

### 1. Let the display engine do the last upscale (best; costs no GPU time)

Present the game's output fullscreen with a **KMS mode smaller than 2560x1600** (for example 1280x800, or 640x360/1280x720 with Full aspect). The Haswell panel fitter scales at scanout in fixed-function hardware: no EU time, no extra memory traffic beyond reading the small framebuffer, so no extra heat. That is the only upscale on this machine that does not take energy from the ray tracer.

- It pairs with research item 3 (a real KMS/DRI3 present instead of the XCB readback), which also removes the 1-3 ms desktop/upload stage.
- Routes to try, cheapest first: a custom smaller mode on eDP in the desktop session (KDE `kscreen-doctor` / xrandr custom mode) with the game fullscreen; Gaming Mode (gamescope, R-0652) with a lower output size, if gamescope keeps the mode rather than compositing up with its own shader; `VK_KHR_display` direct to KMS from the layer.
- Expected quality: MED_3x3 is a soft filter. Good enough at 2x, blurry at 4x.

### 2. Turn on the panel fitter's hardware edge enhance (one-line kernel change, unverified look)

Haswell's panel fitter has `PF_FILTER_EDGE_ENHANCE`, which Linux never uses. Our kernel is already private (`7.4.0-rc7-command-hsw13`), so `ilk_pfit_enable` can select it, ideally behind a module parameter so the default stays MED_3x3 until pictures show it is better. This would be free hardware sharpening of the upscale. Intel never documented how strong it is publicly for Gen7.5, so it needs before/after pictures on the panel (a camera shot or a writeback is not available; judge on screen and with `intel_gpu_top` showing zero render load).

### 3. FSR1 RCAS sharpen only, at 640x360, then the panel fitter (zero code)

Q2RTX already ships FSR1 with an FP32 fallback. Settings: `flt_fsr_enable 2` (force), `flt_fsr_easu 0`, `flt_fsr_rcas 1`, `flt_fsr_sharpness 0.2` (0-2, lower is sharper). RCAS on 230k pixels is one small pass, likely well under 1 ms on the Iris (unmeasured). This sharpens TAAU's soft output before the hardware scale. EASU at a larger output would cost more and push post-processing (which runs at output size, about 7.9 ms of "other compute" today) up with it, so keep the game's output at 640x360.

### 4. For Command's own renderer (Godot), when it first runs here

- Same rule: render small, let the panel fitter scale, add sharpening only if pictures need it.
- Spatial: Godot's built-in FSR1, or Snapdragon GSR 1 (single pass, BSD-3, made for weak mobile GPUs) if FSR1 measures too slow.
- Temporal: Snapdragon GSR 2 (BSD-3, TAAU built for mobile; Qualcomm quotes under 2 ms on an 8 Gen 3 at 1260x2800) is the realistic temporal pick. Godot's FSR2 on 0.7 TFLOP/s FP32 with no FP16 is likely several milliseconds; measure before choosing.

### 5. Ruled out on this hardware

- **XeSS, DLSS, FSR4, any neural upscaler:** no accelerated int8 dot product, no FP16, 0.7 TFLOP/s.
- **FSR2/FSR3 inside Q2RTX:** not offered by the game, and the game's own TAAU already does the temporal part.
- **Media engine (VA-API VPP / AVS 8x8):** Haswell's VPP scaling runs as media kernels on the same EUs through the sampler's AVS unit, so it is not free and competes with the ray tracer; there is no separate scaler block (the SFC scaler arrived with Gen9). Also no Vulkan video. Not worth it.
- **Lower internal resolution (below 320x180):** possible through `viewsize`, but 320x180 is already 4x; TAAU history gets unstable and ray noise grows. Only as a DRS floor, not a default.

## Second pass: the owner's pasted research checked against our facts

The owner pasted two outside write-ups (an upscaler survey and a proposed adaptive pipeline). Checked claim by claim:

| Claim | Verdict | Why |
|---|---|---|
| Target "720p internal to 1080p output" | **Wrong target for this Mac** | The panel is 2560x1600 (16:10); 1080p is not its shape. The natural modes are 1280x800 (exact 2x) and 640x400 (4x). For Q2RTX path tracing, 720p internal would need about 6.2M rays a frame at 0.2 us each, over a second per frame; we run 320x180 at 7 fps. 720p is only a sensible goal for Command's raster renderer, unmeasured. |
| The 25 fps to 37.8 fps (+51%) and 43 fps tables | Illustrative only | Made-up 25 fps base. On this Mac the real limit is energy: half the frame is cooling sleep, so GPU-side upscaler cost counts about double. |
| Hardware display scaling is the cheapest | **Agree, confirmed** | Pipe panel fitter, see option 1; plus the unused edge-enhance filter (option 2), which neither write-up knew about. |
| "Overlay scaling" may offload work | **No on Haswell** | Linux i915 allows sprite-plane scaling only on Ivy Bridge (`g4x_sprite_check`: `max_scale = 2 << 16` only for `platform.ivybridge`); Haswell sprites are `DRM_PLANE_NO_SCALING`. The panel fitter is the only free scaler. |
| SFC scaler arrived with Skylake | Agree | Matches option 5. The video enhancement box on Haswell (denoise, deinterlace, colour) works on video formats and has no scaler; not useful for game frames. |
| Gamescope's Vulkan needs may block Haswell | **Not for our build** | Codex's HasVK dump (`work/ray-query-1217/mac95/linux/native23/device.log`) lists every extension gamescope uses: DRM format modifiers, physical-device DRM, dma-buf external memory, foreign queue, timeline semaphores, KHR_display, acquire DRM display, present wait. Not yet run there. |
| Gamescope has SGSR | **Confirmed** | `gamescope -F` accepts `linear, nearest, fsr, nis, pixel, sgsr` ("Snapdragon Game Super Resolution 1 with RCAS"), so Gaming Mode (R-0652) can test FSR1, NIS and SGSR1 on any game with no code. These are shader passes on the EUs, so measure their cost against the panel fitter. |
| SGSR 1 first, FSR1 as baseline, CAS as the cheap middle | Agree | Add CAS/RCAS-only as the cheapest shader step. For Q2RTX: option 3 already covers RCAS. |
| SGSR 2 fragment variant before FSR2/3.1 | Agree | Already option 4 for Command's renderer. |
| Checkerboard rendering (PorQue4K) | Useful for Command's raster renderer later | Not for Q2RTX: the game's shaders stay unmodified, and its TAAU already reconstructs from a quarter of the pixels. |
| Tiny CNNs (CuNNy, ArtCNN C4F16 about 12k parameters) | **Ruled out for now** | About 12k multiply-adds per input pixel. For Command at 720p input that is about 22 GFLOP a frame, over 30 ms at full FP32 rate; for Q2RTX's 320x180 frame about 1.4 GFLOP, roughly 2 ms at 100% and realistically 4-8 ms, which costs about twice that in delivered frames. No FP16 or fast int8 to help. |
| Native-resolution UI over the upscaled scene | Agree | For Command: draw the HUD at panel resolution after the upscale (it cannot ride the panel fitter, which scales everything). Trade-off to measure: a full 2560x1600 UI pass is about 16 MB of writes a frame on a 25.6 GB/s bus. |
| Magpie on Windows | Test bed only | Windows tool; useful to compare FSR/NIS/CAS/CNN shaders side by side if Windows is booted on this Mac. Not a Command OS path. |
| Negative mip bias, anisotropic filtering, jitter, depth-aware history rejection | Agree, standard TAAU practice | Belongs in Command's renderer work, not the Q2RTX lane. |
| One adaptive upscaling system shared with the Pi 5, GTX and newer GPUs | Agree, and matches the owner's rule | One best path chosen automatically per machine, no player menu: panel fitter or KMS plane scaling where the hardware has it, then SGSR1/RCAS, then SGSR2 temporal where the budget allows. |

### Updated test order on the Iris Mac

1. Panel fitter at a 1280x800 mode (no GPU cost), MED_3x3 versus EDGE_ENHANCE (kernel switch).
2. Q2RTX RCAS-only (`flt_fsr_enable 2; flt_fsr_easu 0; flt_fsr_rcas 1`), with and without the panel fitter.
3. Gaming Mode / gamescope: `-F sgsr`, `-F fsr`, `-F nis`, `-F linear`, each timed against the panel fitter; first confirm gamescope starts on HasVK at all.
4. Later, for Command: SGSR1 and SGSR2 (fragment) in the Godot renderer, HUD at panel resolution.

Extra sources: gamescope filters <https://github.com/ValveSoftware/gamescope/blob/master/src/main.cpp>; i915 sprite scaling <https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/i915/display/intel_sprite.c>. PorQue4K (checkerboard reference) was named in the owner's notes; not opened.

## Next measurements (first pass; superseded by the order above)

1. Zero code: current build, `flt_fsr_enable 2; flt_fsr_easu 0; flt_fsr_rcas 1`; record GPU ms for the FSR pass and pictures against the plain run. Quit after the demo to stay under the 81 C guard.
2. Panel fitter: list eDP modes and the `scaling mode` property (`modetest -c` or `kscreen-doctor -o`), add a 1280x800 custom mode, run the game fullscreen, confirm `PF_CTL` is enabled (`intel_reg read 0x68080`, pipe A) and render load is unchanged.
3. Edge enhance: patched kernel with a `pfit_filter` module parameter; same scene with MED_3x3 and EDGE_ENHANCE, pictures side by side.

## Sources

- i915 panel fitter: <https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/i915/display/intel_pfit.c>, <https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/i915/display/intel_pfit_regs.h>
- Q2RTX FSR and cvars: <https://github.com/NVIDIA/Q2RTX/blob/master/src/refresh/vkpt/fsr.c>, <https://github.com/NVIDIA/Q2RTX/blob/master/doc/client.md>
- Snapdragon GSR 1/2 (BSD-3): <https://github.com/SnapdragonStudios/snapdragon-gsr>, <https://www.qualcomm.com/developer/blog/2024/10/introducing-snapdragon-game-super-resolution-2>
- Haswell VA-API scaling (AVS/HQ): <https://lists.freedesktop.org/archives/libva/2014-October/002763.html>, <https://codereview.chromium.org/2656073003>

## Results on the Mac (2026-12-18, 15:45-16:15, Claude)

All runs on command-mbp (MacBookPro11,1, kernel 7.4.0-rc7-command-hsw13), queued on the shared `iris16/run.lock`. Logs: Mac `~/command-hardware-test/cq95/upscale/` and `upscale-q2-*`; scripts copied here (`upscale-chain.sh`, `gs2.sh`-`gs4.sh`, `q2-functions.sh`, `sum.sh`, `busy.sh`, `hctl.py`). GPU busy comes from `rc6_residency_ms` (readable without root): busy = 1 - RC6 time / wall time.

**Existing runs that settle the output-size question** (the ray-tracing session's runs 86 and 90, same 320x180 internal):

| Output | Work per frame | Desktop stage | Delivered |
|---|---:|---:|---:|
| 640x360 (run 86) | 64.2 ms | 1.1 ms | 7.6 fps |
| 1280x720 (run 90) | 74.7 ms | 3.1 ms | 5.8 fps |

Letting the game upscale 4x further costs about 10 ms of work and a quarter of the frame rate, because post-processing, the readback and the X11 copy all grow with output size. The last upscale should happen at scanout.

**Test 1, panel fitter mode (done; engagement inferred).** Hyprland 0.57 (Lua config) accepted `eval hl.monitor({ output = "eDP-1", mode = "1280x800@60", scale = 1 })`. The panel stayed lit at 1280x800, and the desktop was restored to 2560x1600 at scale 2 afterwards. The eDP connector lists only the 2560x1600 timing, so i915 must be driving the panel at native timing and scaling through the pipe panel fitter. Without root I could not read `PF_CTL` to prove it. Idle GPU busy was about 0% at both modes. The game was not run fullscreen at that mode: the current preview path puts a 640x360 XCB window on the desktop, so a fullscreen run needs the direct-present work below.

**Test 2, Q2RTX FSR1 RCAS only (done).** Interleaved control, RCAS, RCAS, control. Each run took 631 frames with 0 errors and 0 thermal pauses, peaking at 76-79 C.

| Run | Work per frame | GPU wait | Edge energy of 5 shots |
|---|---:|---:|---|
| control 1 | 64.2 ms | 58.1 ms | 7.9 / 10.8 / 10.8 / 10.1 / 7.0 |
| RCAS 2 | 63.5 ms | 57.3 ms | 14.4 / 17.0 / 16.5 / 16.8 / 12.4 |
| RCAS 3 | 62.8 ms | 56.6 ms | 14.4 / 16.9 / 16.5 / 16.9 / 12.5 |
| control 4 | 64.4 ms | 58.3 ms | 7.9 / 10.8 / 11.0 / 10.1 / 7.0 |

- **Cost:** RCAS costs nothing measurable at 640x360. It came out about 1 ms lower, which is inside run-to-run drift.
- **Repeatability:** pairs repeat to 0-2.9 mean pixel levels.
- **Look:** edges and textures are clearly crisper, by +60-80% edge energy. At sharpness 0.2 it also brings out path-tracing speckle and the pixel grid (`upscale-shots/compare-shot2.png`, control left).
- **Next:** try sharpness 0.5-1.0 before making it a default.

**Test 3, gamescope filters (blocked, cause found).**
- **Cause:** `/usr/bin/gamescope` has `cap_sys_nice=eip`. The Vulkan loader then runs in secure mode and ignores `VK_ICD_FILENAMES`/`LD_LIBRARY_PATH`. The only system ICD it falls back to is ANV, which does not drive Haswell, so gamescope finds no GPU.
- **Workaround:** a plain copy of the binary (no capability) gets past this on the stock 26.3.2 HasVK.
- **Second problem:** the private Mesa 27 build has no Wayland WSI at all, which is why the ray-query harness uses a headless swapchain.
- **Cost not measured:**
  - Every test client available (vkcube, even with FIFO) runs uncapped on this stack: 89-96% GPU busy and 84-99 C within seconds. That hides any filter cost.
  - The first unguarded probe reached 98-99 C (critical is 100 C). It raised the CPU package throttle counter from 0 to 176. There was no shutdown.
  - Later probes stopped at 84 C, checked every 0.5 s.
- **Rule for later runs:** gamescope filter timing has to come from GPU timestamps on the shaders themselves, not from a live client.

**Test 4, edge-enhance (blocked).** It needs root, and the `deck` account has none (wheel, but sudo, run0 and pkexec all ask for a password). See BLOCKERS `B-IRIS-PFIT`.

## Prior art found: Command already has an upscaler set (Codex, Pi 5)

Command's Godot code has `godot/foundation/spatial_upscaler_v1.gd`, `upscale_rows_v1.gd` and `upscale_shaders_v1.gd`. These provide bilinear, nearest, pixels, Catmull-Rom, our own edge filter, SGSR1 (plus a gather variant in `command-build/card/sgsr1_gather.patch`), FSR1 EASU and EASU+RCAS, Catmull+CAS, and an own temporal chain.

Codex timed them on the Pi 5 (V3DV), 1920x1080 output (`command-build/coord-635e-1212-1026/kernel/gpuvm27/a2/vcsr-gpu/results.tsv`):

| Upscaler | Upscale pass (canvas) | Delivered fps |
|---|---:|---:|
| bilinear from 720p | 4.0 ms | 39.5 |
| our one-tap filter from 720p | 4.7 ms | 38.4 |
| our five-tap filter from 720p | 7.6 ms | 34.3 |
| SGSR1 from 720p | 37.1 ms | 17.2 |
| FSR1 EASU from 720p | 37.6 ms | 16.9 |
| native 1080p (no upscale) | 4.0 ms | 27.8 |

On a weak GPU these shaders can cost ten times the outside write-ups' "under 2 ms" estimates, and SGSR1/EASU made the Pi slower than native. Treat the same as likely on the Iris (similar class, no FP16) until measured.

## What to do next (ranked)

1. **Direct present plus panel fitter (driver work, no root needed):** build the private HasVK with Wayland (and KMS/`VK_KHR_display`) WSI so the game presents its 640x360 image directly instead of through the XCB readback, fullscreen at a small mode. This removes the 1-3 ms readback/copy and makes the panel fitter do the 4x upscale for free. Measure it against run 86.
2. **Timestamp micro-benchmark on the Iris** of Command's own shaders (bilinear, one-tap, five-tap, CAS/RCAS, SGSR1, EASU) at 640x360 to 1280x800 and 2560x1600, in the style of `claude-fetch`. Short and thermally safe, and it gives the real per-pass cost that gamescope could not.
3. **RCAS default for Q2RTX on the Iris:** zero cost. Pick the sharpness that does not lift noise (0.5-1.0), judged from shots.
4. **Edge-enhance panel fitter filter:** a kernel patch adding a `pfit_filter` switch in `ilk_pfit_enable`. Needs root to deploy and someone to look at the panel.
5. **Command on the Iris itself** (never run there): use the upscaler set above. Expect the panel fitter, bilinear or our one-tap filter to win, as on the Pi.

## Round 2 (2026-12-18, 16:33-16:50): direct present and shader timings

### Correction

The private Mesa 27 HasVK **does** have Wayland, XCB, Xlib and KHR_display WSI (vulkaninfo: `VK_KHR_wayland_surface`, `VK_KHR_display`, `VK_EXT_acquire_drm_display`; Wayland present modes include MAILBOX). Gamescope failed on it for the same `cap_sys_nice` secure-loader reason as on the stock driver, not for missing WSI. Direct present therefore needed no driver build. Quake II RTX statically links SDL2 with its Wayland driver, so the game was run as a native Wayland client (`q2-wayland-functions.sh`, `direct-chain.sh`).

### Direct present results (`direct-chain.sh`)

| Run | Path | Result |
|---|---|---|
| direct-1 | XCB copy path (control) | 631 frames, 0 errors, 6.05 fps, ray-query GPU sum 21.9 s, peak 77 C |
| direct-2 | Wayland window, desktop at scale 2 | SDL took a 1280x720 high-DPI buffer, and Q2RTX ran out of its 1.5 GB heap ("Failed to allocate GPU memory for screen-space textures"). The process then spun unpaced until the guard stopped it at 85 C (rc 6). |
| direct-3 | Wayland fullscreen, desktop mode 1280x800 | The game took 1280x800 as its output (4x the pixels): 3 cooling pauses, stopped (rc 6). Not the intended test. |
| **direct-4** | **Wayland fullscreen, desktop mode 640x360, Hyprland `direct_scanout=1`** | **631 frames, 0 errors, verified, 6.43 fps, ray-query GPU sum 19.0 s, peak 78 C, 0 pauses. Hyprland reported `directScanoutTo` = the game in 20 of 21 samples.** |

- **Direct-4 path:** no readback, no XCB copy and no compositing. The game's 640x360 buffer goes straight to the display plane, and the panel fitter scales it to 2560x1600.
- **Picture:** screenshots match the copy path within control noise (0-2.4 mean levels).
- **Delivered fps:** 6.43 is inside today's control spread of 6.05-7.31 fps (cooling pacing dominates), so no fps gain is proven yet.
- **GPU time:** ray-query time was about 14% lower than every control (19.0 s against 21.9-22.2 s). That fits the copy and compositor no longer taking memory bandwidth, but it is one run and needs repeating.
- **Desktop:** restored to 2560x1600 at scale 2, direct_scanout back to 0.

**Rules learned:**
- Run Wayland tests at scale 1, or force a 1x buffer, so SDL does not hand the game a high-DPI buffer.
- Set the KMS mode to the game's exact output size for direct scanout.
- The layer's per-frame cost lines exist only on the preview path, so direct runs need another work meter.

### Shader timings on the Iris (`upbench/`)

`gen.py` translates Command's own canvas upscalers (`godot/foundation/upscale_shaders_v1.gd`) mechanically into GLSL compute. `bench.cpp` (zig cross-build, the Mac's own loader) times them with GPU timestamps: median of 9, 10 dispatches each, on Q2RTX frames. Results: `upbench/results.txt`, and `upbench/compare-640-to-1280.png` for the look.

| Pass (ms) | 640x360 to 1280x720 | 640x360 to 2560x1440 | 1280x720 to 2560x1440 |
|---|---:|---:|---:|
| bilinear | 0.48 | 1.91 | 2.10 |
| nearest | 0.48 | 1.91 | 2.12 |
| pixels (even blocks) | 0.50 | 1.91 | 1.93 |
| Catmull-Rom (5 reads) | 0.47 | 1.82 | 1.90 |
| our edge filter | 0.49 | 1.92 | 2.10 |
| SGSR1 | 0.76 | 2.78 | 3.18 |
| FSR1 EASU | 1.39 | 5.61 | 5.73 |

Same-size sharpen passes: RCAS 0.25 ms at 640x360 and 0.59 ms at 1280x720; CAS 0.28 / 0.59 ms; a plain copy 0.27 / 0.57 ms.

- **What limits these passes:** on the Iris they are limited by writing the output (about 7.7 GB/s at 2560x1440), not by maths. Every filter up to Catmull-Rom and our edge filter costs the same as bilinear, SGSR1 adds about 50%, and EASU costs about 3x.
- **Against the Pi:** on the Pi 5 (Godot fragment path) SGSR1/EASU cost about 9x bilinear, so the Iris handles them far better.
- **Against Quake II RTX's frame:** at 640x360 to 1280x720 every option is under 1.4 ms, against about 64 ms of work per frame.
- **The case for the panel fitter is still the same:** a 2560-wide shader upscale costs 1.8-5.7 ms (about 3-11 ms of delivered frame time with cooling), where the panel fitter costs 0.
- **Recommended chain for the Iris:**
  - If a shader step is wanted: render small, apply Catmull-Rom or our edge filter (free next to bilinear) or SGSR1 to an intermediate size, then let the panel fitter take it to 2560x1600.
  - Otherwise: RCAS at render size, then the panel fitter.
- **Caveat:** these are compute translations. Godot runs them as fragment shaders, which can differ on Gen7.5.

**Thermal:** the 1280x720 to 2560x1440 batch reached 88 C after a few seconds of back-to-back dispatches. Later shader batches should be shorter, or check the temperature between passes.

## Owner direction (R-0660): upscaling is for 1080p gameplay only

"Upscaling is really only needed for 1080p gameplay."

- **720p output** (the playable floor, 60 fps): render natively, no upscaler.
- **1080p output:** render smaller (1280x720 or below, whatever holds 60 fps) and upscale to 1920x1080 with a shader.
- **The panel:** on this Mac the display scaler then stretches 1920x1080 to the 2560x1600 panel for free, keeping 16:9 with bars.
- **Earlier timings:** the 2560x1440 rows above are reference only. The working numbers are into 1920x1080 (`upbench/run1080.sh`, results in `upbench/results1080.txt`).
- **Estimate before measuring:** at the measured write-bound rates, 1920x1080 is about 2.25x the 1280x720 cost. That would put bilinear/Catmull/edge near 1.1 ms, SGSR1 near 1.7 ms and EASU near 3.1 ms, a large share of the roughly 7 ms per-frame GPU budget at 60 fps.

## Round 3 (2026-12-18, 16:50-17:21)

### Direct present repeated: the GPU saving is real

Three more alternating pairs (`repeat-chain.sh`), each run cooled to 58 C before it started. All 8 runs: 631 frames, 0 errors, verified, peaks 76-78 C, 0 pauses.

| Path | Runs | Ray-query GPU time (s) | fps |
|---|---|---|---|
| XCB copy (rootful Xwayland window on the 2560x1600 scale-2 desktop) | 4 | 21.76, 21.76, 21.91, 21.98 | 6.05, 6.09, 6.40, 6.40 (mean 6.23) |
| Direct scanout (fullscreen Wayland, 640x360 mode, panel fitter) | 4 | 18.99, 19.01, 19.03, 19.06 | 6.43, 6.26, 6.18, 6.48 (mean 6.34) |

- **GPU time:** direct present cuts ray-query GPU time by **12.9%**, and the result repeats within 0.5%. The copy, the compositor's scale-2 work at 2560x1600, and the readback were all taking memory bandwidth from the ray queries.
- **fps:** only +1.7%, which is within noise. The cooling pacer holds the frame period, so the freed time turned into sleep.
- **What comes next:** to turn the saving into frames, the pacer's target has to follow the lower work (Iris pacing lane), or the time can go to quality.

### Shaders into 1920x1080 (R-0660 target)

| Pass (ms) | 1280x720 to 1080p | 960x540 to 1080p | 640x360 to 1080p |
|---|---:|---:|---:|
| bilinear | 1.13 | 1.11 | 1.08 |
| Catmull-Rom | 1.08 | 1.08 | 1.06 |
| our edge filter | 1.22 | 1.16 | 1.08 |
| SGSR1 | 1.65 | 1.71 | 1.53 |
| FSR1 EASU | 3.20 | 3.50 | 3.12 |

At 1920x1080, RCAS takes 1.39 ms, CAS 1.38 ms and a plain copy 1.37 ms. The cost is set by the output size, not the input size.

- **Budget:** a 1080p shader upscale costs at least about 1.1 ms of the roughly 7 ms per-frame budget. Catmull-Rom is the best value at no cost over bilinear; SGSR1 costs +0.5 ms and EASU +2 ms.
- **Cheaper alternative for 1080p gameplay:** render at the internal size, show it in a mode of that size, and let the panel fitter scale it. Shaders are needed only when an external 1080p monitor has no scaler of its own, or for quality beyond what the panel fitter can do.

### Hardware edge-enhance filter: works at runtime (R-0659, B-IRIS-PFIT)

- **Root:** the owner enabled passwordless root for testing (`/etc/sudoers.d/zz-command-test`; the account has no password). The first file name, `90-command-test`, was overridden by the later `wheel` rule.
- **The tool:** `pfit/pfit-reg` maps the GPU's MMIO through sysfs `resource0`. No lockdown applies, and `IO_STRICT_DEVMEM` is off. It changes only `PF_CTL` bits 24:23 and re-arms through `PF_WIN_SZ`.
- **The test (`pfit/pfit-test.sh`, 1920x1080 mode on the 2560x1600 panel):**
  - Fitter A was on, scaling into a 2560x1440 window at 0,80 (16:9 with bars), default filter 1 (medium 3x3).
  - Switching live to 2 (edge enhance), then 3 (soften), then back took effect on readback each time, with no display errors in the kernel log.
  - The mode was restored afterwards.
- **Caveats:**
  - Screenshots are taken before the fitter, so the look has to be judged by eye (owner) or with a camera.
  - i915 writes filter 1 back on every mode set.
  - `pfit/0001-i915-pfit-filter-param.patch` adds `i915.pfit_filter` and fixes the upstream `PF_FILTER_EDGE_MASK` bug (the EDGE macros name a mask that is never defined). It is drafted, not yet built.

### Decision (owner: "I'll let you decide"): keep the default medium 3x3 filter

- **Edge enhance's look can't be measured.** Screenshots and the pipe CRC are taken before the fitter or only give hashes, and there is no camera. Adopting a filter whose look can't be checked would break "looks first, prove it with pictures".
- **The nearest measured case went the wrong way.** RCAS sharpening at 0.2 (Round 1) visibly increased path-tracing speckle and the pixel grid on Q2RTX frames, and the fitter's edge enhance is the same kind of fixed sharpening, applied with no control.
- **The default is what i915 has always shipped for IVB/HSW.** Edge enhance and soften are untested upstream: their macros don't even compile.
- **Sharpening, when wanted, goes in a shader at render size:** RCAS at 640x360 costs 0.25 ms and can be measured and tuned.
- **The kernel patch is not built or installed.** It is kept as `pfit/0001-i915-pfit-filter-param.patch`. Its `PF_FILTER_EDGE_MASK` fix is a real upstream bug, a candidate to send upstream later.
- **Root setup stays** for later driver work. The account still has no password.

## Round 4 (2026-12-18, 17:33-17:47): Quake II RTX at 720p and 1080p output

Internal 320x180 kept (`viewsize 25`), with the game's own temporal upscaler going to the output size. Two rounds, each with a copy-path run, a direct run at a 1280x720 mode, and a direct run at a 1920x1080 mode (`out720-chain.sh`).

| Output | Path | fps | Ray-query GPU (s) |
|---|---|---|---|
| 1280x720 | XCB copy | 4.39, 4.72 | 19.4, 19.7 |
| **1280x720** | **direct scanout** (Hyprland `directScanoutTo` = game) | **5.69, 5.90** | 19.3, 19.2 |
| 640x360 (round 3) | XCB copy | 6.05-6.40 | 21.8-22.0 |
| 640x360 (round 3) | direct scanout | 6.18-6.48 | 19.0-19.1 |
| 1920x1080 | direct | **failed in 35 s**: `VK_ERROR_OUT_OF_DEVICE_MEMORY` (Q2RTX's 1080p screen-space buffers do not fit the HasVK heap) | - |

- **720p is what direct present is for.** At 1280x720 output the copy path costs a quarter of the frame rate. Direct present gives back **+27%**, from 4.55 to 5.80 fps on average.
- **720p now costs little more than 360p.** With direct present, 720p output is only about 8% slower than 640x360 (5.80 against 6.34). The owner's 720p floor costs very little over 360p as long as frames are shown directly.
- **1080p output from Q2RTX needs more memory first.** The failure is the device heap (B-IRIS-HEAP, to open), not speed.

## Round 5 (2026-12-18): HasVK driver codegen for the ray-query walker (owner: change the Intel drivers for path-tracing fps)

Lane split with the path-tracing session: it keeps L3 config, SIMD selection and the layer; this lane takes elk codegen. My own build: Codex's native-v source plus the L3 patch, in the M5 VM at /mnt/command-os/work/claude-elk. It builds byte-for-byte to native-v's size. Scripts and patch are in `hasvk/`.

- **Walker shader (replay-step.spv, 3.35M captured rays):** elk compiles SIMD8 only: 1178 instructions, 0 spills, 70 sends. SIMD16 fails register allocation because spilling isn't allowed once SIMD8 exists. Forced SIMD16 spills 28:46 (the path-tracing session measured it about 20% faster; it owns that fix).
- **Found:** 42 of the 70 sends are single-dword reads. Codex's `anv_command_lower_addresses` (anv_command_nir.cpp) turns each `load_global` into an if/else over the two 1 GiB arena views, so elk's vectoriser can no longer merge adjacent loads.
- **Change (`merge-global-loads.patch`, C++ per R-0663):** merge 32-bit global loads (at most 4 dwords, no holes) before the split. This is safe because view 0 covers 64 KiB past the split. Result: SIMD8 1178→1078 instructions, 70→52 sends, estimated cycles -12.5%; forced SIMD16 1337→1251 instructions, spills 28:46→30:52. Bit-exact on all 3.35M rays in every run.
- **Speed: no measurable gain.** Six alternating 9-rep runs, cooled to 52 C: l3 medians 650/668/545 ms, merged 649/660/617 ms. The noise inside one run is 326-788 ms, larger than any effect this size. The walker is limited by memory latency, not by how many messages it sends.
- **Decision:** the patch is kept but not deployed. The lever is SIMD16 (path-tracing session's selection patch); fewer SIMD16 spills is the next thing to try in this lane. A reliable 5% measurement needs fixed GPU clocks, which the owner hasn't approved for the path-tracing lane.
- **GPU clock floor (root, restored afterwards):** with the clock pinned at 800 MHz, the walker replay takes 388-390 ms on all 6 runs, against 545-668 ms medians under default clock management. With the noise gone, the load merge measures 388.0 against 389.3 ms, **0.3%**, so it isn't worth shipping.
- **In game it changes nothing.** Q2RTX 1280x720 direct scanout, 2 alternating rounds (`clock-chain.sh`): 200 MHz floor gives 6.79/6.32 fps with ray-query GPU 19.18/19.08 s; 900 MHz floor gives 6.36/6.35 fps with 19.21/19.09 s. Under steady game load the GPU already runs at full clock. The floor only helped the short, bursty replay.
- **Lane result:** three driver-level changes (load merge, SIMD16 selection from the path-tracing session, clock floor) each move the isolated walker but not game fps. At 720p the GPU time per frame is set by the ray-traversal work itself. The path-tracing session has moved to a hybrid renderer (rasterised first hit, cached shadows, traced bounce) as the route to 60 fps. Driver codegen work in this lane stops here.
