# GTX 1070 Ti path tracing and Vulkan ray queries

16 December 2026 · Family-PC · GeForce GTX 1070 Ti (10de:1b82) · Windows NVIDIA 582.78 · build pr74 · [Local evidence](../../../../work/ray-query-1216/expanded/) · [Previous run](official.md)

## Driver correctness

The physical GPU passed **167/167 additional Khronos cases** and **235/235 in a separate combined run**. Both sessions had zero failures, unsupported results, warnings or waivers. These are selected compute cases from 49,359 entries in the [Khronos ray-query list](https://github.com/KhronosGroup/VK-GL-CTS/blob/vulkan-cts-1.4.7.2/external/vulkancts/mustpass/main/vk-default/ray-query.txt). They give no certification or score for other shader stages.

| Additional coverage | Count |
| --- | ---: |
| Vertex formats | 90 |
| Position fetch | 30 |
| Instance triangle culling | 24 |
| Empty and inactive structures | 15 |
| Null structures, wrapper functions and stress | 2 each |
| Barycentrics and multiple queries | 1 each |

The 68 existing cases exercise built-ins, ray flags, traversal control and watertightness. The [original CTS build](official.md) uses unmodified [Khronos ray-query tests](https://github.com/KhronosGroup/VK-GL-CTS/tree/vulkan-cts-1.4.7.2/external/vulkancts/modules/vulkan/ray_query) at `bd3cef040530c66b56a7ad0dbb4d853e44588d5b`. The tested deqp-vk.exe SHA-256 is `3d823215ce32a518b5814cfa591c7e9b626c4422bb109125b12444d9a11a1cca`. The Windows layer SHA-256 is `beb95855d82e588bac4d03502887f2752896d6ef11c238c74b01b696c64cfa4f`. The stock driver previously reported no KHR inline queries on this GPU.

| Build | Outcome | Diagnosis and change |
| --- | --- | --- |
| pr70 | 43 of 47 passed | A zero root now ends traversal. The null-AS tests also create a second logical device. Two such tests and two function wrappers failed. |
| pr71 | 47 of 47 passed | [Device dispatch](layer.cpp) now resolves per-device resources from Vulkan dispatch handles. [Query lowering](lower.cpp) rebuilds function signatures and preserves references across parameter calls. |
| pr72 | 66 of 120 passed, 54 unsupported | Added byte strides and [vertex decoding](../command_bvh_shader.cpp). Native capability reporting still hid supported formats and position fetch. |
| pr73 | 211 of 235 passed, 24 failed | The opt-in query layer exposes the decoded formats and position fetch. Double-precision vertex inputs were scaled incorrectly. |
| pr74 | 235 of 235, then 167 of 167 passed | Corrected the binary64 to binary32 exponent conversion, with round-to-nearest-even in the builder. |

The [builder](../command_bvh.cpp) accepts 2, 3 and 4 components in signed normalized 8- and 16-bit or floating 16-, 32- and 64-bit formats. It stores float XYZ, using zero for missing Z and discarding W. No new game, shader hash, material or map conditions were added. The packaged driver is an opt-in layer above NVIDIA's Windows Vulkan driver and shares the Command Mesa builder. It handles compute queries. General pipeline emulation and simultaneous multi-device profiling remain outside this test.

* [167 names and outcomes](../../../../work/ray-query-1216/expanded/win/pr74/cts/compute-256259109/cases.tsv) · [raw QPA](../../../../work/ray-query-1216/expanded/win/pr74/cts/compute-256259109/results.qpa) · [171 translated dispatches](../../../../work/ray-query-1216/expanded/win/pr74/cts/compute-256259109/compute.log)
* [235 names and outcomes](../../../../work/ray-query-1216/expanded/win/pr74/cts/compute-256247625/cases.tsv) · [raw QPA](../../../../work/ray-query-1216/expanded/win/pr74/cts/compute-256247625/results.qpa) · [282 translated dispatches](../../../../work/ray-query-1216/expanded/win/pr74/cts/compute-256247625/compute.log)

Each log reports zero vendor ray dispatches and zero layer errors. The two device destructors print the same cumulative totals. Count them once. The [offline checker](check-cts.cmake) accepted these runs and the earlier 68-case session, and rejected the pr73 failure. All 141 local compiler, translation and CPU checks passed. The [selection script](khronos.cmake) reproduced all four additional lists byte for byte. See the [build and CTS commands](README.md#run-the-official-compute-cases).

## NVIDIA reference workload

The [common headless host](reference.cpp) loads the original Cornell box mesh and uses the unmodified upstream [E10 inline-query shader](https://github.com/nvpro-samples/vk_mini_path_tracer/tree/9d6a0e4242790ddac52a0d8ee02eb7670bf10965/checkpoints/e10_materials) and [E11 ray pipeline shaders](https://github.com/nvpro-samples/vk_mini_path_tracer/tree/9d6a0e4242790ddac52a0d8ee02eb7670bf10965/checkpoints/e11_rt_pipeline_3). NVIDIA supplies both path tracing algorithms. Command implements the query operations, tree construction and traversal through compute. The native control passes the KHR ray pipeline through to NVIDIA. The scene, random seed schedule, camera, 441 transforms and material indices, 32 triangles per instance, nine materials, up to 32 path segments, and 64 new samples per batch match. No compaction, denoising, resolution scaling, workgroup rewriting, profiling counters or auxiliary traversal on either path.

The comparison measures these two shader implementations as complete paths. Execution and shading differ between E10 and E11. The results cannot isolate the cost of traversal alone. This is a local comparison using NVIDIA's tutorial assets and shaders. It carries no official benchmark ranking.

### Time to comparable quality

GPU timestamps bracket the trace dispatch. The measurements exclude the discarded warm-up batch, construction, setup, file I/O, readback and display. The two sequences ran NVIDIA, Command, Command, NVIDIA each time. Each measured process rendered the same first 2,048 samples per pixel at 800×600. The captured images matched byte for byte between repeats within each backend at every checkpoint. Across backends the direct mean HDR-FLIP was **0.002226**, p99 0.014623 and maximum 0.046968. The identity control was zero.

| 2,048 samples | First run | Second | Third | Fourth | Median |
| --- | ---: | ---: | ---: | ---: | ---: |
| Command | 25.367 s | 25.742 s | 25.967 s | 25.889 s | 25.815 s |
| NVIDIA | 46.424 s | 31.389 s | 31.461 s | 47.489 s | 38.943 s |

The slowest Command run took 17.27% less GPU time than the fastest NVIDIA run, equivalent to 20.88% higher throughput. The ratio of medians gives 50.85% higher throughput. NVIDIA timings fell into two distinct groups. During runs three and four the two NVIDIA sessions both reported P0 at 1,809 MHz graphics and 4,006 MHz memory under load. Sampled clocks do not explain the spread. Four runs per backend are insufficient to predict the size of the advantage elsewhere.

The [scorer](flip_score.cpp) uses [NVIDIA HDR-FLIP](https://github.com/NVlabs/flip/tree/6540b718977062a930874cd054e82b866a2e8a70), linear float RGB, 67.02 pixels per degree, ACES and three exposures selected from the same reference. Lower scores indicate a closer match. To avoid scoring NVIDIA against its own samples, the reference isolates batches 32 through 95 of a separate NVIDIA run. Subtract the contribution of the first 32 batches in linear light using `(3 × mean6144 − mean2048) / 2`. The prefix is identical to the timed native image. Each subsequent batch starts from a different per-pixel seed. This gives a finite 4,096-sample estimate subject to sampling noise and floating-point error.

| Samples per pixel | NVIDIA mean | Command mean |
| ---: | ---: | ---: |
| 64 | 0.054486 | 0.054516 |
| 128 | 0.041048 | 0.041072 |
| 256 | 0.031533 | 0.031555 |
| 512 | 0.024637 | 0.024642 |
| 1,024 | 0.019662 | 0.019651 |
| 2,048 | 0.016204 | 0.016199 |

I chose a mean of 0.020 as an experiment target after the 320×240 pilot, before scoring the 800×600 data. It has no official perceptual significance. Both first cleared that target at the 1,024-sample checkpoint. Median trace times there were 12.948 s for Command and 19.457 s for NVIDIA. The exact crossing between checkpoints is unknown. At 2,048 samples the 99th-percentile errors were 0.06587 and 0.06610, respectively. Linear RGB RMSE slightly favored NVIDIA, 0.0047674 versus 0.0047681. These results support comparable image quality on this scene, with no evidence of a meaningful quality advantage for either path.

[Timing data](../../../../work/ray-query-1216/expanded/times.tsv) · [Reference scores](../../../../work/ray-query-1216/expanded/quality.tsv) · [Direct comparison](../../../../work/ray-query-1216/expanded/direct.tsv)

The previews use the middle exposure from the direct comparison. The FLIP map uses the original magma scale without extra contrast.

| NVIDIA pipeline | Command compute | HDR-FLIP |
| --- | --- | --- |
| ![Native preview](../../../../work/ray-query-1216/expanded/previews/sample-reference.png) | ![Command preview](../../../../work/ray-query-1216/expanded/previews/sample-candidate.png) | ![Direct HDR-FLIP map](../../../../work/ray-query-1216/expanded/previews/sample-flip.png) |

## Quake II RTX 1.8.1

The unmodified game supplied the path tracer on both paths. The control used its ray pipeline on NVIDIA's driver. Command translated its inline queries to compute. Both ran with the same general `--fold` workgroup protections previously needed on this card. The 631-frame q2demo1 timedemo used 1280×720 output, one full indirect bounce, caustics enabled, dynamic resolution off and VSync off. The [launcher](bench.cpp) compared 89 saved settings per pair, excluding the API and generated name. The three pairs started with NVIDIA, Command and NVIDIA. The repeat reversed the order of each pair. Scores use the median of six full timedemo rates per path. Image capture tests ran separately.

| Internal | Command median | NVIDIA median | FPS gain | Pairs won |
| --- | ---: | ---: | ---: | ---: |
| 640×360 | 84.12 | 74.15 | 13.45% | 6/6 |
| 960×540 | 38.66 | 36.37 | 6.28% | 6/6 |

[Per-run FPS](../../../../work/ray-query-1216/expanded/game-times.tsv) · [Settings and output audit](../../../../work/ray-query-1216/expanded/game-audit.log) · [Final PC check](../../../../work/ray-query-1216/expanded/final-state.log)

The percentages use unrounded medians. All 24 timed clients and eight image clients finished. The timed Command sessions each logged 3,155 compute query dispatches and zero vendor ray dispatches. The NVIDIA sessions each logged 3,155 pipeline dispatches. The 960×540 run did not reproduce the earlier crash with the workgroup protection enabled. Its margin was smaller than the previous pr69 session. These separate sessions do not establish a speedup over pr69. The final check found zero events in the monitored Windows display, NVIDIA and shutdown categories and no remaining test processes, tasks or turn locks.

At each scale, two sessions captured the same three replay positions. The [replay checker](score-replays.cmake) passed each full 1280×720 PNG through sRGB decoding and LDR-FLIP. The cross-path mean is the arithmetic mean over six pairs. The two self-comparisons each use three pairs across sessions. These are display-referred scores and do not share the HDR experiment's numerical target.

| Internal | Cross-path mean | Native self mean | Command self mean | Worst cross-path p99 | Worst single pixel |
| --- | ---: | ---: | ---: | ---: | ---: |
| [640×360](../../../../work/ray-query-1216/expanded/frames640.tsv) | 0.00658 | 0.00420 | 0.00169 | 0.04929 | 0.92828 |
| [960×540](../../../../work/ray-query-1216/expanded/frames960.tsv) | 0.00832 | 0.00238 | 0.00418 | 0.05368 | 0.80486 |

The cross-path means exceeded both same-path means at each resolution. The largest error at 640×360 was a small bright feature near output pixel (731, 634). The surrounding area also varied across repeated runs of the same path. The third capture had a repeatable residual near (320, 7) at 640×360 and (437, 15) at 960×540. These tests show matched settings and remaining local differences. They cannot attribute each difference to traversal or establish perceptual equivalence throughout motion.

[Native frame](../../../../work/ray-query-1216/expanded/win/pr74/runs/257323890-21920/q2-native-image/baseq2/screenshots/quake000.png) · [Command frame](../../../../work/ray-query-1216/expanded/win/pr74/runs/257323890-21920/q2-compute-image/baseq2/screenshots/quake000.png) · [LDR-FLIP map](../../../../work/ray-query-1216/expanded/previews/replay-flip.png)

I also re-scored the [earlier Quake through Overdrive captures](official.md) after verifying the four original archives. Across 15 camera-checked pairs, average LDR-FLIP was 0.00287 and the highest frame mean was 0.00563. Five Command self-pairs averaged 0.00098. [Those scores](../../../../work/ray-query-1216/expanded/earlier-quake.tsv) describe pr69 only. That control also used the auxiliary query path. Overdrive was not rerun on pr74.

## Reproduction and records

Use the [build instructions](README.md#private-build) with the following optional inputs. No code or assets are fetched by these build files.

* Linux test build with `-DFLIP_INCLUDE=/path/to/flip/src/cpp` builds `flip-score`. The measured scores used the same C++17 program on macOS built with `c++ -O3 -std=c++17 -I"$FLIP/src/cpp" flip_score.cpp $(pkg-config --cflags --libs libpng) -o flip-score`. FLIP commit `6540b718977062a930874cd054e82b866a2e8a70`.
* Windows build with `-DVULKAN_IMPORT=/path/to/libvulkan-1.dll.a -DGLM_INCLUDE=/path/to/glm-root -DTINYOBJ_INCLUDE=/path/to/tinyobj-root` builds `reference.exe`. GLM 1.0.1, TinyObjLoader v2.0.0rc13, MinGW-w64 GCC 14. Keep the DLL and layer manifest beside that executable.
* Run `cmake -DSAMPLE=/absolute/vk_mini_path_tracer -DOUT=/absolute/sample74 -P prepare-reference.cmake` with Vulkan SDK shader tools available. The script pins the original sources and validates the 12 SPIR-V modules. The prepared modules exactly matched the tested bytes. The translated compute shader also passed spirv-val with scalar block layout.
* Launch one process at a time on an idle interactive desktop. Use a new output directory per invocation. The pr74 sample and game launchers each acquire the shared test locks when placed under `command-build\rt1216`. Stop for a failed provider check, device loss or display fault. Preserve logs and monitor GPU events. Do not modify the global driver settings.

```bat
cd /d "%USERPROFILE%\command-build\rt1216\sample74"
reference.exe native 800 32 highnv1
reference.exe compute 800 32 highcmd1
reference.exe compute 800 32 highcmd2
reference.exe native 800 32 highnv2
reference.exe native 800 96 truth
reference.exe native 800 32 highnv3
reference.exe compute 800 32 highcmd3
reference.exe compute 800 32 highcmd4
reference.exe native 800 32 highnv4
```

The audit expects the recorded task exit codes in `<run>.code` and filtered event reports in `<run>.events` beside the directories. Use the original evidence directory for offline checks. Set `EVIDENCE` to its absolute path and `REPORT` to a fresh absolute path. The [checker](check-reference.cmake) verifies provider records, matching scenes, full timing series, and all repeat image comparisons. Each dispatch time is truncated to microseconds in the derived table. Source `times.tsv` files preserve the original precision.

```sh
cmake -DRUN="$EVIDENCE/win/sample74" -DSCORE="$EVIDENCE/flip-score" -DOUT="$REPORT" -P check-reference.cmake
runs="$EVIDENCE/win/pr74/runs"
cmake -DFIRST="$runs/257093609-5188" -DREPEAT="$runs/257323890-21920" -DSCORE="$EVIDENCE/flip-score" -DOUT="$REPORT/frames640.tsv" -P score-replays.cmake
cmake -DFIRST="$runs/257127078-29452" -DREPEAT="$runs/257353078-41820" -DSCORE="$EVIDENCE/flip-score" -DOUT="$REPORT/frames960.tsv" -P score-replays.cmake
```

To repeat the game workload follow [the Quake II commands](README.md#reproduce-on-family-pc) from `pr74`. Run both image commands twice. Keep screenshots and profiling out of timed intervals. Use `--maps <prefix>` immediately before a single reference and candidate in the FLIP CLI to save visual diagnostics. PNG input requires `--png` before `--maps`.

### Pi 5

The [ARM64 queue](../ordered-queue.md) has a new build from the shared source. A clean local ARM64 VM passed all 37 checks. The V3D shim recorded commands with zero submissions. The matching Quake II images were rendered on the CPU. All six package hashes verified on the Mac and the VM was shut down. The physical Pi was never contacted and remains queued until handback.

## Evidence integrity

The [Windows hashes](../../../../work/ray-query-1216/expanded/windows-hashes.log) cover the nine test-package entries, 16 reference-package entries, CTS executable and Quake II RTX executable. [Source comparisons](../../../../work/ray-query-1216/expanded/sources.log) match the tested driver and host. [An independent rerun of the scorers](../../../../work/ray-query-1216/expanded/recheck.log) reproduced the raw timing tables, reference image, HDR-FLIP scores and replay comparisons from saved captures. The [local manifest](../../../../work/ray-query-1216/expanded/SHA256SUMS) covers the raw archives and derived reports. Verify with `shasum -a 256 -c SHA256SUMS` in that directory. The initial failures and pilot records are retained. The tested driver sources are in `pr74-source.tgz`, with the updated tools and documentation in `selected-source.tgz`.
