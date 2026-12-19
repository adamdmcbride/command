# M5 Max indirect traversal and temporal lighting

17 December 2026 · [Evidence](../../../../work/ray-query-1217/mac93/) · [Previous walker](mac-traversal.md) · [Linux GPU experiment](linux-relay.md)

## Test

Quake II RTX 1.8.1 ran its own path tracer in both tests. The original client requested Vulkan ray queries through the private Command Vulkan layer and the KosmicKrisp Mesa ICD. On the Apple path, the query goes through to Metal. On the Command path, the layer translates it to a general GPU compute shader. Neither the executable nor its shaders or content changed. The timings apply to this workload on the Apple M5 Max. The same code cannot be assumed to outpace hardware on other scenes or devices.

Each timing covers the 631-frame demo, one indirect bounce, caustics, dynamic resolution disabled, VSync off, 960×540 internal and 1280×720 output. Timing turns were exclusive and did not capture images or profile. Screenshots and split GPU timestamps used separate launches. [Settings](../../../../work/ray-query-1217/mac93/m5/log/csreverse1/args) · [Hardware](../../../../work/ray-query-1217/mac93/m5/log/driver.txt) · [Images and settings verification](../../../../work/ray-query-1217/mac93/ordered-pr122.tsv) · [Game files](../../../../work/ray-query-1217/mac93/m5/log/verified-pr122) · [Runtime](../../../../work/ray-query-1217/mac93/m5/log/runtime-pr122.sha256)

## Timings

The [final paired set](../../../../work/ray-query-1217/mac93/m5/log/ordered-pr124.tsv) used the **same library** for all eight launches, with Apple pass-through and Command compute in alternating order (A C C A A C C A). Each number covers the whole timedemo. The medians are calculated before rounding.

| Path | Four runs, FPS | Median FPS | ms from median FPS |
| --- | --- | ---: | ---: |
| Apple | 204.80, 205.74, 205.47, 205.81 | 205.60 | 4.86 |
| Command | 142.37, 141.93, 142.31, 141.93 | 142.12 | 7.04 |

Apple delivered 44.7% more frames per second. The new walker used about 2.17 ms more per frame. [Runtime hashes](../../../../work/ray-query-1217/mac93/m5/log/runtime-pr124.sha256) · [Per-run hash recheck](../../../../work/ray-query-1217/mac93/m5/log/rechecked-pr124) · [Console summary](../../../../work/ray-query-1217/mac93/m5/log/pr124.log)

The [separate selection runs](../../../../work/ray-query-1217/mac93/summary.tsv) compared the previous paired walker with the new high-bit traversal. Each path had four timings. The table keeps both slower launches at the start of the second set. Two instrumented runs per path independently measured each pass with 575 intervals per run, including the game's shading operations. The Apple measurements use pass-through. One profile used the library built for the combined candidate and one used the final library.

| Path | Median FPS | Direct ms | Indirect ms |
| --- | ---: | ---: | ---: |
| Apple | 205.00 | 0.531 | 0.840 |
| Previous paired | 140.47 | 0.998 | 2.830 |
| High bit first | 141.94 | 0.975 | 2.771 |

The measured compute gain was **1.05% in FPS**, including a **2.08% reduction in indirect time**. Swapping only the box loop for one step per iteration gave 133.98 FPS. Combining that change with the high bit gave 136.51 FPS. Neither loop change is enabled. The initial mask-only alternative was also slower. [First screen](../../../../work/ray-query-1217/mac93/m5/log/ordered-pr116.tsv) · [Main comparison](../../../../work/ray-query-1217/mac93/m5/log/ordered-pr118.tsv) · [Reverse order](../../../../work/ray-query-1217/mac93/m5/log/ordered-pr123.tsv) · [Pass receipts](../../../../work/ray-query-1217/mac93/profiles.tsv) · [Aggregation](../../../../work/ray-query-1217/mac93/summary.cpp)

