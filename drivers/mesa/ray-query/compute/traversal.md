# Path tracing on the GTX 1070 Ti

16 December 2026 · Family-PC · Quake II RTX 1.8.1 and original Quake in Overdrive

**The selected pr36 traversal won 9 of 12 Quake II RTX pairs on this GPU.** Both settings used 1280×720 output with one full indirect bounce and caustics. The sampled images are close, with visible content and effects retained. Pixel-level differences remain. This is a result for one replay, the tested driver and two internal resolutions.

## Heap-indexed traversal (pr36)

At 640×360 internal, Command won 4 of 6 paired runs. Its median was 76.15 FPS versus 74.00 for the NVIDIA pipeline (+2.90%). The corresponding frame times are 13.13 ms and 13.51 ms. Arithmetic means were 74.67 and 73.98 FPS.

At 960×540 internal, Command won 5 of 6 paired runs. Its median was 38.33 FPS versus 36.49 for the NVIDIA pipeline (+5.05%). The corresponding frame times are 26.09 ms and 27.40 ms. Arithmetic means were 37.91 and 36.53 FPS.

| Internal resolution | Order | Command FPS | NVIDIA FPS | Command median | NVIDIA median |
| --- | --- | --- | --- | ---: | ---: |
| 640×360 | First | 76.22, 71.95, 76.09 | 74.03, 73.95, 74.07 | 76.09 | 74.03 |
| 640×360 | Reverse | 76.41, 76.35, 70.98 | 73.98, 73.77, 74.07 | 76.35 | 73.98 |
| 960×540 | First | 38.89, 38.37, 35.27 | 36.53, 36.45, 36.34 | 38.37 | 36.45 |
| 960×540 | Reverse | 38.07, 38.57, 38.29 | 36.73, 36.71, 36.42 | 38.29 | 36.71 |

I retained pr36 for the 960×540 improvement. At 640×360, pr35 was more consistent. The selected build lost two of the six pairs at the smaller size and one of the six at the larger size. All results are included. The runs took place at different times under varying temperatures and clocks, so the data does not isolate the effect of an individual instruction.

The two additional 960×540 samples outside the paired tests were 39.43 FPS for pr36 and 39.25 for pr37, which special-cased identity transforms. Neither single-run number is in a median. The identity shortcut did not show enough evidence of a gain and was dropped.

The original Quake test shows close sampled images after synchronized launch. The NVIDIA pipeline alone lacks the supplementary inline fog queries on this card, so Quake has no equal-feature vendor-only speed result.

## Earlier visibility-mask version (pr32 to pr35)

At 640×360, Command won all nine pairs. The balanced six pairs gave 76.97 FPS for Command versus 74.81 for the NVIDIA pipeline, a 2.88% median lead. All six differences favored Command, by 1.29 to 2.60 FPS. Median frame time went from 13.37 ms to 12.99 ms. This is a 13.24% increase in Command FPS over the earlier session.

At 960×540 the earlier version was effectively tied. The median was 36.81 versus 36.47 FPS (+0.94%), with each renderer winning three of six pairs. Arithmetic means were 36.55 and 36.52. The first series favored NVIDIA, and reversing the order favored Command. There is no consistent lead here. All 12 paired timing runs and both image runs at this size finished the 631-frame replay.

| Internal resolution | Order | Command FPS | NVIDIA FPS | Command median | NVIDIA median |
| --- | --- | --- | --- | ---: | ---: |
| 640×360 | First | 77.39, 76.76, 76.11 | 74.80, 74.75, 74.82 | 76.76 | 74.80 |
| 640×360 | Reverse | 77.00, 76.93, 77.05 | 75.16, 75.15, 74.79 | 77.00 | 75.15 |
| 960×540 | First | 35.63, 35.21, 37.17 | 36.89, 36.30, 36.28 | 35.63 | 36.30 |
| 960×540 | Reverse | 36.45, 37.60, 37.21 | 36.74, 36.64, 36.29 | 37.21 | 36.64 |
| 640×360 | Confirmation | 75.87, 75.63, 76.20 | 74.25, 73.97, 73.91 | 75.87 | 73.97 |

For each version and size, the first series used NVIDIA first in pairs one and three, with Command first in pair two. The reverse series swapped each pair’s order. Both series ran unprofiled under the same exclusive PC turn protocol. Each group lists run numbers in order per backend. Percent differences use the ratio of the pooled median FPS of each backend. The separately labeled confirmation checks the pr35 launcher and DLL. It is excluded from the two balanced sets. The earlier 67.97 FPS Command result at 640×360 is in [the stability report](quality.md).

