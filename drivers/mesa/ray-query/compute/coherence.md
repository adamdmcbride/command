# Faster traversal and grazing-ray accuracy

16 December 2026 · Family-PC · GeForce GTX 1070 Ti (10de:1b82) · NVIDIA 582.78

**Command won 11 of 12 paired Quake II RTX runs.** The larger improvement was at 960×540 internal. The game produced 1280×720 output at both settings. Both paths used one full indirect bounce, caustics, no dynamic resolution and no VSync. No game executable, shader pack, scene data or resolution setting was changed to gain speed.

| Internal resolution | Command median | NVIDIA median | FPS lead | Previous lead | Pairs won | Time per frame from median FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 640×360 | 78.21 | 74.36 | +5.17% | +2.90% | 5/6 | 12.79 vs 13.45 ms |
| 960×540 | 40.30 | 36.43 | +10.62% | +5.05% | 6/6 | 24.82 vs 27.45 ms |

The [previous build](traversal.md) had medians of 76.15 and 38.33 FPS. Test sessions differ in clocks and temperature. Within this session, the arithmetic means were 77.95 vs 74.46 FPS and 40.04 vs 36.44 FPS. The slowest Command run at 640×360 lost by 1.06 FPS. All results are included below.

## Timing method

The [launcher](bench.cpp) ran the complete 631-frame `q2demo1` in Quake II RTX 1.8.1. It alternated NVIDIA-first, Command-first and NVIDIA-first pairs, then reversed each pair. The two larger series ran between the smaller ones. The headline ratio divides the medians of six reported FPS values per path at each size. Profiling, proof counters, concurrent clients and mid-demo screenshots were excluded. A single 42.72 FPS development sample at 960×540 is excluded too.

| Internal | Series | Command FPS | NVIDIA FPS | Command median | NVIDIA median |
| --- | --- | --- | --- | ---: | ---: |
| 640×360 | First | 82.47, 78.37, 75.18 | 74.89, 74.98, 74.56 | 78.37 | 74.89 |
| 640×360 | Reverse | 73.08, 78.05, 80.55 | 74.14, 74.04, 74.17 | 78.05 | 74.14 |
| 960×540 | First | 40.02, 41.40, 40.29 | 36.58, 36.40, 36.45 | 40.29 | 36.45 |
| 960×540 | Reverse | 37.63, 40.61, 40.30 | 36.45, 36.36, 36.40 | 40.30 | 36.40 |

The audit matched 89 saved settings per pair after excluding the random name and the ray API. Both paths used the same generic workgroup protections (`--fold`) due to the earlier [device losses](quality.md). The control executed 3,155 NVIDIA ray pipeline launches and zero translated dispatches. Command built 1,262 top-level structures and executed 3,155 translated query dispatches with zero vendor ray pipeline launches.

The Windows [explicit Vulkan layer](README.md) compiles the shared Mesa acceleration builder and implements the inline query path on ordinary GPU shaders. NVIDIA's Windows driver still executes the compute work. The game generates and shades paths and performs denoising. These are complete renderer comparisons for this replay. Neither an independent Windows ICD nor a general advantage in other games has been demonstrated.

## What changed

* [Traversal](walker.cpp) reconstructs a deferred internal sibling from the heap index. Only a leaf's immediate sibling needs an explicit link load. A miss and a descent use the same loop update. The zero-mask guard keeps the shift count defined.
* [Ordered builds](spatial.cpp) finish up to eight tree levels in one workgroup, with a barrier before and after reusing each row of shared bounds. The [schedule](order_steps.h) also serves V3DV and Lavapipe.
* The [ordinary](../command_bvh_shader.cpp) and ordered builders expand stored traversal bounds by one float epsilon times the larger of the endpoint magnitude and one. Temporary bounds and the root stay tight. This avoids accumulating the allowance up the tree. Triangle vertices, triangle tests and procedural leaf bounds are unchanged.

The selected pr45 profile averaged 1.867 ms for primary rays, 1.627 ms for direct lighting and 5.226 ms for the first indirect pass. The latter fell 13.6% from 6.047 ms in pr36. Its 95th percentile went from 7.857 to 6.843 ms. Each profile used 575 GPU timestamp samples per pass at 640×360. The individual experiments are screening results from single profiles.

| Build | Change | First indirect mean (ms) |
| --- | --- | ---: |
| pr40 | Reconstruct internal siblings | 5.353 |
| pr41 | Retain leaf sibling in a register, dropped | 5.415 |
| pr42 | pr40 with shared final refit | 5.382 |
| pr43 | pr42 with common loop update | 5.226 |
| pr44 | pr42 with conservative bounds | 5.621 |
| pr45 | pr43 with conservative bounds, selected | 5.226 |
| pr46 | Alternate sheared triangle intersection, dropped | 5.832 |

## Quake II image checks

Three separate captures per resolution used the same quality settings as timing. [measure](measure.cpp) computes the maximum absolute 8-bit RGB channel difference at each pixel, mean absolute error over all channels, and full-frame luma SSIM with 11×11 Gaussian windows. These are matched settings and closely agreeing samples. They do not establish identical pixels or motion.

