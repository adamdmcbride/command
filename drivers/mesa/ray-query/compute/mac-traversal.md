# M5 Max paired traversal and Linux Mac game tests

17 December 2026 · [Run files](../../../../work/ray-query-1217/mac92/) · [Previous results](mac-indirect.md)

## Quake II RTX on the M5 Max

Command gained **4.13%** in median frame rate. Apple still delivered **44.6% more FPS**. Both used the same unmodified path tracer and scene. Apple passed Vulkan ray queries to Metal through Mesa KosmicKrisp. Command lowered the same queries to GPU compute through the same driver. These are game measurements, with no claim about hardware utilization.

| Query path | Four 631-frame runs in order within path, FPS | Median FPS | ms from median FPS | Direct ms | Indirect ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Apple | 201.40, 202.24, 202.18, 201.73 | 201.95 | 4.95 | 0.531 | 0.841 |
| Previous paired | 134.06, 134.28, 134.34, 133.91 | 134.17 | 7.45 | 1.053 | 3.007 |
| Revised paired | 139.91, 139.63, 139.79, 139.60 | 139.71 | 7.16 | 0.998 | 2.831 |

The indirect pass saved **0.176 ms (5.85%)**. Its remaining gap of 1.99 ms accounts for much of the 2.21 ms difference in frame time. The dispatch includes the game's own shading. Profile timestamps were taken separately, with two groups of 575 observations per path and pass. FPS excludes profiles, screenshots and instrumentation. Runs were interleaved under the exclusive M5 GPU lock. The image-only runs used shared slots. The Vulkan device report was reused after comparing identical runtime checksums with the previous series.

[Verified run order](../../../../work/ray-query-1217/mac92/ordered-pr111.tsv) · [Raw times](../../../../work/ray-query-1217/mac92/m5/log/pr111.log) · [Pass timings](../../../../work/ray-query-1217/mac92/passes.tsv) · [Settings](../../../../work/ray-query-1217/mac92/m5/log/ctnopeer3/args) · [Hardware](../../../../work/ray-query-1217/mac92/m5/log/driver.txt) · [Runtime](../../../../work/ray-query-1217/mac92/m5/log/runtime-pr111.sha256) · [Assets and shaders](../../../../work/ray-query-1217/mac92/m5/log/verified-pr111)

### What changed

The [paired walker](walker.cpp) uses the link-kind test that already ends box descent to handle an exhausted tree. Zero is reserved because the header precedes all child storage. A zero link restores the saved top-level state or finishes before any leaf access. The previous unpaired traversal is unchanged. There are no scene, shader-name or game checks. The build setting remains `COMMAND_QUERY_PAIR_SLAB=ON` during header generation.

The `nopeer` runs use the new exit condition alone. Keeping the sibling link in a register and a separate branchless leaf advance did not improve this result. The fixed, revised and sibling-carrying versions returned identical buffers on a captured 3,351,129-ray frame. Both paired and unpaired configurations passed 93 local CTest cases each across 23 input modules. The generated normal, proof and both transform variants matched the game-tested shader headers byte for byte. These are build and shader checks, separate from Vulkan conformance tests.

[Candidate runs](../../../../work/ray-query-1217/mac92/ordered-pr108.tsv) · [Ablation](../../../../work/ray-query-1217/mac92/ordered-pr110.tsv) · [Previous digest](../../../../work/ray-query-1217/mac92/m5/log/cqr92b/bin.sha256) · [Revised digest](../../../../work/ray-query-1217/mac92/m5/log/cqr92c/bin.sha256) · [Replay](../../../../work/ray-query-1217/mac92/m5/log/cqr92c/nopeer.log) · [Paired tests](../../../../work/ray-query-1217/mac92/check-ON.tests.final) · [Unpaired tests](../../../../work/ray-query-1217/mac92/check-OFF.tests.final)

### Image quality

