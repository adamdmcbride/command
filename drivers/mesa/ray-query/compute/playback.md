# GTX 1070 Ti path tracing and live Quake checks

16 December 2026 · Family-PC · NVIDIA 582.78 · PCI 10de:1b82

## Quake II RTX performance

Command led the native NVIDIA ray pipeline in 11 of 12 paired replays. These are medians of six unprofiled runs per path at each size. The [preceding session](coherence.md) used the same protocol.

| Internal resolution | Command FPS | NVIDIA FPS | Lead | Prior lead | Pairs won | ms per frame at median FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 640×360 | 80.18 | 74.35 | 7.84% | 5.17% | 5/6 | 12.47 vs 13.45 |
| 960×540 | 40.45 | 36.24 | 11.61% | 10.62% | 6/6 | 24.72 vs 27.59 |

Command's own median increased 2.53% at the lower size and 0.38% at the higher size. The latter is small relative to run-to-run variation. The closest 960×540 pair differed by just 0.030 FPS. The slower 640×360 Command run lost 2.52 FPS. Neither the previous session nor the four development profiles were pooled into these medians.

| Internal size | Session | Command FPS in pair order | NVIDIA FPS in pair order |
| --- | --- | --- | --- |
| 640×360 | 251618703-3376 | 84.995, 83.820, 78.816 | 74.852, 74.657, 74.763 |
| 960×540 | 251693328-37424 | 36.684, 40.823, 41.350 | 36.654, 36.308, 36.363 |
| 960×540 | 251818171-31092 | 40.757, 38.447, 40.145 | 36.109, 36.175, 36.179 |
| 640×360 | 251943187-37740 | 78.434, 71.526, 81.546 | 73.957, 74.044, 73.931 |

In the first two sessions the pair orders were NVIDIA first, Command first, NVIDIA first. The last two reversed those orders. All 24 runs used Quake II RTX 1.8.1 and the complete 631-frame `q2demo1` with 1280×720 output, one full indirect bounce, caustics on, dynamic resolution and VSync off. The [launcher](bench.cpp) compared 89 saved settings per pair, excluding the name and ray API. Both paths used the same generic `--fold` workgroup protections after [earlier device losses](quality.md). Timing excluded concurrent captures, in-demo screenshots and profiling. A screenshot followed each timed replay.

The control made 3,155 native ray pipeline launches per replay and no translated dispatches. Command made 3,155 translated query dispatches and zero native ray pipeline launches, with 1,262 top-level builds. Command's Windows [explicit Vulkan layer](README.md) runs Mesa's builder and our inline traversal on the physical GPU through the installed NVIDIA driver. The game still generates, shades and denoises the paths. These figures compare the game's two full rendering paths, with no game-specific driver branches, reduced sampling or resolution overrides. They cannot establish a general speed advantage for arbitrary games or an independent Windows ICD.

### Independent check with the final DLL

The final layer added query operations and optional capture synchronization after the main run. We kept its three-pair confirmation at each resolution separate. Both sizes still led by median FPS. At 640×360 the final DLL’s Command median was within 0.6% of the previous session’s Command median, and at 960×540 it was 1.2% lower. Faster than NVIDIA was repeatable by median here. A further gain over the previous Command build is uncertain.

| Internal | Command FPS | NVIDIA FPS | Medians | Lead | Pairs won |
| --- | --- | --- | --- | ---: | ---: |
| 960×540 | 38.584, 40.469, 39.801 | 36.821, 36.246, 36.285 | 39.80 vs 36.29 | 9.69% | 3/3 |
| 640×360 | 78.629, 68.394, 81.440 | 74.009, 74.018, 73.914 | 78.63 vs 74.01 | 6.24% | 2/3 |

The first series used the standard order and the second the reverse order. All six pairs matched the same 89 settings and launch counts. The slowest Command run lost by 5.62 FPS. Neither the three-pair repeat nor the main series provides comparable frame-time percentiles. No stalls or slower runs were removed. See `holdout-audit.log` for sessions 252787609-30936 and 252912250-42564.

## Changes and profile