| Internal | Sample wait | Within one | Mean error | 99th percentile | Peak | Pixels over 16 | SSIM |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 640×360 | 120 | 97.71% | 0.164 | 2 | 174 | 257 | 0.99878 |
| 640×360 | 300 | 98.33% | 0.091 | 2 | 93 | 127 | 0.99900 |
| 640×360 | 500 | 98.66% | 0.124 | 2 | 59 | 30 | 0.99929 |
| 960×540 | 120 | 97.81% | 0.184 | 2 | 148 | 402 | 0.99855 |
| 960×540 | 300 | 98.23% | 0.121 | 2 | 72 | 242 | 0.99859 |
| 960×540 | 500 | 98.40% | 0.130 | 2 | 45 | 28 | 0.99932 |

The light, doorway, shadows and HUD line up in the 960×540 first sample. A small noisy area below center differs. Separate NVIDIA controls from the previous and current session also differed by as much as 243 at (736,643) at this wait. The largest current cross-path difference here was at (734,633). Repeated runs can vary substantially at a pixel. This does not establish that every discrepancy is random.

## Grazing-ray regression

Two of the [eight masked rays](mask_probe.cpp) strike a triangle edge at t=2, with y origin −0.892578125 and y direction −0.0537109375. The reciprocal product can round to 1.99999988 at the box face. A strict interval test then rejects the entire branch before testing its triangle. The revised builder gives these rays a conservative box while preserving the exact distance test.

Before the fix, both fast-build and fast-trace tests on ARM64 Lavapipe recorded zero hits instead of two. Both regular mask controls passed. After the change the two edge tests returned two hits, six misses and the expected primitive, instance and distance. All 119 compute tests passed, including shader validation and tree readback. The [layout verifier](order_check.h) checks every stored child bound against its independently expanded expected value and the exact unexpanded root.

The [Windows edge probe](windows_edge.h) embeds the fixed shader and uses a 512 KiB application buffer for 257 triangles. Both physical 1070 Ti tests on the prior pr43 DLL returned zero commits and exited 1. The selected pr45 DLL committed both expected hits in both modes, passed the tree and mask checks and exited 0. Each trial had eight rays, two acceleration builds, one translated dispatch and no vendor launches. The pre-fix probe uses pr43's tight-bound verifier to avoid judging the old layout by the new rule. The unambiguous before/after signal is the GPU commit counter. This establishes an intersection fix independent of either game. It cannot assign an individual changed game pixel to that fix.

## Original Quake

The player follows The Necropolis in Overdrive v1.1.11 at 1024×576, full scale, one indirect bounce and caustics. This renderer is related to Quake II RTX. Its NVIDIA-only path on this card lacked supplemental fog queries in [the earlier investigation](quality.md). The control therefore combines 2,225 NVIDIA ray launches and 1,424 Command auxiliary dispatches. All-Command executes 2,759 translated query dispatches with zero vendor ray launches. Both recorded 890 top-level builds. The mixed control does extra work. **No equal-feature NVIDIA-only Quake speed comparison is available.**

The [extended diagnostic](bench.cpp) starts both clients together with separate homes, checks 527 matching saved settings including the generated player name and samples 445 frames of the same pinned replay at five points. The launch interval was 24.8 μs in the first pair. Matching names help control initial randomness. They do not prove that both games enter each frame with identical effects. The mixed client completed while the other client was still preparing pipelines. Exposure readbacks differed at 0.00101 vs 0.00099.

| Replay wait | Within one | Mean error | 99th percentile | Peak | Pixels over 16 | SSIM |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 40 | 98.16% | 0.120 | 2 | 14 | 0 | 0.99908 |
| 130 | 98.94% | 0.106 | 2 | 17 | 1 | 0.99919 |
| 240 | 99.98% | 0.005 | 1 | 17 | 3 | 0.99995 |
| 360 | 98.74% | 0.091 | 2 | 20 | 97 | 0.99937 |
| 440 | 98.45% | 0.145 | 2 | 132 | 798 | 0.99751 |

The final pair shows displaced particles while the surrounding stonework, fog and HUD line up. The 146 pixels with an absolute difference above 64 had their greatest channel difference in red, all inside x=391–587 and y=347–391. The previous two-sample test missed this event. No particles, effects or image regions were disabled or removed from the scores.

In a separate synchronized repeat, two copies of Command matched all 528 settings including the ray API. The maxima in chronological order were 1, 1, 33, 12 and 4 levels. At wait 440 the two clients agreed within one level at 99.9983% of pixels. This repeat shows some variability, but did not reproduce the earlier large discrepancy. Its random stream is separate from the mixed pair.

### Replaying with the same timestep

A second normal-clock run after the initial pipeline compilations exposed a larger difference. Only 13.90% and 64.54% of pixels were within one level at waits 360 and 440. Luma SSIM fell to 0.97236 and 0.97288. The first three samples still agreed within one level on at least 98.16% of pixels. Inspection shows different light on the right wall at 360 and moving particles at 440. At 384 presents the layer had recorded 1,419 bottom-level builds in Command and 1,431 in the mixed client, with the same 752 top-level builds. Matching settings, launch time and frame number alone do not guarantee identical inputs.

