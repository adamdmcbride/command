# Iris 5100 compute and presentation timings

[Interactive frame timings and image comparisons](../../../../work/ray-query-1217/mac95/linux/iris60/compute.html) · [All quality comparisons](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/quality.tsv) · [Prior scheduling work](temporal-reuse.md)

**The 60 FPS target remains unmet.** Masked step traversal with the shared buffer averaged 7.50 FPS. The ordinary reference averaged 7.25 FPS. Mean frame work fell 10.6%, from 75.96 to 67.89 ms. Temporal reuse and tiled scheduling together averaged 7.28 FPS, so they remain experimental. None of the 6,310 gameplay frames fit the 16.67 ms budget, even excluding intentional sleep. The fastest 120-frame segment reached 8.64 FPS. The minimum work interval measured 46.78 ms. All ten timedemos completed with zero thermal pauses and unchanged package throttle counters. Peak temperature was 78°C. The private benchmark left the GPU queue after run 68. No system driver or game files were replaced.

The best tested pair by work time was the masked step with shared presentation. Against the original walker with the same shared presentation, mean ray-query cost fell 5.5%, from 40.10 to 37.88 ms. Comparing frame positions in order, work was lower at 392 of 631 positions for 64 versus 61 and 406 of 631 for 68 versus 66. Two runs per configuration and unmeasured clock variation limit the strength of the inference. The new modes remain opt-in.

The masked pair averaged 0.03052 FLIP across the six controls. The control pairs averaged 0.03022. Adding history and tiling averaged 0.02954. The [57 vs 64 result](../../../../work/ray-query-1217/mac95/linux/iris60/outlier-64.tsv) reached 0.03335, just above the observed 0.03291 control high. The [wait 400 error map](../../../../work/ray-query-1217/mac95/linux/iris60/maps/outlier-64-3-flip.png) shows a visible difference around the target and the nearby floor. Only one pixel at that wait met the repeated-difference screen using 57/64/59/68, at the top edge. The visual differences remain unresolved. No output was excluded or altered for scoring.

## Run conditions

Unmodified Quake II RTX 1.8.1, q2demo1, Command OS MacBookPro11,1, Intel Iris 5100, HasVK 8086:0a2e and the private Command Mesa compute layer. The test used 320×180 internal rendering, 640×360 output, reduced texture residency, one indirect bounce, caustics enabled, VSync off and no dynamic resolution. Each test selected the same game command with CPU affinity 0. The generated settings matched except for the player name. The layer has no application, map, module name or pipeline ID checks for selecting optimizations.

Each run rendered 631 frames using 3,155 ray-query dispatches. Only those gameplay frames enter the work measurements. The 672 window updates also include startup and menus. The thermal controller used the existing limits and the same scheduling policy. It pauses at 81°C, resumes at or below 74°C and aborts at 85°C or on a fourth pause. [Post-run checks](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/handback.log) record the observed package readings, stop status and throttle counters. These short runs do not establish continuous thermal stability.

## Results on the physical Mac

Each figure below is the unweighted mean of two full runs. FPS includes cooling delays. Work is the interval between presentations after subtracting the controller sleep. It includes application time, the remaining GPU wait, readback and upload. The GPU measurements overlap that interval. Changes in clock speed and starting temperature can affect both measures. The first group spans two builds. Runs 61, 62 and 66 share one binary. Runs 64, 65, 67 and 68 share another. The two history runs occurred between the masked-only runs.

| Path | Runs | FPS | Work ms | Queries ms | Upload ms | Sleep ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Ordinary upload, original walker | 59, 62 | 7.25 | 75.96 | 42.60 | 3.00 | 62.20 |
| Shared image, original walker | 61, 66 | 6.85 | 70.23 | 40.10 | 1.06 | 75.97 |
| Shared image, masked step | 64, 68 | 7.50 | 67.89 | 37.88 | 1.06 | 65.36 |
| Shared image, masked step, group tiles and temporal hints | 65, 67 | 7.28 | 68.49 | 38.81 | 1.08 | 68.95 |

The next table includes the diagnostic run and a single ordinary step trial. Best 120 measures the fastest continuous 120 gameplay frames. The last column uses 59 as reference except for 59 itself, which uses 57.