The [shared Mesa builder](../command_bvh.cpp) now owns the ordered build in both implementations. It drops the unsorted tree build for eligible fast-build and fast-trace geometry. The [Morton pass](spatial.cpp) reduces leaf bounds directly in one workgroup for up to 1,024 slots and uses at most 128 partial bounds for larger trees. The [walker](walker.cpp) loads a 48-byte triangle in three aligned vectors and recovers its original indices from the last vector. The ABI and hit test are unchanged.

| Profile | Change | Mean first indirect pass, ms |
| --- | --- | ---: |
| pr45 | Prior selection | 5.226 |
| pr51 | Shared build | 5.434 |
| pr52 | Alternate hit flags | 5.164 |
| pr53 | Aligned triangle loads, selected | 5.145 |
| pr54 | Both walker changes | 5.183 |

Each is one 640×360 profile with 575 indirect samples. In pr53 the mean primary and direct times were 1.836 and 1.615 ms. The mean first indirect time fell 1.54% from pr45, while the 95th percentile rose from 6.843 to 6.937 ms. Mean bottom-level build time fell from 0.395 to 0.375 ms. The profile helps select variations. It does not establish repeatability on its own.

## Quake II RTX images

Six separately captured PNG pairs used the timing settings. [measure](measure.cpp) reports the maximum absolute RGB8 difference per pixel, mean absolute difference across all channels and luma SSIM. The captures agree closely with occasional large outliers. They do not establish pixel or motion identity.

| Internal | Wait | Within one level | Mean error | p99 | Peak | Pixels over 16 | SSIM |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 640×360 | 120 | 98.29% | 0.158 | 2 | 170 | 296 | 0.99878 |
| 640×360 | 300 | 98.39% | 0.088 | 2 | 93 | 159 | 0.99897 |
| 640×360 | 500 | 98.62% | 0.118 | 2 | 29 | 26 | 0.99933 |
| 960×540 | 120 | 97.41% | 0.150 | 3 | 161 | 394 | 0.99871 |
| 960×540 | 300 | 98.19% | 0.124 | 2 | 73 | 200 | 0.99861 |
| 960×540 | 500 | 98.28% | 0.152 | 2 | 45 | 27 | 0.99920 |

## Original Quake during playback

The [earlier long sequence](coherence.md) used variable frame times in timedemo mode. The unmodified Overdrive client advances exactly one recorded message per frame in that mode. Real-time demo playback interpolates from elapsed time and can advance multiple messages. Different presentation intervals can move the camera, change transient lights or alter exposure before the driver receives the next frame. These differences also occurred when comparing Command against itself.

The [launcher](bench.cpp) now has distinct paired timedemo and real-time capture modes. In each live run both clients reported `timedemo 0` and `fixedtime 0` at every screenshot. They use synchronous client updates, full speed when unfocused, consoles hidden, sound off, identical 1024×576 output and internal size, one indirect bounce, caustics on, dynamic resolution, DLSS and VSync off. Two unmodified Overdrive v1.1.11 clients replayed the same pinned `odescape.dm2` in The Necropolis. Each pair matched 527 saved settings including the generated name. Comparisons against another Command client also checked the API, 528 settings in total.

The control requires NVIDIA's pipeline **plus Command's auxiliary inline queries** to preserve the volumetric effects in this application on Pascal. The other client uses Command for all ray queries. Both clients share the GPU in these tests. There is no NVIDIA-only performance or image claim for original Quake.

### What fixed the comparison

* Simultaneous launch alone left large differences at waits 360 and 440. In pr56 an opt-in [barrier](capture_pair.h) waited at each successful presentation. For the 445-frame timedemo, 99.54% and 99.26% of pixels at those waits were within one RGB8 level, up from 13.90% and 64.54% in the earlier comparison.
* In the first wall-clock test this barrier still allowed different views at the same presentation count. At wait 24 one client was already past the bars of a window. The two Command processes in the control also diverged. This was a failure of the comparison even though the execution checks passed.
* For pr58 and pr59 the two processes exchange performance-counter timestamps, then leave the barrier early in a common millisecond, about 1–2 ms after the later arrival. They keep variable frame durations. The audit compares sequence hashes of the actual return milliseconds. All five pairs recorded equal hashes and zero late returns. This does not guarantee identical internal simulation state. The barrier is only active during synchronized image tests. We did not alter game lighting, the client clock, light intensity, particle behavior or shader content to match the images.

