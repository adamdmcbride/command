# Compact upper BVH pairs on the GPU

17 December 2026 · [Measurements and images](../../../../work/ray-query-1217/mac95/linux/compact115/report.html) · [Local evidence](../../../../work/ray-query-1217/mac95/linux/compact115/) · [Archive checksums](../../../../work/ray-query-1217/mac95/linux/compact115/packages.sha256)

Keep the 64-byte traversal enabled. This experiment measures what happens when the GPU reads a smaller bounding volume hierarchy (BVH) during path tracing. The 32-byte option lost throughput on the GeForce. Smaller records alone did not recover that cost on either captured indirect workload.

## What changed

The [Mesa compute layer](layer.cpp) implements a subset of Vulkan compute ray queries above a selected driver. The game still chooses rays, shading, bounce count and denoising. This is an opt-in layer. No system driver, game files, application decisions, or game-specific shaders were changed. A client that only accepts a ray tracing pipeline cannot automatically use this query implementation.

* The [spatial builder](spatial.cpp) stores 32-byte child pairs in retired leaf-bounds scratch after the level barrier. A pair has an FP32 base per axis, biased power-of-two scales, two visibility bits, three 10-bit offsets per axis and a bit selecting the anchored lower endpoint. The GPU checks the decoded bounds enclose the exact pair. An invalid scale, overflow, unsupported link or unsafe endpoint selects full precision.
* Only ordered triangle bottom-level trees with capacity at least 512 qualify. The eligible heap index range is `1 <= i < capacity / 4`. Top-level trees, procedural geometry, the bottom two levels and shortcut leaves keep their original representations. Existing full pairs stay in place. The extra copy fits existing scratch space. Pair size alone is not a measure of memory traffic or total allocation size.
* The [walker](walker.cpp) descends implicit internal links when one conservative child intersects. If both do, the original FP32 boxes decide order and deferral. This matters for rays that stop at the first accepted hit. The first prototype changed 619 and 761 such hit IDs on the two recorded scenes. The corrected traversal matched the control on all **6,703,765** complete 32-byte records, including distances and barycentrics. [Hashes](../../../../work/ray-query-1217/mac95/linux/compact115/identical.sha256) · [Scene 59](../../../../work/ray-query-1217/mac95/linux/compact115/m3-refined-59.log) · [Scene 60](../../../../work/ray-query-1217/mac95/linux/compact115/m3-refined-60.log)
* The [regular builder](../command_bvh_shader.cpp) clears the two cache header words on rebuild. Compact preparation hashes the four traversal headers and two construction kernels together. CMake rejects mixed headers, wrong ordering settings and incompatible capture or relay modes. These checks protect the private buffer layout.

## Quake II RTX 1.8.1

Each comparison uses the same 631-frame q2demo1 workload within a machine. Both enable one bounce and caustics with VSync and dynamic resolution disabled. The machines use different settings. Compare variants within each machine only.

### Linux Mac, Intel Iris 5100

On the physical Iris 5100 with Mesa HasVK, the 64-byte and 32-byte paths ran at 3.757 and 3.816 FPS. The 260 ms minimum frame period limits both. GPU time across the five query passes was 20.2% higher with compact traversal. CPU package temperature peaked at 76°C and 76°C, respectively, with no thermal pauses or increments to the package throttle count. The game rendered at 320 × 180 into a 640 × 360 output with a desktop preview.

The game ran through the private descriptor-page profile with reduced texture residency, direct on-device build and traversal, hardware timestamps, proof counters, fixed CPU affinity and a synchronous X11 preview of the offscreen swapchain. Preview checks confirm 672 updates per run. Visibility on top of every other window was not verified. Each run held the shared device lock exclusively. Other tests ran between the two launches. These single runs are sensitive to thermals, CPU work and pacing. There is no uncapped FPS estimate.

| Per-run metric | [64 B](../../../../work/ray-query-1217/mac95/linux/compact115/checked-native40.log) | [32 B](../../../../work/ray-query-1217/mac95/linux/compact115/checked-native41.log) |
| --- | ---: | ---: |
| Game FPS | 3.75745 | 3.81566 |
| Rays | 244,662,471 | 244,663,731 |
| Sum of query pass means, ms | 42.020 | 50.528 |
| Sum of build pass means, ms | 2.581 | 3.013 |
| GPU query 0, ms | 13.979 | 17.023 |
| GPU query 1, ms | 0.902 | 1.237 |
| GPU query 2, ms | 0.548 | 0.822 |
| GPU query 4, ms | 9.254 | 10.025 |
| GPU query 5, ms | 17.336 | 21.421 |
| Peak package °C | 76 | 76 |

