# Cross-GPU path tracing and lighting diagnostics

16 December 2026 · [Private evidence](../../../../work/ray-query-1216/lighting/) · [Previous results](expanded.md) · [Pi queue](../ordered-queue.md)

## GTX 1070 Ti with NVIDIA 582.78

In Quake II RTX, Command completed the six 960×540 pairs faster at the same saved settings. **Visual parity remains open.** The game supplies path tracing, materials and reconstruction. Command's Windows Vulkan layer links the Mesa acceleration builder and translates the game's inline queries to GPU compute. The control runs the game's ray pipeline on the NVIDIA driver. Both use the same generic compute workgroup protection. Comparisons include the differences between the game's two shader paths. No game code, light budgets, shader substitutions keyed to a title or per-scene traversal settings were used.

The timed Windows layer, pr82, has SHA-256 `4d17f09f1a1deb1ef2aae7b84da58c0da200ea2da454db54a2f00f7bf82bc5ad`. It passed 235/235 [selected Khronos ray-query cases](expanded.md#driver-correctness) on the GTX and 145 local compiler, CPU and shader tests. That selection does not certify Vulkan conformance. The subsequent pr83 experiment adds an axis selection rule for thin structures and two more CPU tests. Keep timings attributed to the tested build.

### Quake II RTX 1.8.1

All twelve unmodified q2demo1 clients finished 631 frames. Output was 1280×720 with 75% internal scale, one full indirect bounce, caustics enabled, dynamic resolution off and VSync off. Each pair passed 89 saved-setting comparisons. The first three pairs started with NVIDIA, Command and NVIDIA. The second set reversed each order. Screenshot comparisons ran separately. Each timed compute client reported 3,155 query dispatches and zero vendor rays dispatched through the pipeline API. Each control reported 3,155 pipeline dispatches and zero translated queries. Each dispatch can issue many rays.

| Pair | First | NVIDIA FPS | Command FPS |
| ---: | --- | ---: | ---: |
| 1 | NVIDIA | 33.337 | 40.945 |
| 2 | Command | 33.109 | 39.049 |
| 3 | NVIDIA | 33.122 | 39.137 |
| 4 | Command | 32.983 | 39.952 |
| 5 | NVIDIA | 32.904 | 34.860 |
| 6 | Command | 32.944 | 39.683 |
| **Median** | | **33.046** | **39.410** |

The ratio of unrounded medians is **+19.26% FPS**. The [previous pr74 session](expanded.md#quake-ii-rtx-181) measured 38.655 versus 36.370 FPS (+6.28%). Command rose about 2.0% across sessions while the control fell about 9.1%. Much of the wider margin comes from the slower control. This design measures a difference within the current session. Attributing the entire change in margin to a code improvement would require a same-session comparison of the previous and current binaries. The fifth pair remains in the sample. No instantaneous frame times or 1% lows were inferred.

Two earlier sessions ended with Windows status 0xc000013a (console interruption) during pr78 image capture and pr79 timing. Their incomplete outputs remain in the evidence directory. Only the recorded owner's four abandoned turn directories were released, after checking no matching process survived. The completed pr82 timing sessions minimized the launcher console and used the normal interactive GPU session. There was no change to the driver timeout or system settings.

[Timing rows](../../../../work/ray-query-1216/lighting/game-times.tsv) · [Independent verifier](check-timings.cmake) · [Image scores](../../../../work/ray-query-1216/lighting/frames960.tsv) · [Output luma](../../../../work/ray-query-1216/lighting/game-luma.log)

### What still differs

Two independent capture passes sampled waits 120, 300 and 500. [NVIDIA FLIP](https://github.com/NVlabs/flip/tree/6540b718977062a930874cd054e82b866a2e8a70) used sRGB-decoded full-display PNGs at 67.02 pixels per degree. The mixed mean is over six image pairs and each self mean uses three pairs. Smaller is closer. No equivalence threshold has been assumed.

| Build | Mixed mean | Native repeat mean | Command repeat mean | Worst mixed p99 | Worst pixel |
| --- | ---: | ---: | ---: | ---: | ---: |
| pr74 | 0.008324 | 0.002380 | 0.004176 | 0.05368 | 0.80486 |
| pr82 | 0.007917 | 0.004823 | 0.003674 | 0.05189 | 0.91027 |

Repeat noise varied more than the change in mean. In each frame the [new localization check](flip_score.cpp) takes the smaller of the two mixed FLIP maps at each pixel and locates the largest such value. It reports the two original values and the two self controls at that coordinate. This keeps transient peaks separate from repeatable peaks without subtracting noise from the reported score.

| Wait | Display pixel | Mixed 1 | Mixed 2 | Native repeat | Command repeat |
| ---: | --- | ---: | ---: | ---: | ---: |
| 120 | 735,640 | 0.57609 | 0.52239 | 0.49369 | 0.60155 |
| 300 | 96,300 | 0.31744 | 0.31324 | 0.00354 | 0.01739 |
| 500 | 437,15 | 0.21825 | 0.21838 | 0.00012 | 0.00010 |

The first region varies strongly within each path. The last two are distinct across paths on both pr74 and pr82. Across the six pr82 pairs, mean luma shifts range from −0.018 to +0.079 on an 8-bit scale. The largest absolute 16×16 regional mean shift was 5.417. A uniform exposure adjustment would not address this pattern. The cause is still unresolved. The next diagnostic is a capture of matched primary and shadow ray inputs before denoising, so the first differing hit, visibility decision or input can be compared directly.

[Paired peaks](../../../../work/ray-query-1216/lighting/repeat82.tsv) · [Old peaks](../../../../work/ray-query-1216/lighting/base-peaks.tsv) · [Third frame control](../../../../work/ray-query-1216/lighting/win/cross82/runs/259864218-41064/q2-native-image/baseq2/screenshots/quake002.png) · [Third frame compute](../../../../work/ray-query-1216/lighting/win/cross82/runs/259864218-41064/q2-compute-image/baseq2/screenshots/quake002.png) · [FLIP map](../../../../work/ray-query-1216/lighting/previews/q2-2-flip.png)

### Original Quake through Overdrive

The first long pr82 replay at 1024×576 completed both clients, 258 synchronized presentations and five capture requests. The launcher's [camera check](bench.cpp) rejected pair 1. The [initial control](../../../../work/ray-query-1216/lighting/win/cross82/runs/260248703-19896/od-native-image-clean/baseq2/logs/console.log) and [compute recording](../../../../work/ray-query-1216/lighting/win/cross82/runs/260248703-19896/od-compute-image-clean/baseq2/logs/console.log) differed in position and direction. Both completed without a driver error. The control used the NVIDIA pipeline plus Command auxiliary queries and the other client used Command queries alone.

After warming shaders, the [second long replay](../../../../work/ray-query-1216/lighting/win/cross82/runs/261044640-2624/) matched the first two cameras and failed on pair 3. Both processes reported identical presentation release hashes and zero late returns in each session. The camera requirement still failed because matching presentation times does not synchronize client-side interpolation. Neither set is used for a lighting score. The shorter replay was cancelled for the owner's PC hold. The last accepted normal-playback evidence remains [the earlier pr69 run](official.md#original-quake-under-normal-playback). No pr82 Overdrive parity claim is supported.

## Shared driver work

* The [builder](../command_bvh.cpp) and [ordering shader](spatial.cpp) score 16 centroid bins per axis with triangle or box surface bounds for fast-trace segments of at least 32 slots. The split must fit both fixed child capacities. Real centroids and padding use the same quantization. A four-leaf optimization checks padding before reading bounds. The design adapts [Wald's binned surface-area heuristic](https://publications.sci.utah.edu/publications/wald07/fastbuild.pdf) to the existing balanced heap. The fast-build path now orders AABBs with the correct eight-word stride, tag and unexpanded bounds. pr83 uses the long-axis centroid when the two short extents are each smaller than one 10-bit Morton cell on that axis.
* [Instance inversion](../command_bvh_shader.cpp) computes affine cofactors and refines the reciprocal. [Traversal and ray getters](walker.cpp) use the same multiply-add sequence. The triangle test uses a dominant-axis projection, zero for equal rounded edge products, fused evaluation away from ties and a common edge-ownership convention. Depth comes from interpolating the returned barycentric coordinates before scaling along the ray. [Woop, Benthin and Wald](https://jcgt.org/published/0002/01/05/) describe watertight projection and [NVIDIA's discussion of ray precision](https://developer.nvidia.com/blog/solving-self-intersection-artifacts-in-directx-raytracing/) explains why ordering of transforms matters. This implementation has no double-precision fallback or general watertightness proof.
* The next candidate for static geometry is [local treelet restructuring](https://research.nvidia.com/index.php/publication/2013-07_fast-parallel-construction-high-quality-bounding-volume-hierarchies) with a rebuild cost measurement. [Compressed wide nodes](https://research.nvidia.com/sites/default/files/publications/ylitie2017hpg-paper.pdf) merit a separate traversal experiment. Outward bound quantization and extra registers would need testing before changing the layout. Neither is included in these timings.

### Hit comparison on the physical GTX

The [diagnostic](ray_compare.cpp) emits GLSL for both API entry points. The reference scene contains 441 instances of 32 triangles. A 768×576 float output groups three pixels per ray, recording triangle and instance ID, barycentrics, hit distance, object origin and direction. Statistics below use the 129,149 reference hits among 147,456 rays. There were no added or missing hits. Exact numerical checks below include only equal IDs.

| Same camera | Other IDs | Exact object origins | Exact barycentric pairs | Exact distance | Mean absolute distance error |
| --- | ---: | ---: | ---: | ---: | ---: |
| [pr74](../../../../work/ray-query-1216/lighting/diag74.log) | 4 | 6,823 | 1,329 | 35,493 | 1.60e−6 |
| [pr78](../../../../work/ray-query-1216/lighting/pr78.log) | 1 | 129,148 | 103,566 | 57,163 | 8.61e−7 |
| [pr81](../../../../work/ray-query-1216/lighting/pr81.log) | 3 | 129,146 | 668 | 107,543 | 2.85e−7 |
| [pr82](../../../../work/ray-query-1216/lighting/pr82.log) | 1 | 129,148 | 103,566 | 122,040 | 1.15e−7 |

The pr81 depth change lost projection precision. Explicit fused projection in pr82 recovered the earlier barycentrics. The separate [matrix comparison](../../../../work/ray-query-1216/lighting/mat78.log) matched all 441 inverse matrices. In pr82 the shader stages produced exactly equal object directions on 119,378 of the 129,148 same-ID hits. A separate [binary-exact input control](../../../../work/ray-query-1216/lighting/fixed82.log) removes normalization by scaling both direction vectors. All hits, misses, IDs and object rays matched. 129,059 of 129,149 distances were exact. The scale changes the parameterization of distance, so its absolute errors are not comparable to normalized rays. This control does not prove what caused the last ID mismatch.

## Apple M5 Max

The [C++ Metal test](metal_replay.cpp) imports vertex, index and zero-address instance records only. The M5 runs the translated Command builder for both acceleration levels, validates 441 child links, then runs the translated E10 path tracer. It compiled Metal 3 shaders with precise functions. The host declares indirectly accessed resources as described in [Apple's Metal documentation](https://developer.apple.com/documentation/metal/managing-groups-of-resources-with-argument-buffers). The first port used relocated prebuilt trees and the first GPU-built version reproduced its four outputs byte for byte. A first builder translation collided with Metal's reserved word `vertex`. Stripping SPIR-V debug names before SPIRV-Cross solved the compilation issue without a shader change.

The [pr82 GPU capture](../../../../work/ray-query-1216/lighting/m5/rev82/wide.log) traced 256 samples per pixel at 960×540 in 962.19 ms over four 64-sample commands. The scene build took 0.149 ms. Times use command-buffer GPU timestamps, excluding a discarded warmup and readback. This is a small offline reference workload. Quake and the Vulkan driver were outside this Metal test. At 320×240 and 2,048 samples per pixel, the [same reference](../../../../work/ray-query-1216/lighting/m5-pilot82.tsv) gave mean HDR-FLIP 0.019588 compared with 0.019589 for the earlier NVIDIA pipeline and 0.019584 for earlier GTX compute. The [M5 normalized rays](../../../../work/ray-query-1216/lighting/m5-hits82.log) agreed with the GTX reference on every hit/miss and disagreed on one triangle ID.

## Three Windows GPUs

The latest Windows test bundle cross84 uses the same DLL as cross83, SHA-256 `2b730a4fbc376499f1aa8afb5084e20ed8969e8f646843a4cec824ab4e2eeac3`. Each complete pass was verified against the ordered QPA results, exact PCI identity, launch record and cumulative layer counters. Each run used 235 translated modules, 4,642 builds including 233 top-level builds, 282 query dispatches, zero vendor pipeline dispatches and zero reported errors. These are the same 235 cases on three devices.

| Physical adapter | Windows driver | [Full suite](../../../../work/ray-query-1216/lighting/cts84.log) | QPA duration |
| --- | --- | ---: | ---: |
| [GeForce GTX 1070 Ti](../../../../work/ray-query-1216/lighting/win/cross84/cts/compute-260859968/results.qpa) | 582.78 | 235/235 | 6.31 s |
| [Intel Arc B580](../../../../work/ray-query-1216/lighting/win/cross84/cts/compute-260871734/results.qpa) | 32.0.101.9175 | 235/235 | 20.03 s |
| [AMD Radeon Graphics, 1002:164e](../../../../work/ray-query-1216/lighting/win/cross84/cts/compute-261019968/results.qpa) | 32.0.21045.35002 | 235/235 | 12.99 s |

**Initial failures.** The Intel process stopped at device creation with structure 1000581000 absent from the generated feature table. Building with the pinned Mesa header 363 in place of 309 included [EXT invocation reordering](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceRayTracingInvocationReorderFeaturesEXT.html). The AMD cross79 run passed 228 cases and then reported device loss submitting the next case. That one passed in isolation. A second, shorter run failed the AABB no-miss check and reported device loss in the following triangle case. Those [original reports](../../../../work/ray-query-1216/lighting/win/cross79/cts/) remain intact. No test result was patched or skipped in the new full session.

**Recovery.** The old path left procedural bounds unsorted and normalized each fast-build axis independently even for extremely elongated sets. The [Khronos stress test](https://github.com/KhronosGroup/VK-GL-CTS/blob/vulkan-cts-1.4.7.2/external/vulkancts/modules/vulkan/ray_query/vktRayQueryStressTests.cpp) exercises 60,000 primitives over 20,000 levels. With spatial box ordering and the long-axis change, Intel's triangle stress and no-miss AABB test durations fell from 6.341 and 27.062 s to 0.263 and 0.434 s. After adapter health and event checks, the updated AMD driver passed both isolated tests in 0.643 and 0.373 s. Its subsequent full run passed in one session. Test times include setup and shader compilation. Warm caches and different scheduling can affect them. There is no independent proof of the earlier device-loss mechanism or of long-term stability.

### Reference path tracing

The [headless host](reference.cpp) ran the same 32 triangles and 441 instances at 128×96, with 256 samples per pixel and one discarded warm-up batch. The GTX control used NVIDIA's E11 pipeline. The Arc and Radeon controls passed E10 inline queries directly to the ICD. All Command paths translated E10. The Apple row uses the same scene and the pr82 Metal translation. The reference isolates the 4,096 subsequent samples in a separate 4,352-sample NVIDIA run after verifying its first 256 samples were identical to the timed control. The [checker](check-adapters.cmake) validates the scene hash, device, each backend's counters, sample counts and timer sequence. The table shows one timing per path. These are small-scene measurements with no display or temporal denoising.

| GPU | Stock trace ms | Command trace ms | Stock mean HDR-FLIP | Command mean HDR-FLIP |
| --- | ---: | ---: | ---: | ---: |
| GTX 1070 Ti | 234.80 | 186.25 | 0.035484 | 0.035475 |
| Arc B580 | 24.86 | 234.20 | 0.035578 | 0.035488 |
| AMD Radeon | 286.77 | 1,039.33 | 0.035531 | 0.035577 |
| M5 Max | — | 94.60 | — | 0.035533 |

On this sample Command traced 26.1% more samples per second on the GTX. On Intel and AMD it took 9.42× and 3.62× the vendor time respectively. Keeping the existing vendor inline path available on those devices is preferable for speed. The test layer is still explicitly selected per process. No global routing or driver installation changed. The [per-image scores](../../../../work/ray-query-1216/lighting/cards/mini-quality.tsv) measure error to a finite reference. [Direct comparisons](../../../../work/ray-query-1216/lighting/card-direct.tsv) use each stock image as the reference and give a different number.

## Rechecking the experiment

[Build the two private targets](README.md#private-build) with the pinned Mesa headers. Use a separate output directory per run. Commands below assume the matching test directory on the Windows machine and the existing on-disk test assets. The [test adapter table](test_adapter.h) sets driver selection per child. Only one harness may own the PC at once. Let the harness release its own turns. Stop on device loss and preserve the receipt. Use a recovery check and a specific corrective change before repeating a failing workload.

* For the pr82 GTX comparison select `COMMAND_TEST_ADAPTER=nvidia`, run `command-bench.exe --frames --fold --scaled`, then `--timing --fold --scaled`, then `--timing-reverse --fold --scaled` and repeat the first command. Keep the task names nvidiaFrames, nvidiaForward, nvidiaReverse and nvidiaRepeat for offline checks.
* Each task wrapper saves stdout, stderr, its Windows exit code, and filtered System log events in the matching `.out`, `.err`, `.code` and `.events` files. The offline [timing validator](check-timings.cmake) checks the recorded order and the launcher's saved settings audit as well as modes, counters and exits. The [capture scorer](score-replays.cmake) compares both mixed pairs and both repeat controls at every camera sample.
* The [ray diagnostic](ray_compare.cpp) builds as C++17. With no arguments it emits the shared GLSL. Compile that shader with glslangValidator targeting Vulkan 1.2 for comp, rgen, rchit and rmiss with QUERY, RAY, HIT and MISS respectively. Build both entry points with FIXED_RAYS for the exact-direction test. Use a separate reference directory and place the diagnostic hit shader in all nine material slots. Use `reference.exe native 768 1 native` and `reference.exe compute 768 1 compute`. Compare the two 64.rgba files with the same diagnostic program. MATRIX is a separate row-dump mode. Do not pass matrix rows to the ray comparator.
* The [Metal host](metal_replay.cpp) uses metal-cpp, Foundation, Metal and QuartzCore. Translate the unchanged E10 shader and the diagnostic compute SPIR-V with the local `translate` executable. Validate with spirv-val, then use SPIRV-Cross with `--msl --msl-version 30000` to generate mini.metal and export.metal. Use the wide BUILDER.spv after `spirv-opt --strip-debug` to generate builder.metal. Use the same reference scene.bin without GPU addresses. Invoke `metal-replay` with a preset, batch count and output path, for example `metal-replay wide 4 wide.rgba`. The builder, source files, generated Metal and outputs are retained under msl82 and m5/rev82 in the evidence directory.

From the [evidence directory](../../../../work/ray-query-1216/lighting/), set CHECK to the absolute compute source directory and OUT to a separate report directory.

```sh
mkdir -p "$OUT"
shasum -a 256 -c SHA256SUMS
cmake -DROOT="$PWD/win/cross82" -DOUT="$OUT/timings.tsv" -P "$CHECK/check-timings.cmake"
cmake -DSCORE="$PWD/flip-score" -DFIRST="$PWD/win/cross82/runs/259864218-41064" \
  -DREPEAT="$PWD/win/cross82/runs/260193609-42540" -DOUT="$OUT/frames.tsv" \
  -DPEAKS="$OUT/peaks.tsv" -P "$CHECK/score-replays.cmake"
cmake -DRUN="$PWD/win/cross82/cts/compute-259848234" -DEXPECT_PCI=10de:1b82 \
  -P "$CHECK/check-cts.cmake"
cmake -DRUN="$PWD/win/cross84" -DSCORE="$PWD/flip-score" -DOUT="$OUT" \
  -DM5="$PWD/m5/rev82" -P "$CHECK/check-adapters.cmake"
```

The [negative checks](../../../../work/ray-query-1216/lighting/verify.log) rejected a different GPU, incomplete CTS runs, an interrupted timedemo and different internal render scales. The [Pi package](../ordered-queue.md) was built and verified in the offline ARM64 VM. Physical Pi testing remains queued pending handback.

## Local handoff

PC hold requested around 19:39 EST on 16 December. Both of this run's active Overdrive children were cancelled and the launcher exited. The queued control was cancelled too. Studio acknowledged the hold. No further use, checks or transfers before **21:10 EST on 16 December 2026**. There is no automatic restart. Final lock state was not probed after cancellation. The Pi has a separate hold until explicit operator handback.

After the PC hold, coordinate with Studio and recheck locks and health before launching anything. The Windows cross84 package was already staged with the latest host and the same DLL used for the final three CTS sessions. The Arc and Radeon ran the path-tracing sample and CTS. Game playback on these adapters remains untested here. A same-API Quake II comparison can use the new `--query-frames --fold` mode, with `--scaled` for 960×540. Keep timed and image runs separate. Check camera equality on both Overdrive clients before accepting any new FLIP values. The interrupted run directory is `cross82/runs/261115890-9628` on the PC.

[Verification manifest](../../../../work/ray-query-1216/lighting/SHA256SUMS) · [Local package inputs](../../../../work/ray-query-1216/lighting/inputs.log) · [Per-adapter timings](../../../../work/ray-query-1216/lighting/cards/mini-times.tsv)