| Run | FPS | Best 120 FPS | Work ms | Queries ms | Upload ms | Sleep ms | Peak °C | Mean FLIP |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [59 · Fresh control](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-59.log) | 7.47 | 8.39 | 76.36 | 42.78 | 3.05 | 57.55 | 78 | [0.02863](../../../../work/ray-query-1217/mac95/linux/iris60/control-59.tsv) |
| [60 · Extra GPU timers](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-60.log) | 7.39 | 8.49 | 76.51 | 42.86 | 3.08 | 58.88 | 77 | [0.03028](../../../../work/ray-query-1217/mac95/linux/iris60/detail-60.tsv) |
| [61 · Shared memory](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-61.log) | 6.65 | 7.53 | 69.98 | 39.91 | 1.05 | 80.46 | 77 | [0.02906](../../../../work/ray-query-1217/mac95/linux/iris60/shared-61.tsv) |
| [62 · Same build, ordinary upload](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-62.log) | 7.02 | 8.18 | 75.55 | 42.42 | 2.95 | 66.84 | 78 | [0.03029](../../../../work/ray-query-1217/mac95/linux/iris60/control-62.tsv) |
| [63 · Step traversal + shared memory](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-63.log) | 7.36 | 8.48 | 68.44 | 38.46 | 1.05 | 67.34 | 77 | [0.02755](../../../../work/ray-query-1217/mac95/linux/iris60/step-63.tsv) |
| [64 · Masked step + shared memory](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-64.log) | 7.50 | 8.64 | 67.80 | 37.81 | 1.06 | 65.48 | 78 | [0.03060](../../../../work/ray-query-1217/mac95/linux/iris60/masked-64.tsv) |
| [65 · Masked step + tiles + history](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-65.log) | 7.40 | 7.85 | 69.28 | 39.25 | 1.08 | 65.91 | 77 | [0.02888](../../../../work/ray-query-1217/mac95/linux/iris60/history-65.tsv) |
| [66 · Shared memory repeat](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-66.log) | 7.04 | 7.85 | 70.48 | 40.29 | 1.07 | 71.48 | 77 | [0.02973](../../../../work/ray-query-1217/mac95/linux/iris60/shared-66.tsv) |
| [67 · Tiles + history repeat](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-67.log) | 7.16 | 8.40 | 67.70 | 38.37 | 1.08 | 71.98 | 78 | [0.02795](../../../../work/ray-query-1217/mac95/linux/iris60/history-67.tsv) |
| [68 · Masked step repeat](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/run-68.log) | 7.51 | 8.40 | 67.98 | 37.96 | 1.06 | 65.24 | 77 | [0.02944](../../../../work/ray-query-1217/mac95/linux/iris60/masked-68.tsv) |

## Which work is expensive

[Run 60](../../../../work/ray-query-1217/mac95/linux/iris60/native60/layer.log) used extra timestamps. The five full ray-query pipelines averaged 42.86 ms combined. Creation IDs 0 and 5 alone consumed 31.84 ms. These numbers include application shading, traversal and memory traffic. A standalone traversal time cannot be inferred. Bottom and top level builds averaged 2.74 ms combined. The 21 other directly dispatched compute pipelines contributed 7.94 ms across 36 sampled presentations, averaged per sampled presentation. There were 1,123 sampled dispatches. The GPU image transfer averaged 0.077 ms over 575 gameplay copies. Queue waiting also includes unfinished rendering. Different windows of observation and overlap prevent these times from forming a complete breakdown.

## What changed in the driver

* [Traversal](walker.cpp) uses two integer acceptance bits, a single loop rejoin on internal misses and a bounded leading-zero calculation for leaf continuations. The sentinel bounds shifts to 0–31. Masking the popped bit keeps an empty stack empty. Distance arithmetic, tie order and primitive intersection stay intact. [SPIR-V counts](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/instructions.log) show 56 static conditional branches versus 60 in the previous step walker. Machine code can differ.
* [Presentation](x11_preview.h) supports a per-swapchain memory file on a local MIT-SHM 1.2 X server. It combines copy and channel conversion without altering mapped GPU pixels. The checked server round trip completes before reuse. The layer releases the attachment when the swapchain retires. If attach fails or the drawable size differs, ordinary XCB uploads remain available. The benchmark verifier rejects fallback in a shared-memory trial. The unmatched startup chain had zero frames. [Pixel tests](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/preview.log) compare both channel orders, input immutability, odd sizes and guard words.
* [Profiling](profile.h) separates additional dispatches from the standard timestamp groups. The optional diagnostic mode samples direct compute passes every 16th presentation from 64 onward. It uses a separate resettable timestamp pair per swapchain image for the copy. The profile assumes primary command buffers submitted once on the tested queue. It does not time indirect dispatches, individual rays or all graphics work.

## Temporal hints

The layer only uses prior distances as speculative bounds. Each of the two combined trials applied the group mapping to four ray-query modules. Counters sample one slot in 128. A single ray can contribute more than one proposal or store. A successful bound can still cost more than the work it avoids.

| Run | Accepted sampled hints | Searches retried | Entries stored | Retry fraction |
| --- | ---: | ---: | ---: | ---: |
| [65](../../../../work/ray-query-1217/mac95/linux/iris60/native65/layer.log) | 118728 | 18143 | 621800 | 13.26% |
| [67](../../../../work/ray-query-1217/mac95/linux/iris60/native67/layer.log) | 118724 | 18149 | 621795 | 13.26% |

## Image quality