The same one-bounce demo with caustics enabled rendered at 960×540 internally. VSync and dynamic resolution were off. LDR FLIP used all 1280×720 output pixels at 67.02 pixels per degree. Each path produced two runs at waits 60, 120, 210, 300, 400, 500 and 600. Neither exposure nor masking was adjusted. Lower scores are closer.

| Comparison | Pairs | Mean FLIP |
| --- | ---: | ---: |
| Apple vs revised | 14 | 0.010054 |
| Apple vs previous | 14 | 0.011474 |
| Apple repeat | 7 | 0.009816 |
| Revised repeat | 7 | 0.009330 |
| Previous repeat | 7 | 0.011862 |

The new comparison had 128 of 6,451,200 pixel positions with FLIP ≥ 0.10 in both mixed pairs and < 0.01 in both self-pairs. The previous traversal had 127 under the same controls. These cutoffs describe repeated differences. They do not certify equal quality. The earlier pickup errors remain below 0.002 in the two revised pairs. The persistent spot at (757,200) still measures 0.27426 and 0.27430. Full-frame means alone would obscure it.

[Capture order](../../../../work/ray-query-1217/mac92/ordered-pr112.tsv) · [Revised FLIP](../../../../work/ray-query-1217/mac92/winner/score.tsv) · [Previous FLIP](../../../../work/ray-query-1217/mac92/control/score.tsv) · [Revised counts](../../../../work/ray-query-1217/mac92/winner/coverage.tsv) · [Previous counts](../../../../work/ray-query-1217/mac92/control/coverage.tsv) · [Pickup 1](../../../../work/ray-query-1217/mac92/winner/pickup1.tsv) · [Pickup 2](../../../../work/ray-query-1217/mac92/winner/pickup2.tsv) · [Spot](../../../../work/ray-query-1217/mac92/winner/spot.tsv)

#### Where the rays diverge

An independent instrumented run at wait 60 recorded the incoming ray origins and directions and the returned hit data. At invocation (284,150,0) both paths sent the same primary ray to primitive 1582. Their triangle coordinates matched. The reported distances differed by about 0.000031 world units. Calculating the intersection directly on an axis-aligned plane corrected this one distance, but it left the FLIP peak in place and worsened average depth agreement across the replay. Neither distance variant was adopted.

Before the next traversal the lighting shaders already supplied **different** origins and directions. The X coordinates were 428.20810 and 428.61130. The indirect hits on primitives 1647 and 1570 therefore compare different rays. The game's temporal gradient pass can replace a point and its sampling seed from history. The next useful trace is the preceding frame's 3×3 luminance selection and the input history feeding it. The precise cause of this divergence remains open. Forcing the paths to share an application seed or overriding the game's lighting would invalidate the comparison.

[Diagnostic trace](../../../../work/ray-query-1217/mac92/bounce.txt) · [Plane calculation](../../../../work/ray-query-1217/mac92/inspect.txt) · [Plane FLIP](../../../../work/ray-query-1217/mac92/plane-flip/spot.tsv) · [Reciprocal FLIP](../../../../work/ray-query-1217/mac92/flat-flip/spot.tsv) · [Common-surface replay against Apple](../../../../work/ray-query-1217/mac92/m5/log/cqr92c/compare.tsv)

Across 2,048 primary queries in the 32×32×2 region, every primary primitive ID matched. The later bounce origins differed by more than 0.001 world units on two invocations. One indirect primitive differed. A separate diagnostic with the denoiser off eliminated those two large origin differences and the indirect ID mismatch, including at the spot. Disabling it also changes camera jitter. This isolates a dependence on the rendering mode without proving a single cause. All FPS and FLIP comparisons above used the regular denoiser.

[Inputs with filtering](../../../../work/ray-query-1217/mac92/inputs-on.tsv) · [Diagnostic inputs without filtering](../../../../work/ray-query-1217/mac92/inputs-off.tsv) · [Diagnostic spot](../../../../work/ray-query-1217/mac92/bounce-off.txt) · [Diagnostic settings](../../../../work/ray-query-1217/mac92/m5/log/csorigin2/args)

