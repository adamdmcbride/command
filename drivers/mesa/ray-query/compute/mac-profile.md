# M5 Max path tracing, GPU profile and ray replay

16 December 2026 · [Prior full-stack test](mac-vulkan.md) · [Local evidence](../../../../work/ray-query-1216/mac90/) · [Rebuilt binary hashes](../../../../work/ray-query-1216/mac90/rebuild.sha256)

## Decision

Keep the traversal change opt-in. Apple won both direct comparisons, and the new compute code did not show a repeatable gain over the original compute code. An edge near the health pickup remains visibly different in the FLIP map. The test used identical settings. Equal visual quality remains unproven.

## Measured game throughput

The same unmodified ARM64 Quake II RTX 1.8.1 client played the 631-frame `q2demo1` timedemo on Apple M5 Max. The game integrated paths in every run. Both routes used the private Vulkan loader, `VK_LAYER_COMMAND_compute`, Command's Mesa KosmicKrisp ICD and Metal. One passed inline queries to Apple's Metal ray tracing API. The other lowered them to Command GPU compute. The Apple and candidate runs used the same layer binary with SHA-256 starting `44c96d7d`. The original compute comparison used `b50f5908`. The timing order was Apple, original, candidate, candidate, original, Apple.

| Route | First FPS | Second FPS | Median FPS | ms at median FPS |
| --- | ---: | ---: | ---: | ---: |
| Apple hardware ray queries | 167.95 | 182.32 | 175.14 | 5.71 |
| Original Command compute | 111.01 | 127.19 | 119.10 | 8.40 |
| Candidate Command compute | 116.61 | 121.63 | 119.12 | 8.39 |

Apple delivered 1.47× the candidate's median FPS. The candidate gained 5.05% in one comparison with the original and lost 4.38% in the reverse order. The median difference of 0.02 FPS is much smaller than the variation between runs. The earlier four-run [pr93 series](../../../../work/ray-query-1216/mac90/timings93.tsv) had a +6.37% median difference, 114.88 versus 108.00 FPS. The reversal here is why the candidate stays experimental. All tests used exclusive GPU scheduling, with [background jobs during pr93](../../../../work/ray-query-1216/mac90/m5/log/concurrent.txt) and [load samples during pr94](../../../../work/ray-query-1216/mac90/m5/log/load94.txt). The coordinator does not isolate the CPU, memory bandwidth or thermal state. Keep these figures separate from the earlier benchmark.

[Verified pr94 timing and image runs](../../../../work/ray-query-1216/mac90/timings94.tsv) · [Raw launch log](../../../../work/ray-query-1216/mac90/m5/log/pr94.log) · [Driver, loader and executable hashes](../../../../work/ray-query-1216/mac90/m5/log/runtime-pr94.sha256) · [Game files](../../../../work/ray-query-1216/mac90/m5/log/verified-pr94)