| Capture | Control | Presentations per side | Worst SSIM | Lowest pixels within one | Largest absolute mean luma shift | Largest absolute 16×16 mean shift |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| pr56 first live | Mixed | 103 | 0.81542 | 14.46% | 1.107 | 146.10 |
| pr56 warm live | Mixed | 103 | 0.71291 | 4.63% | 0.637 | 201.12 |
| pr56 self | Command | 103 | 0.84969 | 4.06% | 2.433 | 184.79 |
| pr58 live | Mixed | 103 | 0.99828 | 97.30% | 0.0149 | 12.46 |
| pr58 live repeat | Mixed | 103 | 0.99922 | 98.93% | 0.0088 | 1.77 |
| pr58 self | Command | 103 | 0.98347 | 98.37% | 0.0267 | 26.01 |
| pr59 long | Mixed | 258 | 0.99927 | 98.80% | 0.0161 | 6.74 |
| pr59 long self | Command | 258 | 0.99998 | 99.9998% | 0.0002 | 0.04 |

Every row summarizes five PNG pairs. The short cases captured at waits 8, 24, 42, 65 and 90. The longer cases captured at 8, 65, 130, 190 and 245. Different runs can sample different points in the replay. Only compare the two processes within a pair. Brightness uses gamma-encoded output luma on a 0–255 scale. The tile metric takes the maximum absolute signed average over non-overlapping 16×16 blocks. Both measures retain all pixels, including flashes and HUD elements.

In 14 of the 15 aligned mixed samples the 99th percentile RGB error was at most two. It was three in the remaining sample. The maximum individual channel error was 98 in a flash. At that instant the same torch, explosion, particles and HUD were visible on both sides. A separate Command-to-Command flash comparison had a maximum error of 168. These controls show how much transient effects can vary. They do not prove that every residual difference has the same cause. The earlier large view and exposure mismatch was fixed in the comparison. There is no claim of pixel identity or a lighting correction in independent, unsynchronized gameplay.

## External tests