The [compact layer log](../../../../work/ray-query-1217/mac95/linux/compact115/native41/layer.log) recorded 287585 sampled root accesses. Each pass has 575 measured observations. Timestamps include surrounding compute shader work and the instrumented variant adds sparse counter updates. Total pass time cannot be converted to game FPS by taking its reciprocal.

[Five LDR-FLIP comparisons](../../../../work/ray-query-1217/mac95/linux/compact115/iris-paired.tsv) at cumulative waits 12, 57, 210, 400 and 600 gave mean 0.028533, largest frame p99 0.591561 and maximum pixel error 0.917052. The largest decrease in average 8-bit luma across any 32 × 32 patch was 8.43 levels. The largest increase was 9.78. In these five comparisons, 15 pixels went from luma above 16 to exact black. These are diagnostics, with no acceptance threshold.

The adaptive schedule requested 178.305 s across 671 presentation intervals for the control and 175.432 s for compact. The game timer covered 631 frames and fell by 2.56 s. The 1.55% FPS increase cannot be attributed to traversal.

The biggest difference occurs at wait 210. The red particles on the right appear in different places. That frame alone has mean FLIP 0.06439 and peak 0.917 at (605, 154). The first frame has mean 0.000005. No pixels were masked. The game emitted 1,260 more rays in the compact run. Independent playback does not guarantee identical inputs.

An older Iris run used the same 64-byte traversal shaders and five capture points with a different layer build and system state. It averaged 0.02808 against today’s control and 0.02718 against compact. This puts the current gap in context. A same-build repeat on the current kernel would be needed to isolate variation. [Earlier reference vs control](../../../../work/ray-query-1217/mac95/linux/compact115/iris-historical-40.tsv) · [Earlier reference vs compact](../../../../work/ray-query-1217/mac95/linux/compact115/iris-historical-41.tsv)

The control startup log includes three loader errors for an AppleDouble file named `._VkLayer_command_compute.json`. The actual manifest and library matched their SHA-256 digests. The selected device, query counts and preview confirm execution. The [metadata was moved](../../../../work/ray-query-1217/mac95/linux/compact115/metadata-base115.log) out of the search path and excluded from the archives. The original logs are retained.

### Windows, GTX 1070 Ti

The installed NVIDIA adapter was 10de:1b82 on driver 582.78. The other two adapters did not run this test. Output was 1280 × 720 at 75% internal resolution (960 × 540). The same general workgroup folding pass was enabled on both paths. Command used VK_KHR_ray_query through the compute layer. NVIDIA used the game's VK_KHR_ray_tracing_pipeline path with the vendor implementation. This measures complete game paths, including their different shader implementations. No counters or profiling were enabled for timed runs.

| Path | Three runs in FPS | Median FPS |
| --- | --- | ---: |
| Command 64 B | 49.16, 46.27, 48.23 | 48.23 |
| Paired NVIDIA | 36.94, 36.65, 36.57 | 36.65 |
| Command 32 B | 25.03, 24.64, 24.79 | 24.79 |
| Paired NVIDIA in reversed order | 36.68, 36.58, 36.43 | 36.58 |

The 64-byte median exceeded its paired NVIDIA median by 31.6%. The compact median fell 48.6% below the 64-byte median. These are two short batches with reversed path order and distinct controls. The sampled NVIDIA GPU temperature peaked at 73°C in both batches. All 12 timing runs and four image runs finished with 672 presentations and no reported layer errors per launch. The measured query or vendor dispatch count was 3,155 per launch.

Separate untimed runs captured gameplay at cumulative waits 120, 300 and 500. The final screenshot of the timed run includes the console and is excluded. LDR-FLIP at 67.020645 pixels per degree, lower is closer, averaged over all pixels then equally over images.

| Paired gameplay captures | Mean FLIP | Highest frame p99 |
| --- | ---: | ---: |
| [64 B vs 32 B](../../../../work/ray-query-1217/mac95/linux/compact115/pc-paired.tsv) | 0.005460 | 0.03004 |
| [NVIDIA repeat](../../../../work/ray-query-1217/mac95/linux/compact115/pc-native-repeat.tsv) | 0.002307 | 0.03068 |
| [NVIDIA vs 64 B](../../../../work/ray-query-1217/mac95/linux/compact115/pc-control-vendor.tsv) | 0.008018 | 0.05333 |
| [NVIDIA vs 32 B](../../../../work/ray-query-1217/mac95/linux/compact115/pc-packed-vendor.tsv) | 0.007500 | 0.05199 |

There is no pre-agreed perceptual pass threshold. A repeat of the NVIDIA path also differs. The compact vs control comparison reached a local peak of 0.720 on the first image. Matched settings, exact same-input replay and these stills do not establish identical quality throughout motion or eliminate every lighting difference.

