# Quake II RTX on the Iris 5100

17 December 2026 · [Frame timelines and gameplay comparisons](../../../../work/ray-query-1217/mac95/linux/iris60/report.html) · [Local results](../../../../work/ray-query-1217/mac95/linux/iris60/) · [Earlier compact BVH tests](compact-bvh.md)

The best complete run averaged **7.24 FPS**. The fastest continuous 120-frame interval averaged 8.50 FPS. The quickest measured work interval before pacing took 52.25 ms. None of the 1,893 individually metered gameplay frames met the 16.67 ms target. The higher frame rate reflects reduced waiting as well as any changes to actual rendering cost.

## What changed

The [shader generator](walker.cpp) has an opt-in full-precision traversal mode. `COMMAND_QUERY_STEP_TRAVERSAL=ON` selects paired slabs and the MSB stack. The outer loop reconverges after one internal pair. The most recent deferred sibling link is already available from the last pair. Its stack bit is cleared before a candidate is returned or a top-level continuation is saved, so the cached link is local to one traversal call. No masks, intersections or game logic change.

The [desktop preview](x11_preview.h) records reusable copy commands per swapchain image. With `COMMAND_QUERY_PREVIEW_BATCH=1` the layer queues the XCB requests together before checking each for errors. The preview uses one queue and waits for copy completion before reuse. It still performs synchronous readback. The Xwayland records verify display updates and cannot prove continuous foreground visibility.

The [supervisor](thermal_run.cpp) and [controller](thermal_pacing.h) accept an opt-in ramp. Set `COMMAND_QUERY_ADAPTIVE=1`, `COMMAND_QUERY_RAMP=1` and use the matching layer and supervisor. The ramp starts 200 ms above the minimum period. After four windows of 40 samples, approximately 50 ms per sample, it can remove 5 or 12 ms in a cool window. It holds the interval at 74–75°C and adds 5, 20 or 50 ms when the peak reaches 76, 77 or 79°C. Added delay is capped at 250 ms. Missing or mismatched feedback forces a one-second interval and a failed check. The previous pacing policy remains available.

The hard limits are unchanged. Pause at 81°C, resume at or below 74°C, abort at 85°C or on a fourth pause. All runs used the shared hardware lock with power, memory, display and cooling checks. No fan, clock, application or system configuration changes.

## Measurements

Command OS kernel 7.4.0-rc7-command-hsw13 on the MacBookPro11,1. The private HasVK ICD and [Command Mesa compute layer](README.md) selected PCI 8086:0a2e. Unmodified Quake II RTX 1.8.1, q2demo1, 631 frames, 320 × 180 internal and 640 × 360 output, reduced texture residency, one bounce, caustics on, VSync and dynamic resolution off, CPU affinity 0. Each run submitted 3,155 compute ray-query dispatches, 1,262 top-level builds and 672 preview updates. Each reported zero layer errors, no thermal pauses and no increase in the package throttle count. The Pi stayed offline.

The [previous 3.76 FPS control](../../../../work/ray-query-1217/mac95/linux/iris60/../compact115/checked-native40.log) used a 260 ms floor, per-ray counters and timestamps. These new runs disabled the counters and retained hardware timestamps. The 16 ms minimum interval allows a 60 FPS result if the hardware can sustain it. The adaptive delay was substantially longer in practice.

| Run | FPS | Queries (ms) | Builds (ms) | Work (ms) | Pacing (ms) | Peak °C |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [160 ms minimum](../../../../work/ray-query-1217/mac95/linux/iris60/checked-42.log) | 6.11 | 40.47 | 2.51 | — | — | 76.00 |
| [Adaptive control](../../../../work/ray-query-1217/mac95/linux/iris60/checked-43.log) | 7.24 | 42.58 | 2.71 | 77.32 | 60.72 | 77.00 |
| [Deeper tree](../../../../work/ray-query-1217/mac95/linux/iris60/checked-44.log) | 7.09 | 41.70 | 2.67 | 76.22 | 64.89 | 79.00 |
| [Step traversal + batched preview](../../../../work/ray-query-1217/mac95/linux/iris60/checked-45.log) | 6.68 | 40.55 | 2.64 | 73.28 | 76.42 | 78.00 |

Five GPU pass means, 575 observations each after warm-up, include their surrounding compute shading. The build column sums the BLAS and TLAS means. The wall-clock measurements cover every path-traced frame, including normal screenshot requests. CPU and GPU work overlap. Do not add the GPU columns to the wall-clock times.