## What was tested

Family-PC, GeForce GTX 1070 Ti (10de:1b82), driver 582.78, 16 December 2026. The [launcher](bench.cpp) verifies the binaries and replay. The [compute layer](README.md) uses the shared Command Mesa builder and our own traversal for inline ray queries. The game's path tracer generates the rays, computes lighting and denoises. The Windows NVIDIA Vulkan driver supplies GPU compute for both paths. This test compares complete renderer configurations. It does not isolate the vendor's traversal code or imply that Windows is running a Mesa ICD.

The NVIDIA control uses its native ray pipeline, shader binding table and acceleration structures. The same generic `--fold` workgroup and shared-array protections apply to both processes because unprotected tests previously lost the device. The timing cases use neither profiling nor diagnostic ray counters. No scene, title, shader fingerprint or resolution selects driver behavior. Both games and their shaders on disk are unchanged. The paths can have different shader arithmetic and noise.

Quake II RTX 1.8.1 ran all 631 frames of `q2demo1` at 1280×720 output, with VSync and dynamic resolution off, one indirect bounce and caustics on. Timing captures occur after the timedemo. Separate image cases capture waits 120, 300 and 500. All 89 saved settings compared equal after omitting the player name and ray API. Each NVIDIA run had 3,155 native launches and no translations. Command recorded 3,155 query dispatches, 1,262 top-level builds and zero vendor launches per run. The first launch dimensions correspond to half the internal width, the full internal height and two fields. Compute uses 8×8 workgroups with the last row rounded up when needed.

## What changed

The [builder](../command_bvh_shader.cpp) writes two 8-bit visibility masks into the spare words of each 64-byte node in the layer. The mask of a top-level child is the bitwise OR of the instance masks under it. A ray can ignore the entire branch if its cull mask shares no bits. Valid triangle and procedural branches use 255, empty ones zero. The [walker](walker.cpp) reads the two bounding boxes as three aligned vectors and both child links and masks as a fourth. The first variant (pr35) retains an extra check on reaching an instance. In pr36 the parent checks the exact instance mask before visiting or deferring the leaf, so the repeated check is unnecessary. The same query stays active when a deferred leaf is resumed. The walker derives internal offsets from the node's heap index instead of unpacking the child pointer again. The alignment costs eight bytes per internal box plus 24 bytes at the start of each structure. Native Linux Mesa keeps its packed ABI.

The [ordering kernel](spatial.cpp) writes the same bottom-level masks after reordering. The [ordered probes](order_check.h) validate every child mask as well as the parent union of two disjoint masks, a hidden instance, padded entries, triangle identity, bounds and hits. Two [mask tests](mask_probe.cpp) send four rays each from two origins with the only difference within each group being the cull mask. They verify exactly two hits and six misses across both build modes. Both builders skip the redundant initial Morton ordering for fast-trace structures. Only the private native Mesa build also omits the preliminary unsorted refit, as described in the [offline Pi queue](../ordered-queue.md).

| Profile | Primary mean ms | Direct mean ms | First indirect mean ms | Profiled demo FPS |
| --- | ---: | ---: | ---: | ---: |
| pr27, aligned | 2.368 | 1.955 | 6.437 | 70.28 |
| pr28, cached deferred sibling | 2.644 | 2.371 | 7.256 | 64.47 |
| pr29, local surface-area pairing | 2.682 | 2.502 | 6.589 | 66.68 |
| pr30, aligned with visibility masks | 2.080 | 1.668 | 5.859 | 77.06 |
| pr36, heap indexing and one instance mask check | 2.148 | 1.716 | 6.047 | 76.13 |

Each profile used a separate replay and 575 GPU timestamp samples per listed pass. The pr30 first indirect pass was 10.2% shorter than the [earlier pr22 profile](quality.md) at 6.527 ms. The pr36 mean was 7.4% below pr22 and 3.2% above pr30. These were single profiles taken at different points in the session. The cached sibling and local pairing experiments were dropped. In separate unprofiled runs, the aligned version alone (pr31) had a median of 70.00 FPS against 75.06. These development profiles are excluded from the main comparison.

## Quake II RTX image checks