The two `--quake-sequence-fixed --fold --aux` trials bracketed the second normal run. Both use the game's built-in 25 ms client step and check its readback at every screenshot on both clients. These tests stabilize the simulation for diagnostics. They do not change the driver or the game during ordinary use. No effects were turned off. Every fixed-step sample was within two channel levels at the 99th percentile. Neither fixed-step run reproduced the large late divergence. Peak errors near the light at wait 360 still reached 24 and 20. Seeds can change between pairs, so this evidence does not isolate timing as the only cause.

| Wait | Normal repeat within one | Fixed A within one | Fixed B within one | Fixed A / B peak | Fixed A / B SSIM |
| --- | ---: | ---: | ---: | ---: | ---: |
| 40 | 98.17% | 98.17% | 98.17% | 14 / 14 | 0.99908 / 0.99908 |
| 130 | 99.00% | 98.95% | 98.82% | 17 / 17 | 0.99924 / 0.99920 |
| 240 | 99.98% | 99.99% | 99.99% | 11 / 11 | 0.99997 / 0.99997 |
| 360 | 13.90% | 98.86% | 98.80% | 24 / 20 | 0.99936 / 0.99936 |
| 440 | 64.54% | 99.35% | 99.34% | 19 / 21 | 0.99932 / 0.99933 |

The second normal-clock **Command versus Command** repeat also diverged. At wait 130, the [first client](../../../../work/ray-query-1216/coherence/same2/runs/250961484-27816/od-compute-image-clean-repeat/baseq2/screenshots/quake001.png) showed a transient light behind the bars. In the [other client](../../../../work/ray-query-1216/coherence/same2/runs/250961484-27816/od-compute-image-clean/baseq2/screenshots/quake001.png) the light was absent and the particle positions differed. Just 34.00% of pixels agreed within one, with SSIM 0.87460. At wait 240 they matched within one on 99.99% of pixels. The last sample matched within one on 92.29%. Both clients used the same API, DLL, 528 settings, number of builds and reported exposure transition. A backend switch is unnecessary for large transient differences to occur.

Finally, two fixed-step Command clients agreed within one level on at least 99.5892% of pixels in all five samples. Their peak differences were 1, 14, 1, 1 and 23. Keep both normal and fixed-step tests. The latter is the better controlled comparison. Actual transient lighting during normal playback remains unresolved. A useful next test would compare per-frame geometry and light inputs at the first divergent effect before changing traversal again.

All 57 Windows game launches exited successfully, with 43 in Quake II RTX and 14 in original Quake. The audit covers device selection, required paths, replay completion, matching saved settings for paired cases and process status. Image quality is evaluated separately. No driver exception, display reset or unexpected restart appeared in the checked Windows events from 16:21 through 16:50:54 local time. No test processes, scheduled tasks or PC turn directories remained. This does not establish long-session stability.

## Reproduction and evidence

Use the [per-process commands](README.md) on Family-PC. Keep the PC turn locks and `--fold`. The Windows control is the native ray pipeline with the same workgroup protections. The opt-in layer handles the tested subset of Vulkan queries. The game, renderer binaries and system default driver were left intact.

The private evidence lives in `work/ray-query-1216/coherence/` under Command OS. From that directory, run `shasum -a 256 -c SHA256SUMS`. Tests used the exact same Command DLL in pr45, pr47q, pr48q and pr50q, SHA-256 `69319be7ea4bb3cbbc7b48defa68694e697a3a16552b2740eaf34e0d493e47bf`.

| Evidence | Contents |
| --- | --- |
| `early.tgz`, `windows.tgz` | Development profiles, Quake II RTX timings, settings, images and driver logs |
| `full-audit.log`, `quake-audit.log` | Post-run checks using the paired launcher |
| `od-complete.tgz` | Extended Overdrive tests with first launch, repeat, fixed step and warm normal playback |
| `edge-windows.tgz`, `edge-audit.log` | Physical GPU regression with both expected failures retained |
| `compute-tests.tgz`, `repeat-tests.tgz`, `edge-builds.tgz` | ARM64 CPU tests, initial grazing failures and final launcher and probe builds |
| `pi-receipts.tgz`, `pi3-receipts.tgz` | ARM64 clean builds, offline V3D compiler and command recording, Lavapipe CPU execution |
| `*-scores.txt`, `*-region.log` | Full-frame scores, peak channel and bounding rectangle of large differences |
| `prNN*.tgz`, `selected-source.tgz` | Versioned packages, corresponding sources and the final experiment source |
| `verified-launches.log`, `final-state.log` | Process exits, PC turn release and Windows event check |

The [Pi 5 queue](../ordered-queue.md) has the verified ARM64 package. All 37 tests passed in each of three offline builds. The final two produced identical payload hashes. The 257-triangle fast-build case now records 6 ordering dispatches instead of 13, and the 2,049-triangle fast-trace case records 55 instead of 62. The V3D shim submitted no work. The CPU query and pipeline screenshots matched byte for byte with the new build. No physical Pi test, deployment or connection was made. Wait for explicit handback.