The original off-host check could not resolve the previous library symlink into the earlier results folder. The on-host verifier now resolves the symlink using the filesystem and checks the physical path in the loader output. The per-launch digests were checked against the files on the M5. Raw logs were retained.

## Traversal

The paired walker stores one bit per deferred sibling. With `COMMAND_QUERY_MSB_STACK=ON` the latest sibling is at bit 31. The index of the highest set bit tells the walker how many parents to skip. The two directions of traversal now shift in opposite directions. The leading-bit query on an empty mask is guarded. The ray interval, box tests, triangle arithmetic, hit order, material handling and sample count are unchanged. This option enables the existing paired path and is selected at header generation. The ordinary and previous paired builds stay available. [Code](walker.cpp) · [Options](CMakeLists.txt)

[Rebuilding](../../../../work/ray-query-1217/mac93/rebuilt.sha256) from the new setting reproduced the tested library byte for byte with the pinned builder and ordering kernels from `work/ray-query-1216/mac90/prepared`. A clean shader generation with the local glslang 16.6 differs in the builder headers from the pinned 15.2 generation. The four traversal headers and the lowered replay shader matched. Each of the [standard](../../../../work/ray-query-1217/mac93/regression-OFF.tests), [previous paired](../../../../work/ray-query-1217/mac93/regression-ON.tests) and [new paired](../../../../work/ray-query-1217/mac93/msb-ON.tests) builds passed 93 local checks. These run translation, validation and the image metric self-test. They do not constitute a Vulkan conformance suite.

The [M5 replay](../../../../work/ray-query-1217/mac93/m5/log/cqr94/reverse.log) reproduced the previous 3,351,129-ray buffer exactly. Compare [before](../../../../work/ray-query-1217/mac93/m5/log/cqr93/bin.sha256) and [after](../../../../work/ray-query-1217/mac93/m5/log/cqr94/bin.sha256). This checks the response to identical inputs, independently of temporal history. Every candidate uses the same general-purpose traversal path for all applications.

## Image quality

[Full-frame LDR FLIP](../../../../work/ray-query-1217/mac93/reverse-flip/score.tsv) at 67.02 pixels per degree, over waits 60, 120, 210, 300, 400, 500 and 600. Each path was captured twice. Comparisons include all pixels with no registration, masking, exposure adjustment or frame rejection. Lower is better.

| Paths | Pairs | Mean FLIP |
| --- | ---: | ---: |
| Apple and Command | 14 | 0.010076 |
| Apple repeats | 7 | 0.008647 |
| Command repeats | 7 | 0.010217 |

The [repeated difference check](../../../../work/ray-query-1217/mac93/reverse-flip/coverage.tsv) found **140 of 6,451,200 pixel positions** at or above 0.10 in both mixed comparisons and below 0.01 in both self-comparisons. Wait 210 had large differences even between repeats. The original [first](../../../../work/ray-query-1217/mac93/reverse-flip/pickup1.tsv) and [second](../../../../work/ray-query-1217/mac93/reverse-flip/pickup2.tsv) pickup spots remained below 0.002. A [lighting spot](../../../../work/ray-query-1217/mac93/reverse-flip/spot.tsv) at (757, 200) remained at 0.2730 and 0.2743. The mean alone cannot establish equal quality.

## Lighting diagnosis

An independent diagnostic build traced shader inputs during normal filtering. Only the diagnostics write to trace memory. The timed build has no such writes.