The [image comparator](measure.cpp) works on all decoded RGB pixels at output resolution. “Within one” requires that all three channel differences are at most one 8-bit level. P99 and peak use the largest channel difference per pixel. MAE averages all channels. The over-64 column counts pixels whose largest channel difference exceeds 64.

Single-scale SSIM uses full-range gamma-encoded luma (0.299 R + 0.587 G + 0.114 B), a Gaussian window of 11×11 with sigma 1.5, and all valid window centers. A value of one indicates identical luma. The RGB error counts also pick up color differences that luma can miss.

| Build | Internal size | Wait | Within one | MAE | P99 | Peak | Over 64 of 921,600 | SSIM |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| pr32 | 640×360 | 120 | 98.2524% | 0.149923 | 2 | 71 | 4 | 0.99882 |
| pr32 | 640×360 | 300 | 98.3366% | 0.085170 | 2 | 93 | 3 | 0.99902 |
| pr32 | 640×360 | 500 | 98.6560% | 0.116014 | 2 | 29 | 0 | 0.99934 |
| pr32 | 960×540 | 120 | 97.4339% | 0.147983 | 3 | 239 | 24 | 0.99872 |
| pr32 | 960×540 | 300 | 98.2001% | 0.112530 | 2 | 68 | 4 | 0.99865 |
| pr32 | 960×540 | 500 | 98.3155% | 0.156177 | 2 | 45 | 0 | 0.99920 |
| pr36 | 640×360 | 120 | 97.5214% | 0.156238 | 3 | 140 | 8 | 0.99884 |
| pr36 | 640×360 | 300 | 98.2305% | 0.095764 | 2 | 93 | 3 | 0.99878 |
| pr36 | 640×360 | 500 | 98.6335% | 0.117539 | 2 | 29 | 0 | 0.99933 |
| pr36 | 960×540 | 120 | 97.1498% | 0.182628 | 3 | 243 | 29 | 0.99854 |
| pr36 | 960×540 | 300 | 98.1867% | 0.111624 | 2 | 68 | 3 | 0.99869 |
| pr36 | 960×540 | 500 | 98.3083% | 0.133676 | 2 | 45 | 0 | 0.99930 |

At 960×540 the largest pr32 outlier was at output (736,649). Comparing this NVIDIA image to its [previous NVIDIA control](quality.md) gave a 226-level difference at that same pixel. The two Command versions differed by 238 at (735,648). The largest pr36 difference occurred in the same area at (736,643). Temporal or random variation can contribute to the peak. This does not explain every difference. The frames show close agreement under the same quality settings. Full motion and pixel identity remain unverified.

## Quake and moving effects

This is original Quake’s The Necropolis through Overdrive v1.1.11, a renderer related to Quake II RTX. It ran at 1024×576 with one bounce, caustics and 100% scale. The [previous investigation](quality.md) found that the native NVIDIA pipeline alone missed inline-query lighting, including fog. The image control therefore uses the NVIDIA pipeline plus Command’s auxiliary query path. It recorded 675 vendor launches and 494 supplemental dispatches. Command's all-query case had 899 dispatches and zero vendor launches. Both had 270 top-level builds. This test is unsuitable for a pure NVIDIA speed comparison.

