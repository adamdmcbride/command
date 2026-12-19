# M5 Max traversal, lighting and Linux replay

17 December 2026 · [Prior measurements](mac-profile.md) · [Evidence directory](../../../../work/ray-query-1217/mac91/) · [Layer build hashes](../../../../work/ray-query-1217/mac91/rebuild.sha256)

## Quake II RTX on the M5 Max

The paired traversal improved median game throughput by **3.8%**. Apple delivered **1.52×** the new median FPS. Both paths used the same visual settings. The two pickup errors are fixed, with measurable differences elsewhere.

| Path | Four FPS samples in run order | Median FPS | ms per frame from median FPS | Indirect pass, mean ms |
| --- | --- | ---: | ---: | ---: |
| Apple Metal ray queries | 204.08, 205.00, 204.67, 204.87 | 204.77 | 4.88 | 0.841 |
| Original compute traversal | 129.62, 129.54, 129.44, 129.52 | 129.53 | 7.72 | 3.216 |
| Paired compute traversal | 128.75, 134.14, 134.71, 135.00 | 134.43 | 7.44 | 3.007 |

The new code won three of four compute comparisons. The slowest new run trails the original by 0.7%. The [run order](../../../../work/ray-query-1217/mac91/m5/log/pr105.log) balances which implementation went first. These are four 631-frame timedemos per path in an exclusive M5 GPU window. [Verified runs](../../../../work/ray-query-1217/mac91/ordered-pr105.tsv) · [Machine load](../../../../work/ray-query-1217/mac91/m5/log/load-pr105.txt) · [Pass timings](../../../../work/ray-query-1217/mac91/pass-times.tsv)

Each profiled pass has two independent 575-sample windows. The indirect pass is query dispatch 5, including the game's lighting shader. Profile runs, screenshots and instrumented SPIR-V traces are excluded from FPS. The indirect pass improved by 0.208 ms (6.5%). Direct lighting fell from 1.108 to 1.053 ms. Indirect lighting still costs 2.167 ms more than the Apple path.

Both paths run the original ARM64 executable, shaders and assets through Command’s Vulkan layer and the private Mesa KosmicKrisp build-rt5 ICD on Metal. The Apple path passes the original ray queries to Metal via Mesa. Command lowers them to ordinary GPU compute. The game supplies the path tracer for both. This compares the two traversal paths, without measuring utilization of individual hardware units. The internal resolution is 960×540, with 1280×720 output, one indirect bounce and caustics enabled. VSync and dynamic resolution are off. [Arguments](../../../../work/ray-query-1217/mac91/m5/log/ctfixed1/args) · [Game and shader checks](../../../../work/ray-query-1217/mac91/m5/log/verified-pr105) · [Runtime hashes](../../../../work/ray-query-1217/mac91/m5/log/runtime-pr105.sha256)

## What changed

* [Walker](walker.cpp) tests the two child boxes in parallel using two-component vectors. It preserves left-first ties, skips zero masks and avoids recomputing a world ray reciprocal when returning from an identity instance. The opt-in `COMMAND_QUERY_PAIR_SLAB` setting keeps these experiments separate from the shared BVH builder and earlier select option. The current defaults for other GPUs are unchanged.
* [Layer](layer.cpp) orders native KosmicKrisp builds that reuse a nonzero scratch base in a command buffer. A build-to-build dependency protects the read/write scratch work. A later shader consumer alone did not protect these builds. The change leaves independent scratch addresses and the application's batch structure intact. It covers repeated bases within one recording, with no inference about partially overlapping ranges or cross-queue synchronization. Applications still own their Vulkan dependencies.
* The implementation contains no game, map, object, material or shader-name checks. The traces below are separate local diagnostics. The timed layer contains no value capture. The Apple path and the new compute path used the same layer binary for both timing and image runs. The original compute control used the same host sources with the original walker.

## Lighting checks

Two regions that previously differed consistently now return the same primary and indirect instance and primitive IDs. At wait 60 the Apple path had selected the object below a thin surface on 138 of 3,200 primary queries. At wait 400 it did so on 31 of 2,048. Both discrepancies fell to zero. Each frame now also has matching queries through the cover. The remaining shadow visibility differences in the two regions were 1 and 2.