The renderer used 960×540 internal resolution with a 1280×720 SDR output, one indirect bounce, caustics enabled, VSync and dynamic resolution disabled, and the built-in always-visible item label on both paths. No executable, application-name, map or shader-specific workaround was added. The [existing optional statistics setting](mac-vulkan.md#compatibility-and-scope) remains necessary on both paths. The benchmark checked 1,262 top-level builds and 3,155 query dispatches per run. No screenshots, proof counters or profiling timestamps were enabled for the six timed runs.

## Full-frame FLIP

The two paths each captured seven PNGs twice, in Apple, Command, Command, Apple order. The [FLIP tool](flip_score.cpp) used the full 1280×720 images at 67.02 pixels per degree. Mixed scores average the two corresponding cross-path pairs. Within-path repeats quantify variation without subtracting it from any score.

| Wait | Cross-path mean FLIP | Apple repeat | Candidate repeat |
| ---: | ---: | ---: | ---: |
| 60 | 0.002474 | 0.001039 | 0.000893 |
| 120 | 0.007840 | 0.004850 | 0.010199 |
| 210 | 0.039449 | 0.037844 | 0.041062 |
| 300 | 0.005273 | 0.004148 | 0.001634 |
| 400 | 0.003585 | 0.002886 | 0.003146 |
| 500 | 0.003406 | 0.001941 | 0.001675 |
| 600 | 0.011784 | 0.012670 | 0.009788 |

Across 14 pairs the mean was **0.010545**. Seven Apple repeats averaged 0.009340 and seven candidate repeats 0.009771. Wait 210 contributes a large fraction of the error on all three comparisons. The worst mixed p99 was 0.57157 at that wait.

Two locations deserve separate attention. At wait 60 the pickup edge at (78, 403) scored 0.70356 and 0.70354 between paths, and 0.00062 and 0.00041 within paths. At wait 400 a second pickup edge at (891, 317) scored 0.53301 and 0.53308, versus 0.00074 and 0.00285 within paths. The latter also occurs in the [original build](../../../../work/ray-query-1216/mac90/paired/check400-original.tsv) and [earlier candidate captures](../../../../work/ray-query-1216/mac90/paired/check400-previous.tsv). These are selected high-error pixels. They do not represent average scene error. The repeated edge pattern is useful for diagnosis, and does not justify identifying objects or changing shaders in the driver.

[All scores](../../../../work/ray-query-1216/mac90/paired/flip.tsv) · [Repeated peaks](../../../../work/ray-query-1216/mac90/paired/peaks.tsv) · [Apple at 60](../../../../work/ray-query-1216/mac90/m5/log/asbranch5/quake2rtx/baseq2/screenshots/quake000.png) · [Command at 60](../../../../work/ray-query-1216/mac90/m5/log/csbranch5/quake2rtx/baseq2/screenshots/quake000.png) · [FLIP at 60](../../../../work/ray-query-1216/mac90/paired/mixed1/0-flip.png) · [Command at 400](../../../../work/ray-query-1216/mac90/m5/log/csbranch5/quake2rtx/baseq2/screenshots/quake004.png) · [FLIP at 400](../../../../work/ray-query-1216/mac90/paired/mixed1/4-flip.png)

## Where the GPU time goes

[Apple profile](../../../../work/ray-query-1216/mac90/m5/log/atprof1/layer.log) · [Compute profile](../../../../work/ray-query-1216/mac90/m5/log/ctprof1/layer.log) · [Candidate profile](../../../../work/ray-query-1216/mac90/m5/log/ctbranchprof/layer.log) · [Builder alone](../../../../work/ray-query-1216/mac90/m5/log/cttailprof/layer.log)

The values are mean milliseconds per instrumented command group, including the application's shader work. IDs follow the client's pipeline creation and dispatch sequence. The two left columns are the paired pr92 passes. The two right columns are a later pr93 comparison under load.

| Scope | Apple | Original compute | Builder alone | Builder + select |
| --- | ---: | ---: | ---: | ---: |
| Bottom-level builds | 0.764 | 0.284 | 0.297 | 0.298 |
| Top-level builds | 0.264 | 0.050 | 0.041 | 0.041 |
| Primary 0 | 0.520 | 1.097 | 1.177 | 1.141 |
| Reflection/refraction 1 | 0.112 | 0.154 | 0.159 | 0.147 |
| Reflection/refraction 2 | 0.101 | 0.097 | 0.100 | 0.097 |
| Direct light 4 | 0.542 | 1.189 | 1.279 | 1.172 |
| Indirect light 5 | 0.859 | 3.445 | 3.722 | 3.387 |

The first indirect-lighting dispatch is the largest measured cost difference at 2.587 ms. Compute spent less time constructing the acceleration structures. Each profile returned 4,505 intervals with zero missing entries, zero overflow and 479 warm-up intervals excluded. There were 575 samples per query dispatch and top-level build group, and 576 bottom-level groups. Timestamp boundaries can change GPU scheduling. Summing these rows would not give ordinary frame time.

[Profiler](profile.h) now measures both paths. The [first allocation](../../../../work/ray-query-1216/mac90/m5/log/ct0/out) requested 32,768 timestamps in a heap limited to 4,096. The profiler uses eight smaller pools. The [next attempt](../../../../work/ray-query-1216/mac90/m5/log/ctpr1/layer.log) returned all-zero durations. Splitting the resets separates the writes on this Metal backend. The [verifier](check_mac_vulkan.cpp) rejects [zero intervals](../../../../work/ray-query-1216/mac90/negative-check.txt) and [incomplete job lists](../../../../work/ray-query-1216/mac90/truncated-check.txt) when given the intended order.

## What changed

* The [device builder](../command_bvh.cpp) can finish the upper levels of a tree in a single 64-lane workgroup. The [shader](../command_bvh_shader.cpp) shares bounds and visibility masks by unique heap index, with one barrier between levels. A marker in the generated header selects the matching host dispatch sequence.
* The [walker](walker.cpp) can choose between descending and resuming a deferred subtree using selects. A high sentinel bit keeps the shift defined even for an empty stack. Both changes are opt-in with `COMMAND_QUERY_SELECT` during header generation. The triangle test, ray interval, sample count and shaders supplied by the game are unchanged.
* A changed order of slab endpoint calculations and a separate projection-hoisting experiment showed no convincing improvement. Neither is enabled. See [exploratory runs](../../../../work/ray-query-1216/mac90/timings92.tsv) and [interleaved runs](../../../../work/ray-query-1216/mac90/timings93.tsv).
* Both [enabled](../../../../work/ray-query-1216/mac90/final-ON.txt) and [default](../../../../work/ray-query-1216/mac90/final-OFF.txt) configurations passed 151 of 151 local tests each. The six generated shader headers in each build matched the tested candidate and the prior mac89 default respectively, byte for byte. These are local regression tests. The Linux build warned that its Vulkan headers lack EXT invocation reorder feature copying. That feature was outside these checks. No new hardware CTS result is claimed.

## Tracing the edge discrepancy

A separate [compute capture](../../../../work/ray-query-1216/mac90/m5/log/cssnap60/layer.log) recorded 3,351,129 queries in 23 structures at present 60. It used the original compute path with proof instrumentation. A [standalone Metal diagnostic](metal_reference.cpp) rebuilt the instanced opaque triangles from their positions and forward transforms. It replayed 2,611,362 rays on the M5 Max. The other 739,767 targeted an empty scene and were counted as misses without a GPU dispatch. The comparison uses the same input rays on both paths. It cannot reproduce all prior frames, shader decisions or denoiser history in a live Apple run.

* [Metal replay](../../../../work/ray-query-1216/mac90/m5/log/apple.txt) matched every nearest-hit visibility and primitive ID. Among 1,044,504 terminating rays, 69 were blocked only in Command, all at the lower bound of zero. For this visibility test any blocker is sufficient. Two different blocker IDs on the same blocked ray do not count as a visibility difference.
* [M5 boundary results](../../../../work/ray-query-1216/mac90/region-m5.txt) show 169 terminating rays committed at zero by Command. Apple returned a positive distance on the same primitive for 30, hit a different primitive for 70 and missed 69. No Apple distance was exactly zero. The [M3 replay](../../../../work/ray-query-1216/mac90/region-m3.txt) also had 69 misses. The initial M3 trial with the wrong face convention was discarded. The diagnostic now follows KosmicKrisp's winding conversion.
* The [independent double-precision calculation](../../../../work/ray-query-1216/mac90/oracle.txt) agreed with all Command hit/miss decisions. It selected a different nearest primitive once at [equal reported float depth](../../../../work/ray-query-1216/mac90/tie.txt). [Replaying with the lower bound excluded](../../../../work/ray-query-1216/mac90/exclusive.txt) removed the 69 visibility differences versus Metal and introduced 30 in the opposite direction. The [Vulkan specification](https://docs.vulkan.org/spec/latest/chapters/raytraversal.html) describes numerical sensitivity near the emitting surface. There is no basis here for changing every game's minimum ray distance.
* [Projection](project_rays.cpp) found 522,240 distinct camera rays on the 960×544 padded dispatch lattice with a worst residual of 0.000165 pixel. In a 21×21 region near the error, all 441 rays agreed on visibility and surface IDs. Distances differed for 173 by at most 0.0000611 scene units and barycentric coordinates for 53 by at most 0.000000120. No origin of a differing terminating ray projected there. Projecting a secondary ray's origin cannot identify its source pixel. This leaves indirect paths, earlier frames and reconstruction unresolved.

## Reproduction

Use the [existing loader, driver and client instructions](mac-vulkan.md). Keep the private ICD, the per-process statistics workaround and the exclusive M5 turn. Generate headers in separate Linux build directories. Choose `-DCOMMAND_QUERY_SELECT=ON` for the candidate. For the diagnostic capture use a separate `-DCOMMAND_QUERY_SNAPSHOT=ON` build. Include `proof.abi` with all prepared headers. The host checks both proof hashes and the requested buffer layout. The [mismatched layout test](../../../../work/ray-query-1216/mac90/wrong-abi.txt) failed as expected.

On macOS set `PREPARED` to the appropriate generated directory. Leave `COMMAND_QUERY_SELECT` off on the consuming build and pair the snapshot flag with its prepared shaders. Set `METAL_CPP` to the metal-cpp include root. Keep all diagnostics off in timing and image runs.

* To profile, set `COMMAND_QUERY_OBSERVE=1`, `COMMAND_QUERY_PROFILE=1` and `COMMAND_QUERY_SPLIT_TIMESTAMPS=1` on both paths. Use primary command buffers submitted once. See [pr92](../../../../work/ray-query-1216/mac90/pr92.command).
* To capture the original compute rays, enable `COMMAND_QUERY_PROOF=1`, `COMMAND_CAPTURE_FRAME=60` and a fresh `COMMAND_CAPTURE_PATH` with the snapshot build. See [pr91](../../../../work/ray-query-1216/mac90/pr91.command). The earlier zero-timestamp failure involved separate processes.
* The [pr93](../../../../work/ray-query-1216/mac90/pr93.command) and [pr94](../../../../work/ray-query-1216/mac90/pr94.command) records use unique profiles per launch. Preserve the originals. From the evidence directory, the following commands check the last series and analyze existing data. Run the Metal replay on the reserved device using a fresh output file.

```sh
prof3/check-mac-vulkan m5/log --series pr94 atbranch5 ctbase5 ctbranch5 ctbranch6 ctbase6 atbranch6 asbranch5 csbranch5 csbranch6 asbranch6
scene=m5/log/cssnap60/scene.cqr
prof3/project-rays "$scene" m5/log/apple.bin 0 960 544 48 292 68 312
./oracle90 "$scene"
./oracle90 "$scene" m5/log/apple.bin
# On the M5 during a reserved GPU turn
./metal-reference "$scene" fresh-hits.bin
```

To reproduce the first pair of scores and the repeat control for a given PNG, substitute the corresponding filename in the following commands.

```sh
img=quake2rtx/baseq2/screenshots/quake000.png
../mac89/layer/flip-score 1280 720 --png --maps first m5/log/{asbranch5,csbranch5}/"$img"
../mac89/layer/flip-score 1280 720 --repeat-png m5/log/{asbranch5,csbranch5,asbranch6,csbranch6}/"$img"
```

The [snapshot oracle](query_oracle.cpp) was compiled locally as `oracle90`. The [exclusive lower-bound experiment](../../../../work/ray-query-1216/mac90/exclusive.cpp) is a private diagnostic. The Pi and Family-PC were outside this run.