NVIDIA LDR-FLIP at 67.02 pixels per degree compared complete 640×360 PNGs at waits 12, 57, 210, 400 and 600. Scores include overlays and effects. Each pair score averages all five images. [Controls 46, 47, 54, 57, 59 and 62](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/controls.log) use the original traversal and ordinary preview with scheduling and history off. There are 15 distinct control pairs. The ranges below describe observations, without a statistical equivalence threshold. The same controls are reused. The captures do not prove full-motion parity.

| Run vs six controls | Pairs | Lowest pair mean | Average | Highest pair mean |
| --- | ---: | ---: | ---: | ---: |
| Control vs control | 15 | 0.02807 | 0.03022 | 0.03291 |
| 60 | 6 | 0.02884 | 0.03050 | 0.03265 |
| 61 | 6 | 0.02905 | 0.03042 | 0.03210 |
| 63 | 6 | 0.02755 | 0.02916 | 0.03078 |
| 64 | 6 | 0.02815 | 0.03105 | 0.03335 |
| 65 | 6 | 0.02832 | 0.02977 | 0.03098 |
| 66 | 6 | 0.02959 | 0.03057 | 0.03238 |
| 67 | 6 | 0.02795 | 0.02930 | 0.03002 |
| 68 | 6 | 0.02839 | 0.02999 | 0.03183 |

The [persistent pixel check](flip_score.cpp) uses two repeats on each side, alternating A1/B1/A2/B2. Every cross comparison must reach 0.10 FLIP for a pixel while both within-path repeats stay below 0.01. Each image contains 230,400 pixels. The unchanged comparison shows why this count alone cannot attribute a lighting error to the driver. Each linked directory also contains raw coordinates and threshold coverage by capture.

| Compared runs | Wait 12 | Wait 57 | Wait 210 | Wait 400 | Wait 600 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [46 / 57 / 59 / 62](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/unchanged/counts.txt) | 0 | 28 | 0 | 1 | 0 |
| [59 / 61 / 62 / 66](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/upload/counts.txt) | 0 | 44 | 2 | 0 | 0 |
| [61 / 64 / 66 / 68](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/masked/counts.txt) | 0 | 10 | 0 | 0 | 0 |
| [61 / 65 / 66 / 67](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/combined/counts.txt) | 0 | 28 | 5 | 0 | 0 |
| [64 / 65 / 68 / 67](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/scheduling/counts.txt) | 0 | 64 | 3 | 2 | 0 |
| [57 / 64 / 59 / 68](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/outlier/counts.txt) | 0 | 77 | 1 | 1 | 0 |

## Build and verification

Follow the [existing Linux instructions](linux-pages.md) and [temporal build](temporal-reuse.md). Keep the host-generated shader headers and matching runtime together. For masked step set `COMMAND_QUERY_MASKED_STEP=ON` during full-precision header generation. This selects step traversal, the MSB stack and paired slabs. Do not pass the generation flag to the build consuming `PREPARED`. Enable `COMMAND_QUERY_TEMPORAL=ON` in both stages for the optional history path. Enable `COMMAND_QUERY_X11_PREVIEW=ON` and `COMMAND_QUERY_X11_SHM=ON` in the Linux build with xcb-shm headers and library. [Private binaries](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/bundles.sha256) include [ordinary](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/command-iris-xshm131.tar.gz), [step](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/command-iris-step132.tar.gz) and [masked step](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/command-iris-masked133.tar.gz). The existing HasVK installation and launcher remain separate.

Runtime selection is opt-in. Add `COMMAND_QUERY_PREVIEW_SHM=1` for the shared path. The combined variant also adds `COMMAND_QUERY_GROUP_TILES=1 COMMAND_QUERY_TEMPORAL=1`. Use `COMMAND_QUERY_PROFILE_DETAIL=1` with `COMMAND_QUERY_PROFILE=1` and `COMMAND_QUERY_FRAME_COST=1` for the diagnostic run. The [verifier](check_direct_vulkan.cpp) checks the requested transport, timestamp totals, sampling coverage and rejection of mismatched or clipped runs.

```text
check-direct-vulkan native60 8086:0a2e --preview-profile 16 control detail
check-direct-vulkan native62 8086:0a2e --preview-profile 16 control copy
check-direct-vulkan native64 8086:0a2e --preview-profile 16 control shm
check-direct-vulkan native65 8086:0a2e --preview-profile 16 group-history shm
```

[191 non-temporal checks](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/clean128-tests.log) and [336 masked checks](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/khronos-tests.log) passed locally. The latter includes six Khronos shader translation checks and a CTS list selection check. No new Vulkan CTS run is claimed. Local M3 Max [step](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/stepReplay/matches.txt) and [masked](../../../../work/ray-query-1217/mac95/linux/iris60/transfer/maskReplay/matches.txt) GPU replays compared 3,352,634 and 3,351,131 captured rays per mode against saved full hit records. Plain, group-history and partial-grid group-history matched byte for byte. Masked lane tiling plus history also matched. The replay exercises deliberately short bounds and verifies the retry path. This is separate from the Iris game runs.