The [Khronos Vulkan Conformance Test Suite](https://docs.vulkan.org/guide/latest/vulkan_cts.html) is the official correctness suite. It does not score how fast a game runs. The [ray-query test groups](https://github.com/KhronosGroup/VK-GL-CTS/blob/vulkan-cts-1.4.7.2/external/vulkancts/modules/vulkan/ray_query/vktRayQueryTests.cpp) include cases covering built-ins, ray flags and traversal. The [pinned mustpass file](https://raw.githubusercontent.com/KhronosGroup/VK-GL-CTS/vulkan-cts-1.4.7.2/external/vulkancts/mustpass/main/vk-default/ray-query.txt) contains 49,359 names. The [selection test](khronos.cmake) checks its SHA-256 and extracts 68 direct compute cases in four groups, 43 built-ins, 18 ray flags, four traversal controls and three watertightness checks. This is a starting subset for debugging.

There was no `deqp-vk` executable in the tested environment. No official case was executed and no Vulkan conformance is claimed. With the [matching CTS build and data](https://github.com/KhronosGroup/VK-GL-CTS/blob/main/external/vulkancts/README.md), run this focused diagnostic from the suite's runtime directory, in the isolated provider environment. Check the device, layer selection and generated query dispatches as well as the result of each case. Count unsupported and skipped cases explicitly. Official conformance requires the applicable full run and submission procedure.

```sh
./deqp-vk --deqp-caselist-file="$EVIDENCE/ray-query-compute.txt" \
  --deqp-log-filename="$EVIDENCE/ray-query-compute.qpa" \
  --deqp-log-images=disable --deqp-log-shader-sources=disable
```

The separate [Khronos glslang](https://github.com/KhronosGroup/glslang) compiler corpus provided real source inputs. Download [types](https://raw.githubusercontent.com/KhronosGroup/glslang/77380f9ed994c8b8da96e36f503841440a8daf29/Test/rayQuery-types.comp), [allOps](https://raw.githubusercontent.com/KhronosGroup/glslang/77380f9ed994c8b8da96e36f503841440a8daf29/Test/rayQuery-allOps.comp) and [address conversion](https://raw.githubusercontent.com/KhronosGroup/glslang/77380f9ed994c8b8da96e36f503841440a8daf29/Test/rayQuery-OpConvertUToAccelerationStructureKHR.comp) alongside `ray-query.txt` for the [optional tests](README.md#optional-khronos-regression-inputs).

All three shaders initially failed translation in normal and instrumented modes. After extending the [linker](lower.cpp) and [query helpers](walker.cpp), all six compile, translate and pass SPIR-V validation. This covers more operations including ray attributes, object-space transforms, vertex fetch, explicit termination, generated intersections and conversion of an acceleration structure address on the pure compute path. The mixed path rejects the latter. No new position-fetch feature is advertised. Five independent [functional probes](mask_probe.cpp) also executed on ARM64 Lavapipe for attributes, addresses and procedural intersections. That is CPU execution, separate from shader validation. The whole compute suite passed 137/137 including new 1,024, 1,025 and 8,192 triangle cases in both build modes.

[UL lists a Vulkan ray tracing pipeline for Solar Bay on Windows](https://support.benchmarks.ul.com/support/solutions/articles/44002466574-3dmark-solar-bay-system-requirements). The [3DMark DXR feature test](https://support.benchmarks.ul.com/support/solutions/articles/44002136922-overview-of-the-3dmark-directx-raytracing-feature-test) targets DirectX. Neither would isolate this Windows Vulkan inline-query implementation. For speed at equal settings, keep the game replay and verify the executed backend.

### Physical GPU checks

The final [standalone probe](windows_edge.h) embedded three fixed shaders. Each ran in fast-build and fast-trace mode on the GTX 1070 Ti. All six checks passed the 257-triangle structure, instance mask and exact readback checks. Each recorded eight rays, two commits, six misses, one compute dispatch and zero vendor ray launches. The checks cover grazing rays, translated attributes including object-space rays and vertex positions, and acceleration structure device addresses. Procedural intersections were exercised separately on the CPU. None of these private probes is a CTS result.

All 62 Windows game launches exited successfully, including 44 Quake II RTX and 18 original Quake launches. No GPU exception, display reset or unexpected restart appeared in the checked Windows events from 16:52 to 17:21:39 local time. No test processes, scheduled tasks or turn locks remained. This is a bounded test. It does not establish long-session stability. The Windows driver selection was unchanged. See `verified-launches.log`, `probe-audit.log`, `holdout.tgz` and `final-state.log`.

## Verification and artifacts

The private Command OS directory `work/ray-query-1216/playback/` contains the evidence. Run `shasum -a 256 -c SHA256SUMS` there. The version IDs refer to packages, not Git commits.

* `q2.tgz`, `full-audit.log`, `frames53-scores.txt`, `scaled53-scores.txt` contain the four profiles, two image sessions and full timing series. The pr53 DLL SHA-256 is `976ab1728af6c613d71dec107860eade0229e23970131445361174ebc1efcffa`.
* `quakes.tgz`, `quake-audit.log` and `light-scores.txt` retain the initial failed image comparisons, corrected runs and repeat controls. The first present barrier used pr56. The synchronized millisecond returns used pr58 and pr59.
* `holdout.tgz` and `holdout-audit.log` contain the independent pr59b series, an exact second extraction of pr59. The pr58, pr59 and pr60 DLL SHA-256 is `d92822017be298f02a9225f131b1f3cab83ced0c5c36fec35f3fb0e84e9f8e6e`. All four Quake II ray shaders in ordinary and instrumented modes and both build kernels compared byte for byte with the rebuilt pr53 outputs. Of 25 test inputs only the Overdrive audio trace module changed translation. Audio was disabled.
* `compute-checks.tgz`, `final-checks.tgz`, `light-check.tgz`, `khronos/` and `ray-query-compute.txt` include the initial compiler failures, shader comparisons, final CPU tests and the selected case names. `prNN*.tgz` and `selected-source.tgz` preserve builds and sources.
* `pi-receipts.tgz` and `pi2-receipts.tgz` contain two 37/37 offline ARM64 runs. The [Pi queue](../ordered-queue.md) identifies the verified package. The 257-triangle fast-build case went from 15 to seven dispatches after leaf generation. The V3D no-op shim recorded commands with zero submissions. On Lavapipe, the 15-frame CPU Quake II RTX query and pipeline captures matched exactly. The separate reference differed by one level in three pixels. No physical Pi connection, installation, GPU submission or benchmark occurred. Wait for explicit handback.