[Patch diagnostics](../../../../work/ray-query-1217/mac95/linux/compact115/patches.tsv) use the [same PNGs](../../../../work/ray-query-1217/mac95/linux/compact115/patches.cpp), scanning every 32 × 32 window with 0.2126 R + 0.7152 G + 0.0722 B on 8-bit RGB. The largest average darkening on the GeForce was 0.58 levels between Command builds, 0.68 between NVIDIA repeats and 1.75 between NVIDIA and compact. These averages can hide isolated pixels.

## Independent GPU checks

An Apple M3 Max ran the compact kernel over two captures originally made on the M5. The [CPU reference encoder](compact_reference.h) supplied 9,686 and 26,366 active compact pairs to [Vulkan replay](vulkan_queries.cpp). Separately, on-device construction and [readback](order_check.h) passed 16 probe combinations covering masks, grazing, shared edges and origin planes at 128 (fallback), 257, 4,097 and 8,192 primitives. The [97 local tests](../../../../work/ray-query-1217/mac95/linux/compact115/final.tests) include normal and instrumented lowering and SPIR-V validation. These are local development checks, separate from Khronos conformance.

The [replay timer](../../../../work/ray-query-1217/mac95/linux/compact115/bench.cpp) isolated 522,240 indirect rays per scene, padded to eight groups of 65,536 rays. Each batch repeats the dispatch 24 times. The following are medians of 12 alternating trials per variant, summing submit-to-fence durations over batches and dividing by 24. They exclude builds and host packing. Output buffers were checked against the control each trial.

| Experimental layout | Scene 59 control → trial (ms) | Scene 60 control → trial (ms) |
| --- | ---: | ---: |
| Conservative 32 B | 3.138 → 5.737 | 2.602 → 4.699 |
| Exact 48 B upper boxes | 3.008 → 3.309 | 2.482 → 2.759 |
| Exact 56 B blocks with limited link range | 2.995 → 3.230 | 2.484 → 2.691 |

The 48-byte and 56-byte variations are offline experiments in the run directory. They were not shipped in the layer. The measurements do not isolate cache misses, ALU cost or register pressure. The additional decode, divergence and fallback work are plausible costs to isolate with hardware counters.

## Build and validation

Prepare a clean host build using the existing [build instructions](README.md). Add the following flags to the generator configuration.

```sh
-DCOMMAND_QUERY_COMPACT_BVH=ON -DCOMMAND_QUERY_SAH_LEVELS=1 \
-DCOMMAND_QUERY_SINGLETON_LEAVES=ON -DCOMMAND_QUERY_MSB_STACK=ON
```

Build the `headers` target. Pass the resulting directory as `PREPARED` to each cross-build, repeating the first three flags and omitting `COMMAND_QUERY_MSB_STACK` at consumption. To reproduce the control, use OFF for compact in both steps. The six control shaders matched the prior uncompressed profile. Enable `COMMAND_QUERY_VULKAN_REPLAY` on hosts with a Vulkan SDK for the standalone probe and replay. Proof mode alone reports the sparse compact traversal counter. It is not a total node count.

* [Iris Linux x86-64](../../../../work/ray-query-1217/mac95/linux/compact115/iris-linux.tar.gz) includes both layers. The compact layer uses the device builder, descriptor pages, resident library and X11 preview. [Control launch](../../../../work/ray-query-1217/mac95/linux/compact115/run40.command) · [Candidate launch](../../../../work/ray-query-1217/mac95/linux/compact115/run41.command)
* [Pascal x64](../../../../work/ray-query-1217/mac95/linux/compact115/pascal-x64.zip) contains the Windows control and candidate plus the Linux candidate. The [test-only adapter selector](test_adapter.h) supports `COMMAND_TEST_ADAPTER=gtx1080ti` for 10de:1b06. Only the GTX 1070 Ti ran on Windows. [NVIDIA PCI IDs](https://download.nvidia.com/XFree86/Linux-x86_64/570.124.04/README/supportedchips.html)
* [Pi 5 Linux ARM64](../../../../work/ray-query-1217/mac95/linux/compact115/pi5-arm64.tar.gz) includes a separate private V3DV build, layer, probe and instructions. The Pi remained offline. No physical run, shader compilation on V3D, or stability result is implied. Keep the queued checks behind the explicit handback and memory and display checks.

The [receipt verifier](../../../../work/ray-query-1217/mac95/linux/compact115/verify.cpp) checks the reports against the local game logs, frame counts, probe checks and comparison tables. From the unpacked evidence directory, run the direct Vulkan verifier for each Linux launch before checking the combined results.

```sh
host-packed/check-direct-vulkan native40 8086:0a2e --preview 260 > checked-native40.log
host-packed/check-direct-vulkan native41 8086:0a2e --preview 260 > checked-native41.log
c++ -std=c++17 -O2 verify.cpp -o verify
./verify native40 native41
shasum -a 256 -c identical.sha256
shasum -a 256 -c packages.sha256
```