[First region before](../../../../work/ray-query-1217/mac91/60.count) · [After](../../../../work/ray-query-1217/mac91/check60.count) · [Second region before](../../../../work/ray-query-1217/mac91/400.count) · [After](../../../../work/ray-query-1217/mac91/check400.count) · [Trace source](../../../../work/ray-query-1217/mac91/code/compute/trace_values.h) · [GPU logs](../../../../work/ray-query-1217/mac91/m5/log/pr106.log)

Changing opacity, intersection depth or excluding hits at the ray origin did not resolve the first pickup. Staging the geometry helped. An isolated [barrier without staging](../../../../work/ray-query-1217/mac91/ascontrols1.count) worked too. The final implementation only adds a barrier on scratch reuse. [Narrow build-to-build control](../../../../work/ray-query-1217/mac91/asscope1.count) · [Second location](../../../../work/ray-query-1217/mac91/asscope400.count)

### Full-frame LDR FLIP

Two independent screenshots per renderer at each of seven demo positions, captured in Apple, Command, Command, Apple order, with the production layer. The [scorer](flip_score.cpp) uses full 1280×720 PNGs at 67.02 pixels per degree. It applies the same sRGB conversion and neither masks areas nor adjusts exposure. Lower is closer.

| Comparison | Pairs | Mean FLIP |
| --- | ---: | ---: |
| Apple vs paired compute | 14 | 0.009726 |
| Apple vs Apple | 7 | 0.009692 |
| Compute vs compute | 7 | 0.008648 |

At wait 60, pixel (78,403) improved from 0.70356 / 0.70354 to 0.00102 / 0.00100. At wait 400, (891,317) improved from 0.53301 / 0.53308 to 0.00232 / 0.00181. Over seven frames, **145** of 6,451,200 pixel positions scored at least 0.10 in both cross-path comparisons while scoring below 0.01 in both repeat checks, down from **1,068** on the earlier runs. These cutoffs are descriptive choices. See the other thresholds and the raw repeat scores for sensitivity. Wait 210 contains rapidly changing particles and accounts for most of the differences above 0.10 before filtering for repeatability. Its two self-comparisons averaged about 0.040.

[Verified captures](../../../../work/ray-query-1217/mac91/ordered-pr104.tsv) · [All scores](../../../../work/ray-query-1217/mac91/quality/flip.tsv) · [Rechecked coordinates](../../../../work/ray-query-1217/mac91/quality/prior.tsv) · [Peak pixels](../../../../work/ray-query-1217/mac91/quality/peaks.tsv) · [Earlier coverage](../../../../work/ray-query-1217/mac91/quality/before-coverage.tsv) · [New coverage](../../../../work/ray-query-1217/mac91/quality/fixed-coverage.tsv) · [First FLIP map](../../../../work/ray-query-1217/mac91/quality/60-mixed1-flip.png)

One residual peak at (757,200) scored 0.274 in both pairs. [Nearby invocation (284,150,0)](../../../../work/ray-query-1217/mac91/hotspot61.txt) returned primary instance 30, primitive 1582 and the same barycentrics. Hit distance differed by 0.00003052 world units. The indirect query returned primitive 1647 vs 1570. This identifies divergence at the next bounce. A single differing float does not establish causation. [Regional comparison](../../../../work/ray-query-1217/mac91/check61.count)

An experimental [weighted depth calculation](../../../../work/ray-query-1217/mac91/weighted.cpp) improved the predicted rate of exact Apple hit distances for a subset of static geometry from 51.8% to 58.9% in a [CPU estimate](../../../../work/ray-query-1217/mac91/precision.tsv). In two real [GPU captures](../../../../work/ray-query-1217/mac91/ordered-pr107.tsv) the same peak remained at [0.274](../../../../work/ray-query-1217/mac91/weighted-flip/spot.tsv). The repeat-filtered count fell to 106, but the [cross-path mean](../../../../work/ray-query-1217/mac91/weighted-flip/score.tsv) rose to 0.010062. These runs do not establish an improvement. The experiment stays out of the layer.

## Intel Iris 5100 on the x86-64 Linux Mac

The experimental Command HasVK driver on Linux exposed Vulkan 1.4.370 with buffer device addresses. It lacked native KHR acceleration structures and ray queries. The [Vulkan replay host](vulkan_queries.cpp) runs the actual compute walker by lowering the standard [replay shader](replay_query.cpp) ahead of time and rebasing all tree links to the target device. It neither installs a driver nor advertises unsupported extensions.