A private compiler test requested separate rounding of floating-point adds, subtracts and multiplies in lowered query modules. The [test](../../../../work/ray-query-1217/mac92/ordered-pr115.tsv) returned 0.010889 mixed mean FLIP and [400 repeated high-error positions](../../../../work/ray-query-1217/mac92/exact-flip/coverage.tsv) under the same criteria. The [same peak](../../../../work/ray-query-1217/mac92/exact-flip/spot.tsv) remained. This experiment is excluded from the production source.

## x86-64 Linux Mac

The stock [Quake II RTX 1.8.1 Linux release](https://github.com/NVIDIA/Q2RTX/releases/tag/v1.8.1) was verified by SHA-256 and run privately on the Intel Mac using a fresh home directory each time. The physical Pi stayed offline. Linux GPU jobs used the existing exclusive test lock.

- **Full game on the Iris 5100** — The built-in OpenGL raster renderer ran the entire 631-frame demo offscreen, using Mesa 27.0.0-devel. The game identified the GPU by name. This is a separate renderer control. [Device and completion](../../../../work/ray-query-1217/mac92/linux/raster10/quake2rtx/baseq2/logs/console.log) · [Frame](../../../../work/ray-query-1217/mac92/linux/raster10/quake2rtx/baseq2/screenshots/quake000.png)
- **Path-tracing queries on the Iris 5100** — Command HasVK replayed the revised GPU shader on 3,351,129 recorded rays from 23 acceleration structures. Zero visibility or closest-ID mismatches against the M5 compute capture. The Iris result matched the previous Iris output byte for byte. HasVK reports incomplete Haswell support. This test imported ray and geometry data. It does not establish that the Iris runs all of the game's Vulkan features, including descriptor indexing. [Results](../../../../work/ray-query-1217/mac92/linux/iris6/iris.log)
- **Full path-tracing renderer on the CPU** — Stock Quake submitted the scene through Command's Vulkan layer on Mesa Lavapipe, identified by the game as llvmpipe LLVM 22.1.8 at 256 bits. The tests used an isolated Xvfb display, a 640×360 window and 50% or 75% view size with one bounce and caustics. This path is for correctness checks and is too slow for play. [Verified inputs](../../../../work/ray-query-1217/mac92/linux/loaded.sha256) · [Release digest](../../../../work/ray-query-1217/mac92/linux/release.sha256)

### Exit and color diagnostics

The first Command build crashed during libc exit after the layer reported its summary. Plain Lavapipe exited normally. The [Linux loader test](layer_lifetime.cpp) reproduced the crash by loading and closing the library twice without starting Vulkan or Quake. The original Zig cross-build registered C++ exit callbacks and lacked a DSO finalizer. The opt-in Linux setting `COMMAND_QUERY_RESIDENT=ON` passes `-z nodelete` so the library and its static state remain mapped for the process lifetime. Keep this off for normal toolchains with working unload behavior. For prepared cross-builds use `BUILD_TESTING=ON` and run `./layer-lifetime ./libcommand_compute.so` on the target. The CMake build passed the loader test and the 256-bit game run exited cleanly. After simplifying the CMake test registration, the file hash changed. Both builds had the same executable text digest and passed the loader check.

[Backtrace](../../../../work/ray-query-1217/mac92/linux/trace4/run.log) · [Isolated failure and recovery](../../../../work/ray-query-1217/mac92/linux/lifecycle.log) · [CMake loader checks](../../../../work/ray-query-1217/mac92/linux/rebuilt/lifetime.log) · [Game exit](../../../../work/ray-query-1217/mac92/linux/filter9/rc) · [Query proof](../../../../work/ray-query-1217/mac92/linux/filter9/layer.log)

The yellow wash also appeared under [plain Lavapipe](../../../../work/ray-query-1217/mac92/linux/native3/quake2rtx/baseq2/screenshots/quake001.png). Reducing the vector width to 128 bits caused a separate startup fault, so all other runs use 256 bits. Two early filter experiments used startup-only `+set` commands. Their mid-demo toggles were ineffective. A corrected run verified the values during playback and reproduced the wash even with bloom, tone mapping, temporal AA or denoising disabled. [128-bit failure](../../../../work/ray-query-1217/mac92/linux/vector7/run.log) · [Corrected diagnostic](../../../../work/ray-query-1217/mac92/linux/diagnose11/quake2rtx/baseq2/logs/console.log) · [Screenshots](../../../../work/ray-query-1217/mac92/linux/diagnose11/quake2rtx/baseq2/screenshots/)

### Correcting the yellow wash

The Linux implementation has a new opt-in `COMMAND_QUERY_ZERO_MEMORY=1` switch. When built against headers exposing [VK_EXT_zero_initialize_device_memory](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_zero_initialize_device_memory.html), it requests that feature from the driver and passes the allocation flag on ordinary unchained application allocations. The wrapper leaves all existing allocation chains alone, including imported memory. Unsupported or explicitly disabled features fail the opt-in request. It does not promise defined contents for arbitrary image layout transitions. This option adds initialization work and stays off by default. The [M5 rebuild](../../../../work/ray-query-1217/mac92/arm64-compare.txt) is byte-identical to the timed binary.

In the unmodified game the final composite can sample a fallback texture when there are no debug lines. The source examined created the texture and transitioned it from an undefined layout. No explicit clear was evident for that resource. The allocation test fixes the visual symptom across the tested scene, but cannot identify one specific allocation as the sole cause.

The initial Linux test cleared 162 allocations, recorded 7,203,088 rays, 3,579,962 commits, 95 query dispatches and zero layer errors. It completed 19 frames at 0.299 FPS and exited successfully. The yellow overlay disappeared. Ordinarily 82–91% of the pixels in the two failed Command captures fell in a single 5-bit-per-channel color bin. That fell to 11–13% in the two clean captures at different demo positions. This is a descriptive color check with visual inspection. No Linux FLIP parity or playable performance is claimed.

[Before](../../../../work/ray-query-1217/mac92/linux/launch2/quake2rtx/baseq2/screenshots/quake000.png) · [After](../../../../work/ray-query-1217/mac92/linux/clean12/quake2rtx/baseq2/screenshots/quake000.png) · [CPU Vulkan proof](../../../../work/ray-query-1217/mac92/linux/clean12/layer.log) · [Timing](../../../../work/ray-query-1217/mac92/linux/clean12/quake2rtx/baseq2/logs/console.log) · [Color statistics](../../../../work/ray-query-1217/mac92/linux/stats.tsv)

### Final Linux verification

The build from the project checkout ran the same unmodified path tracer at 75% view size, targeting 480×270 internally with 640×360 output. The 30×34×2 dispatch includes padding. It completed 15 frames in 72.66 seconds (**0.206 FPS**), traced **12,600,752 rays**, recorded 6,239,495 commits and 75 query dispatches, and exited with code 0. The final image shows the room and HUD without the yellow wash. The renderer is still visibly noisy. The test used diagnostic counters on a CPU and is excluded from the M5 comparisons.

[Final frame](../../../../work/ray-query-1217/mac92/linux/verify13/quake2rtx/baseq2/screenshots/quake000.png) · [Driver and timing](../../../../work/ray-query-1217/mac92/linux/verify13/quake2rtx/baseq2/logs/console.log) · [Counters](../../../../work/ray-query-1217/mac92/linux/verify13/layer.log) · [Launch and exit test](../../../../work/ray-query-1217/mac92/linux/verify13/run.log) · [Exit status](../../../../work/ray-query-1217/mac92/linux/verify13/rc) · [Build hashes](../../../../work/ray-query-1217/mac92/linux/supported/hashes.sha256) · [Reconciliation](../../../../work/ray-query-1217/mac92/final-check.log)