The [engine seeds randomness from the clock](https://github.com/mstewart248/Q2RTX-MOD/blob/v1.1.11/src/common/common.c#L1685) and [uses its generator for a default player name](https://github.com/mstewart248/Q2RTX-MOD/blob/v1.1.11/src/client/main.c#L3474). The launcher prepares isolated homes and environments, creates both image clients suspended, and resumes both near the start of one second without changing the system clock. In addition to the 526 ordinary saved settings, the final paired audit requires the randomly generated player names to match. A matching name is a useful check. It cannot prove that the streams stay aligned. These runs share the GPU and are never timed. Exposure, particles and other effects remain enabled.

| Capture session | Wait 40 within one | Wait 40 MAE | Wait 130 within one | Wait 130 MAE |
| --- | ---: | ---: | ---: | ---: |
| Earlier sequential pr25 | 98.06% | 0.148 | 49.73% | 1.586 |
| pr26 synchronized | 98.15% | 0.121 | 98.96% | 0.098 |
| pr26 synchronized repeat | 98.26% | 0.121 | 99.46% | 0.063 |
| pr32 synchronized launch with serialized GPU work | 98.15% | 0.121 | 62.92% | 1.371 |
| pr35 synchronized, visibility masks | 98.15% | 0.121 | 98.90% | 0.103 |
| pr35 synchronized with 25 ms client step | 98.15% | 0.120 | 98.90% | 0.102 |
| pr36 synchronized, heap indexing | 98.13% | 0.124 | 99.04% | 0.096 |

The serialized trial delayed the second client at Vulkan instance creation. The names still matched, but particles at the bars and exposure diverged. This trial is retained in the evidence and the gate has been removed. Across the two separate pr26 sessions, even the same renderer agreed within one on just 30.25% of pixels for Command and 30.34% for the mixed control at wait 130. Those repeats used different time seeds.

On pr35, the normal-clock pair matched within two levels at the 99th percentile of each sample. No pixels exceeded 16 levels at wait 40. One pixel exceeded 16 at wait 130, with a maximum difference of 18. Visual inspection of the second frame showed corresponding particles, fog, lighting and HUD. The separately labeled 25 ms diagnostic uses the game's [built-in timestep](https://github.com/mstewart248/Q2RTX-MOD/blob/v1.1.11/src/common/common.c#L1967-L1969) and checks its console value twice on both clients. The step matches the 40 FPS recording target and applies only to this diagnostic. It produced the same peak errors, and both clients logged the same exposure transition to 0.00102. This supports retaining normal playback as the primary comparison.

The final pr36 pair used normal playback timing. Both frames had a maximum difference of 14 levels and no pixel with a difference over 16. SSIM was 0.99906 and 0.99926. The generated names matched, but the exposure readbacks around wait 130 still differed (0.00111 and 0.00103). The image match alone does not prove identical exposure histories.

These changes correct an important source of comparison error. They do not make the two APIs pixel-identical, guarantee identical simulation across all frames or establish NVIDIA-only performance in Quake.

## Evidence and scope

All 87 Windows game launches in this session passed the device and exit checks. The system event query found no NVIDIA exception, display reset or unexpected restart from 15:30 through 16:11:55 local time. No benchmark processes, scheduled tasks or PC turn directories remained. Earlier failures are retained in the [preceding session](quality.md). Long-session stability remains unverified.

Check the private directory `work/ray-query-1216/traversal` in Command OS with `shasum -a 256 -c SHA256SUMS`. The test launcher, process-local Vulkan manifest, binaries, build logs and run evidence are retained. No change was made to the default Windows driver or the installed Pi stack.

| Evidence | Contents |
| --- | --- |
| `development.tgz` | Profiles pr27 to pr30, aligned pr31 timing control and pr26 Quake repeats |
| `benchmarks.tgz` | pr32 timing and sampled images at both sizes, serialized Quake trial and pr34 reverse and high-resolution tests |
| `current.tgz` | pr35 synchronized and fixed-step captures, repeat timing and pr37 sample |
| `final-windows.tgz` | pr36 timings, profile and image captures |
| `compute-tests.tgz`, `final-tests.tgz`, `mask-tests.tgz` | 114 original tests and the 116-test rerun including the two independent mask probes |
| `metric-check.tgz` | 117/117 in the final run including SSIM identity, constant contrast and symmetry |
| `pi-receipts.tgz` | 37/37 clean ARM64 tests, V3D shim commands without submissions, CPU-rendered frames |
| `prNN.tgz`, `prNN-source.tgz` | Windows packages and corresponding source snapshots. No pr33, pr38 or pr39 Windows launches |
| `*-scores.txt`, `version-scaled.txt` | Image comparisons and comparison with the previous build |
| `final-state.log` | End-of-session checks for remaining tasks, locks, processes and GPU events |

The first mask comparisons use the same GPU programs in pr32, pr34 and pr35. Shader hashes were checked for the builder, ordering and traversal. The pr32 and pr34 DLLs differ at the PE timestamps and checksum. pr35 removes the unused startup event from the DLL and adds benchmark-only checks. The earlier pr30 and pr35 DLLs differ at the PE timestamps and checksum. The pr36 and pr39 DLLs differ only in the same metadata. pr39 adds tests and uses the same shader as pr36. The tested pr36 DLL SHA-256 is `6264edf7169732f1af5c5d079c9541477a43678d7d015a2fae9e13c0ba05ee0c`. The [opt-in procedure](README.md) covers reproduction on Family-PC. The board remains queued until handback.