The M5 wait-60 capture contained 3,351,129 rays and 23 trees. After a 64-ray smoke test and a 65,536-ray sample, 52 bounded submissions on the Iris completed the entire capture. The final group is padded by duplicating the last input and ignoring surplus output lanes. All rays were comparable without game any-hit code.

* **Zero** visibility and closest-ID errors against the M5 compute capture. The shadow check compares hit/miss, since a terminating ray can legally return a different first blocker.
* 1,563,412 rays hit on both GPUs. Of those, 1,255,506 distances and 939,554 barycentric pairs matched bit for bit. The mean absolute hit-distance difference was 0.00000470 world units. The old and paired walkers produced byte-identical 107,236,128-byte output buffers **on the Iris**.
* This is a traversal replay of a real frame. It imports existing BVHs and recorded ray inputs. The Linux test did not run the game, build the scene on the Iris, shade the results, measure FPS or perform FLIP on that GPU. The [x86-64 Vulkan layer](../../../../work/ray-query-1217/mac91/linux/cross-layer.log) was cross-compiled separately. The optional Linux follow-up for the rejected weighted depth formula timed out waiting for the shared test lock before submitting GPU work. HasVK also reported incomplete Haswell Vulkan support. The Pi stayed offline.

[Driver](../../../../work/ray-query-1217/mac91/linux/device.txt) · [Small tests](../../../../work/ray-query-1217/mac91/linux/first.log) · [Full replay](../../../../work/ray-query-1217/mac91/linux/frame.log) · [Control](../../../../work/ray-query-1217/mac91/linux/prior.log) · [Output hashes](../../../../work/ray-query-1217/mac91/linux/prior-vs-new.txt) · [Independent readback](../../../../work/ray-query-1217/mac91/linux/verify-frame.log) · [Executed x86-64 host source](../../../../work/ray-query-1217/mac91/linux/full.cpp)

## Reproduction and checks

The CMake configuration enables `COMMAND_QUERY_PAIR_SLAB=ON` at header generation. To use prebuilt headers, leave the option off in the consuming build. For the timed builds the original builder and ordering headers were held constant, since different glslang releases change their SPIR-V. All four traversal headers matched the fresh native builds for each setting. The timed candidate rebuilt byte for byte. Both configurations passed 93 local tests each, covering 23 SPIR-V modules in normal and proof modes, their validators and the image metric self-test. These are local tests, separate from official hardware conformance runs.

[Modules](../../../../work/ray-query-1217/mac91/modules.txt) · [Paired tests](../../../../work/ray-query-1217/mac91/final-check-ON.tests) · [Original tests](../../../../work/ray-query-1217/mac91/final-check-OFF.tests) · [Rejected old timing log](../../../../work/ray-query-1217/mac91/ordered-negative.log) · [Rejected corrupt readback](../../../../work/ray-query-1217/mac91/linux/bad-writer.txt) · [Hashes](../../../../work/ray-query-1217/mac91/SHA256SUMS)

Use the [timing commands](../../../../work/ray-query-1217/mac91/pr105.command) and [capture commands](../../../../work/ray-query-1217/mac91/pr104.command) in an isolated copy of the M5 test folder. Preserve the same game and driver hashes. Use `check-mac-vulkan log --ordered-series` with the batch name and ordered job list to verify receipts. The new `flip-score 1280 720 --coverage-png A1.png C1.png A2.png C2.png` mode records cross-path and repeat counts at four thresholds.

For a private replay, enable `COMMAND_QUERY_SNAPSHOT=ON` to build the shader emitter and `COMMAND_QUERY_VULKAN_REPLAY=ON` for the host. Generate the SPIR-V on the build machine. The target only needs the replay executable, lowered shader and trusted pointer-free capture. Select exactly one physical GPU using a process-local ICD selection and keep its hardware test lock for the run.

```sh
./replay-query > replay.comp
glslangValidator -V --target-env vulkan1.2 replay.comp -o native.spv
./translate native.spv replay.spv
spirv-val --target-env vulkan1.2 replay.spv
./vulkan-queries scene.cqr replay.spv hits.bin
./vulkan-queries --verify scene.cqr hits.bin
```
