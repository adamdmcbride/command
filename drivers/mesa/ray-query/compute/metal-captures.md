# M5 replay of Quake II RTX rays

16 December 2026 · [Private evidence](../../../../work/ray-query-1216/metal85/) · [Earlier GTX results](lighting.md)

## What ran

The ARM64 Linux guest ran an unmodified Quake II RTX client on a private CPU Vulkan driver with the Command compute layer. The physical Apple M5 Max ran the same translated Command traversal code on the captured queries and geometry. It also ran the full E10 reference path tracer and both levels of its builder through Metal 3 with precise functions. The GPU replay omits Quake's material shading, temporal reconstruction, denoising, presentation and game loop. The M5 measurements below cannot be converted to Quake FPS.

The [snapshot](query_snapshot.h) stores ray parameters, visible instance and triangle data, hierarchy links, results and a marker for queries returning control to the application. It substitutes local indices for GPU addresses and omits build scratch. Replays bind fresh allocations. The [test shader](replay_query.cpp) uses Vulkan ray query instructions and goes through the normal [lowering pass](lower.cpp). The [Metal host](metal_queries.cpp) dispatches that shader with the same input stream on each build. No game, map, frame number, shader hash or camera coordinate enters the traversal decision.

The demo was q2demo1, one indirect bounce, caustics on and dynamic resolution off. The VM used a 25% lead-in and switched to 75% scale on a 1280×720 display three waits before the target. The 300 and 500 runs resized the output from 320×240, while 120 used 1280×720 throughout. The capture counter counts presentations with query activity. The labels correspond to the demo waits. Their coordinates and accumulated history are not synchronized to the earlier GTX recording. Dispatch padding and several kinds of rays per sample explain why the counts exceed 518,400.

## Two corrections

* The [walker](walker.cpp) used to calculate a small positive or negative distance when an oblique ray began on a triangle in an axis-aligned plane. After projection and the edge tests, when a transverse coordinate of all three translated vertices is exactly zero, the intersection is at zero. This keeps the caller's minimum distance test intact. A positive minimum still rejects the contact. No epsilon or visibility override was added. The [Vulkan traversal specification](https://docs.vulkan.org/spec/latest/chapters/raytraversal.html) discusses self-intersections at the origin. A more exact result there does not guarantee a match with a particular vendor's rounding.
* Applying a rounded inverse translation to large world coordinates lost enough precision to switch sides of a shared edge. The observed [frame 300 ray](../../../../work/ray-query-1216/metal85/near.log) fell between primitives 10 and 45 on a rotated instance. The new code subtracts the forward translation before applying the inverse linear part when the largest inverse translation exceeds 64 times the maximum absolute coordinate in the object bounds. The six-bit threshold is an engineering choice. Both traversal and object-ray getters use the same rule. An experiment applying the subtraction everywhere fixed the edge but increased disagreements with the archived NVIDIA diagnostic from one to two IDs. The conditional implementation retained the earlier diagnostic results, including its one different ID.

The old walker failed both new cases under fast-build and fast-trace ordering. It passed the existing mask controls in both modes. [The updated local suite](../../../../work/ray-query-1216/metal85/checks/testverify.log) passed 151/151, including the origin test with zero and positive lower bounds and the translated instance getter test. [Negative controls](../../../../work/ray-query-1216/metal85/checks/pre/) retain the old failures. These tests are separate from the previous 235 selected Khronos cases on Windows. Those cases have not run on this revision.

## Independent check

The [C++ verifier](query_oracle.cpp) transforms reachable triangle vertices to world space in double precision and builds a new median-split tree. It uses a double-precision Möller–Trumbore intersection, ignoring the recorded traversal bounds, inverse matrices and ordering. This checks a snapshot of the geometry that reached the driver. It cannot detect triangles omitted before the capture. For terminating queries any valid blocker suffices, so the gate checks visibility. It also checks instance, geometry and primitive for closest hits. The log's other_id count on terminating queries includes legitimate alternative blockers. The verifier checks finite in-range hits and reports distance and barycentric differences separately. Numerical identity with double precision is not expected.

Rays requiring a material callback are excluded from independent acceptance. The replay checks whether such a callback was required. It does not substitute a synthetic opacity decision. The early 480×270 capture added four origin disagreements and provided a separate small reproduction. Its 493,482 rays are outside the main counts.

| Quake II RTX capture | Queries checked | Terminate on first hit | Material exclusions | Previous errors | Updated errors |
| --- | ---: | ---: | ---: | ---: | ---: |
| [Wait 120](../../../../work/ray-query-1216/metal85/wait120/checked.log), held back | 3,364,669 | 1,045,502 | 26 | [5](../../../../work/ray-query-1216/metal85/wait120/old.log) | 0 |
| [Wait 300](../../../../work/ray-query-1216/metal85/wait300/checked.log) | 3,382,984 | 1,058,392 | 552 | [11](../../../../work/ray-query-1216/metal85/wait300/old.log) | 0 |
| [Wait 500](../../../../work/ray-query-1216/metal85/wait500/checked.log) | 3,357,504 | 1,044,480 | 0 | [18](../../../../work/ray-query-1216/metal85/wait500/old.log) | 0 |
| **Total** | **10,105,157** | **3,148,374** | **578** | **34** | **0** |