| Run | Before copy (ms) | Wait and copy (ms) | Desktop (ms) | Frame p95 (ms) | Best 120 FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| [Adaptive control](../../../../work/ray-query-1217/mac95/linux/iris60/native43/layer.log) | 6.24 | 66.72 | 4.36 | 187.17 | 8.15 |
| [Deeper tree](../../../../work/ray-query-1217/mac95/linux/iris60/native44/layer.log) | 6.34 | 65.67 | 4.21 | 187.17 | 8.50 |
| [Step traversal + batched preview](../../../../work/ray-query-1217/mac95/linux/iris60/native45/layer.log) | 6.20 | 64.25 | 2.83 | 179.10 | 7.53 |

Run 45 reduced the measured work before pacing from 77.32 to 73.28 ms relative to run 43. GPU query time fell from 42.58 to 40.55 ms and the desktop stage from 4.36 to 2.83 ms. Pacing rose from 60.72 to 76.42 ms, so the final build averaged 6.68 FPS. The 160 ms control also measured 40.47 ms for queries. These results do not establish a repeatable traversal win. The new traversal stays opt-in.

The tests used [isolated Linux packages](../../../../work/ray-query-1217/mac95/linux/iris60/iris-thermal-linux-x64.tar.gz) with [verified checksums](../../../../work/ray-query-1217/mac95/linux/iris60/archive.sha256). Run 43 used `meter117`, run 44 used `split118`, and run 45 used `lane120` with the batched preview. [Handback](../../../../work/ray-query-1217/mac95/linux/iris60/handback.log) confirmed the game and its supervisor had exited.

The wait stage includes outstanding rendering and the readback command. The desktop stage includes X11 transfer and present. Frame p95 includes pacing. Only consecutive frames containing all five path-tracing dispatches contribute to the best 120-frame rate. The trials are single passes with shared hardware jobs between runs. Small differences can reflect temperature, cache and clock changes.

## Image and intersection checks

Five full-frame LDR-FLIP comparisons per pair at 67.02 pixels per degree. Independent gameplay includes changing particles and temporal lighting, especially at wait 210. No masked regions. The five captures alone cannot prove equal quality throughout motion.

| Comparison | Wait 12 | 57 | 210 | 400 | 600 | Mean |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [Previous control vs 160 ms](../../../../work/ray-query-1217/mac95/linux/iris60/control-42.tsv) | 0.000017 | 0.017502 | 0.072257 | 0.039890 | 0.032934 | 0.032520 |
| [160 ms vs adaptive](../../../../work/ray-query-1217/mac95/linux/iris60/timing-43.tsv) | 0.000002 | 0.017135 | 0.075434 | 0.037425 | 0.021522 | 0.030304 |
| [Adaptive vs deeper tree](../../../../work/ray-query-1217/mac95/linux/iris60/split-44.tsv) | 0.000002 | 0.017237 | 0.070951 | 0.037107 | 0.021994 | 0.029458 |
| [Adaptive vs step and batch](../../../../work/ray-query-1217/mac95/linux/iris60/lane-45.tsv) | 0.000002 | 0.016623 | 0.069504 | 0.039265 | 0.021035 | 0.029286 |

A separate [M3 Max replay](../../../../work/ray-query-1217/mac95/linux/iris60/replay/) over two saved scenes matched all 6,703,765 32-byte hit records against the full-precision control. For 522,240 indirect rays per scene, the step variant took 2.902 vs 2.966 ms and 2.403 vs 2.483 ms, medians of 12 trials on that GPU. [All 16 device probes](../../../../work/ray-query-1217/mac95/linux/iris60/probes-validated/) passed. The first check used a verifier expecting compact headers and another omitted the origin-plane expectation. Those failures were retained separately. The matched build and corrected test fixtures ran the complete matrix.

## Verification

Use the [existing build](README.md) and [Linux prerequisites](linux-pages.md). The control uses `COMMAND_QUERY_SAH_LEVELS=1`, `COMMAND_QUERY_SINGLETON_LEAVES=ON`, and `COMMAND_QUERY_MSB_STACK=ON` when generating the headers. The deeper tree uses level 2 at generation and consumption. Select step traversal only during generation. The Linux build uses the device builder, resident library, descriptor pages and X11 preview. Set `COMMAND_QUERY_FRAME_COST=1` with the supervised preview to record the timing series.

The [98 local tests](../../../../work/ray-query-1217/mac95/linux/iris60/updated.tests) include thermal and frame receipt checks. The [verifier](check_direct_vulkan.cpp) checks every scheduled interval, GPU pass counts, preview completion, thermal events, image dimensions and frame times. Run from the evidence directory with the native verifier on PATH.

```sh
check-direct-vulkan native43 8086:0a2e --preview-profile 16
check-direct-vulkan --self-test
```