* At wait 60 the two paths matched motion, surface and depth tests in the [3×3 history selection](../../../../work/ray-query-1217/mac93/history.tsv) around internal coordinate (284, 150). They read different lighting at the same previous coordinate (289, 140). Apple read zero for both high-frequency and specular contributions. Command read luminance 0.12968 and 0.44597. This changed the brightest sample from (282, 150) to (284, 150), and therefore the random seed and surface data used for the bounce. [History trace](../../../../work/ray-query-1217/mac93/m5/log/pr117.log)
* At wait 59 the corresponding [direct shadow ray](../../../../work/ray-query-1217/mac93/first59.txt) started at the same 3D position but already sampled different lighting directions before traversal. The bounce hit primitive 1570 on both. When [replaying the Command ray](../../../../work/ray-query-1217/mac93/ray59.tsv) through Apple, the shadow query returned the same visibility. This rules out the traversal of that particular ray as the first difference.
* The [full wait-59 Apple replay](../../../../work/ray-query-1217/mac93/m5/log/csscene59/apple.txt) compared 3,352,634 records. It changed no nearest primitive IDs relative to Command. All 83 visibility disagreements involved a blocker at the zero lower bound. The double-precision independent geometry check agreed with Command on visibility, with [one different nearest primitive](../../../../work/ray-query-1217/mac93/oracle-scene.txt) in the 1,044,606-query geometry group on the main tree. It also found [83 visibility differences with Apple](../../../../work/ray-query-1217/mac93/oracle-apple.txt). Arbitrary blocker IDs from terminating rays are not nearest-hit failures. The [Vulkan traversal specification](https://docs.vulkan.org/spec/latest/chapters/raytraversal.html) discusses sensitivity to rounding on an emitting surface. The implementation retains valid zero-distance intersections without an origin bias.

### Testing the lighting history

In a separate diagnostic the game ran with its statistical light sampling correction disabled on **both** paths. This was the only rendering setting changed. The previous light-visibility counts [affect the probability of selecting each light](../../../../work/ray-query-1216/mac89/src/src/refresh/vkpt/shader/light_lists.h). With that feedback disabled, the [shadow directions matched](../../../../work/ray-query-1217/mac93/nostats59.txt) at (289, 140) and the [next frame's spot](../../../../work/ray-query-1217/mac93/history-spot.tsv) dropped from 0.27430 to 0.00319 FLIP. The full frame moved the other way, from [0.002056](../../../../work/ray-query-1217/mac93/stats-on.tsv) to [0.003473](../../../../work/ray-query-1217/mac93/stats-off.tsv). This isolates a feedback mechanism for one spot. It does not establish which particular earlier visibility count caused the divergence or explain every other outlier. The driver has no game-specific overrides. All scores in the main table retain the original game settings.

## Hardware notes

An auxiliary M3 Max game launch failed at [samplerFilterMinmax](../../../../work/ray-query-1217/mac93/m3/log/ashistory1/quake2rtx/baseq2/logs/console.log). The unsupported feature was left disabled. An M3 compute-only replay of 522,240 indirect nearest queries did work. A timestamp readback was invalid, so the [screening tool](../../../../work/ray-query-1217/mac93/m3/bench.cpp) used host time across repeated same-input submissions. Its [isolated results](../../../../work/ray-query-1217/mac93/m3/more.median) only selected candidates. One variant that looked faster there regressed in the M5 game. The M5 full-frame buffer checks completed before an initial auxiliary executable failed to locate its Vulkan loader. The [failed log](../../../../work/ray-query-1217/mac93/m5/log/cqr94/bench.log) is preserved. A retry with a relative loader path located Vulkan but [failed to create a second instance](../../../../work/ray-query-1217/mac93/m5/log/cqr95/bench.log) under the game layer. That happened after all eight validated game processes exited successfully, so the combined script returned 1. A [separate retry](../../../../work/ray-query-1217/mac93/cqr96.command) ran the pre-lowered kernels directly through the same private ICD with no game layer active. [All 48 trials](../../../../work/ray-query-1217/mac93/m5/log/cqr96/bench.log) returned identical hits. The [median time](../../../../work/ray-query-1217/mac93/m5/log/cqr96/medians.txt) for the isolated indirect geometry queries fell from 2.043 to 1.990 ms, including queue and fence overhead. These runs used repeated submissions of the same data, skipped the first two trials, and padded the final workgroup batch. Only the full game timings above compare the two rendering paths.