The previous build had 31 visibility errors and 3 different closest hits. At wait 120 one ray returned instance 22 at distance 41.58 instead of instance 34 at 218.51. The other disagreement was between adjacent primitives of instance 22. The old and new shaders ran on identical records for each row. Waits 300 and 500 used the old layer for capture. Wait 120 was collected with the new layer after selecting the implementation and was used only for a correctness check. These records compare per-query traversal on fixed input, not the downstream light paths each build would generate separately. The [second small live capture](../../../../work/ray-query-1216/metal85/updated/checked.log) with the updated layer also passed. No unrelated callback was counted as a match.

## Performance

[Timing rows](../../../../work/ray-query-1216/metal85/timings.tsv) · [Original logs, hashes and wide images](../../../../work/ray-query-1216/metal85/m5/final/) · [Receipt checker](check_metal.cpp)

| Apple M5 Max workload | Before, ms | Updated, ms | Time saved | Throughput gain |
| --- | ---: | ---: | ---: | ---: |
| Quake wait 300, 3,383,536 queries | 5.5730 | 5.2303 | 6.15% | 6.55% |
| Quake wait 500, 3,357,504 queries | 5.5488 | 5.1753 | 6.73% | 7.22% |
| E10 at 960×540, 256 samples per pixel | 956.90 | 878.98 | 8.14% | 8.86% |

One exclusive GPU turn ran A B B A B A A B. A is rev85 with the earlier traversal, B is rev88. Each row improved in all four adjacent pairs. Each query run uses the median of 31 GPU command-buffer timestamps after three warmups. E10 sums four 64-sample command buffers after one warmup. Table entries are medians of the four runs per revision. They exclude upload, compilation, build, CPU waits and readback. Same-build results had matching SHA-256 hashes across repeats. The diagnostic query output writes 32 bytes per ray and preserves the order observed on the CPU. It does not model the occupancy or memory access pattern of a complete game shader.

Two changes helped. The walker now searches the pending branch mask only when a box misses both children. Explicit fused operations preserve product rounding while avoiding the non-optimized precision helper calls emitted in the tested Metal translation. An extra stored sibling link was slower and was dropped. Pure arithmetic and branch experiments matched the old ray records. Against the implementation with only the origin correction, the combined optimization preserved the E10 image exactly. The subsequent conditional translation correction also preserved E10. The final working tree reproduced all three timed Metal sources byte for byte. An early exploratory series completed all measurements but used a relative release path after changing directories. The M5 coordinator cleared the exited owner. The final series used an absolute release path and completed normally.

On [E10 at 320×240 and 2,048 samples](../../../../work/ray-query-1216/metal85/final-pilot.tsv), mean HDR-FLIP against the same archived high-sample reference moved from 0.01958802 to 0.01958818. At [960×540](../../../../work/ray-query-1216/metal85/final-delta.tsv) the mean HDR-FLIP directly between old and updated output was 0.00000482, with maximum 0.02703. The tiny mean change does not establish exact parity.

## Image evidence and handoff

The [VM image](../../../../work/ray-query-1216/metal85/v300/quake2rtx/baseq2/screenshots/quake001.png) was severely washed out. An [independent stock Lavapipe query run](../../../../work/ray-query-1216/metal85/ref300/quake2rtx/baseq2/screenshots/quake001.png) showed the same problem. Earlier short-settle screenshots after resizing were virtually flat, with identical PNGs and zero FLIP. Reject those scores. Longer settling and separate diagnostic changes to bloom, denoising, tone mapping and blending failed to restore a valid control. No such changes were made to the driver or used as a quality fix.

The two earlier GTX display differences at (96, 300) and (437, 15) still need the original presentation path. Once the PC is available for this task, coordinate the four locks, run the new tests and selected CTS cases on a private build, then compare repeated native query and Command query captures before comparing with the NVIDIA pipeline. Keep the frame history, camera, resolution and settings identical. Measure timedemos separately with instrumentation off. Original Quake through Overdrive has its own camera gate. The physical Pi remains offline until explicit handback.

## Reproduction

Build the normal layer in its existing CPU test tree. For a separate local diagnostic build set CMake option `COMMAND_QUERY_SNAPSHOT=ON` and use freshly generated headers. Enable proof mode and set `COMMAND_CAPTURE_FRAME` to a positive query-bearing presentation and `COMMAND_CAPTURE_PATH` to an unused private filename. This diagnostic assumes single-device, serial presentation and a stable set of trees throughout the selected frame. It waits for idle and allocates 448 MiB for up to 4,194,304 ray records and 128 MiB of tree storage, plus a 16-byte header. Never time this capture or enable it on a constrained device. Keep captures private.

Run `replay-query` to emit the compute shader. Compile it for Vulkan 1.2 with glslangValidator, use `translate` on that SPIR-V, validate the result with spirv-val and translate with SPIRV-Cross using `--msl --msl-version 30000`. The [Metal program](metal_queries.cpp) uses metal-cpp and links Foundation, QuartzCore and Metal. Run `metal-queries sample.cqr query.metal 31 output.bin` inside an M5 timing turn. To recheck the preserved results, use the following commands from the [evidence directory](../../../../work/ray-query-1216/metal85/).

```sh
shasum -a 256 -c SHA256SUMS
./check-metal m5 final rev85 rev88 wait300 wait500
./oracle wait120/sample.cqr m5/rev88/rev88-wait120.bin --check
./oracle wait300/sample.cqr m5/rev88/wait300.test.bin --check
./oracle wait500/sample.cqr m5/rev88/wait500.test.bin --check
```
