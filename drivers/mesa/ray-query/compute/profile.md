# Path tracing on the GTX 1070 Ti and the Pi 5 queue

[New paired benchmarks, crash regressions and Quake comparison](quality.md) · Earlier run on 16 December 2026 · Command OS · [Source and reproduction](README.md) · [Previous results](results.md)

**NVIDIA remains faster in both games.** The new Command implementation raised Quake II RTX from 33.05 to 56.49 FPS at the previous settings, a 71% increase. It still needs to save about 4.41 ms per frame to match this session's NVIDIA median. Original Quake runs through the same driver code. The images from that test differ in visible fog and brightness, so it has no equal-quality winner.

## Physical Windows tests

Family-PC used the GTX 1070 Ti (10de:1b82) and NVIDIA 582.78. Each reported value is the median of three completed whole-demo averages. Timings exclude profiles, counters and screenshot runs. Each pair used the same game executable and recording. Dynamic resolution and VSync were off. Both games used full-resolution indirect lighting at one bounce, with caustics on. All 89 archived Quake II RTX settings and 526 Overdrive settings matched after excluding the generated player name and the selected ray API. A copied recording configuration with indirect bounces set to zero failed the audit.

| Game | Internal → output | Frames | NVIDIA FPS | Command FPS | NVIDIA ms/frame | Command ms/frame |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Quake II RTX 1.8.1 | 640×360 → 1280×720 | 631 | 75.24 | 56.49 | 13.29 | 17.70 |
| Quake, The Necropolis | 1024×576 → 1024×576 | 457 | 18.96 | 11.85 | 52.75 | 84.38 |

* Quake II RTX used `q2demo1` in order NVIDIA, Command, Command, NVIDIA, NVIDIA, Command. NVIDIA reported 75.289337, 75.110107 and 75.244446 FPS. Command reported 58.675838, 53.807453 and 56.490601. Each Command run recorded four translated modules, 3,155 query dispatches and 1,262 top-level builds.
* Quake used the first episode's shareware `demo1.dem` through [Quake II RTX Overdrive v1.1.11](https://github.com/mstewart248/Q2RTX-MOD/releases/tag/v1.1.11). Overdrive's [Quake support](https://github.com/mstewart248/Q2RTX-MOD/blob/v1.1.11/readme.md#quake-support) runs original maps and demos through a path tracer related to Quake II RTX. This adds a second game but does not establish portability to an unrelated renderer. We recorded the demo once with Overdrive's console, then replayed the exact same 457 frames for both backends. Recording SHA-256 was `859b698c2269f3ba7f5e758b5389700961b5a5b6560434c66a5255c8c441648b`.
* The first completed Quake pair came from separate runs with development attempts in between. The next four ran Command, NVIDIA, NVIDIA, Command. NVIDIA reported 19.175093, 18.886639 and 18.956362 FPS. Command reported 11.293989, 11.851045 and 12.085470. Each successful Command run recorded 13 query modules, 914 top-level builds, 2,831 query dispatches and zero reported layer errors.
* The NVIDIA control used the stock Vulkan pipeline with no Command layer. Command used the games' standard query path, our Mesa builder and our GPU traversal with zero recorded vendor ray launches. NVIDIA's Windows driver still executed ordinary Vulkan compute. The games generated paths, evaluated materials and denoised. This is an end-to-end comparison across the available APIs. It does not isolate traversal kernel performance or demonstrate a standalone Windows ICD.
* All title names, settings, replay paths and executable checks are in the benchmark tool. The driver and translator select work by Vulkan descriptors, build flags and shader instructions. No title-specific fixes, shader replacements, bounce reductions or frame generation were used.

## GPU profile and changes

The [optional profiler](profile.h) records pairs of Vulkan bottom-of-pipe timestamps on the application command stream around build batches and query dispatches. It reserves unique slots, reads once at teardown after device idle, checks availability and skips work recorded before present 64. It assumes one submission per recorded command buffer. Each full profile recorded 4,505 pairs, skipped 479 and reported no missing or overflowed samples. Each query stage contributed 575 observations. Times can include dependencies and overlap. Use them to compare passes, not to reconstruct total frame time.

| Mean span in ms | Before, pr01 | Optimized, pr15 | Shared schedule, pr16 |
| --- | ---: | ---: | ---: |
| Bottom-level builds per batch | 0.212 | 0.438 | 0.440 |
| Top-level builds per batch | 0.039 | 0.037 | 0.038 |
| Primary, pipeline 0 | 7.644 | 2.351 | 2.407 |
| Two reflection/refraction passes combined | 0.456 | 0.265 | 0.269 |
| Direct lighting with caustics, pipeline 4 | 3.329 | 2.630 | 2.370 |
| First indirect pass, pipeline 5 | 17.236 | 11.513 | 8.758 |

Names follow the pipeline creation order in [the pinned renderer](https://github.com/NVIDIA/Q2RTX/blob/2ab526ae3840a42f0e92a888d0384c8603d0d6ff/src/refresh/vkpt/path_tracer.c#L65-L73). The first indirect pass was the largest remaining cost. Run-to-run variation was substantial. There is no isolated estimate of the effect of refactoring the schedule.

The [sorter](spatial.cpp) now handles moving triangle geometry from 128 primitives, sorts 256 key/index pairs per workgroup in shared memory and merges larger ranges globally. Fast-trace builds further split each range at the median of its widest centroid axis. The final pass refits bounds and preserves original triangle and instance indices. Temporary keys reuse the existing allocation. The [shared schedule](order_steps.h) bounds group counts. Static preparation can still be expensive. The 21,188-triangle map build recorded 741 ordering dispatches on the CPU driver.

| Development run | Profiled FPS | Outcome |
| --- | ---: | --- |
| Original, pr01 | 32.79 | Baseline |
| Include dynamic geometry, pr02 | 45.59 | Retained |
| Two-entry deferred sibling cache, pr03 | 44.48 | Dropped |
| Group by triangle size, pr04 | 32.55 | Dropped |
| Split static ranges by centroid extent, pr07 | 52.17 | Retained |
| Add shared-memory merges, pr11 | 60.87 | Retained |
| Load both child links and split smaller ranges, pr12 | 60.64 | Dropped |
| Revised translator, pr15 | 52.23 | Same DLL as paired timings |
| Shared schedule, pr16 | 60.62 | Profile only |

## Visual quality

Separate runs captured matching camera positions. [measure.cpp](measure.cpp) compares the decoded 8-bit RGB images. The tolerance column requires every channel of a pixel to differ by at most one level. Mean absolute error covers all channels. Quake's clean capture run set the same console notification count of zero on both backends. No rendering effect was switched off.

| Capture | Within 1 | Mean absolute error | P99 | Peak | PSNR dB |
| --- | ---: | ---: | ---: | ---: | ---: |
| Quake II RTX, wait 120 | 98.2869% | 0.1865 | 2 | 173 | 50.75 |
| Quake II RTX, wait 300 | 98.3338% | 0.0879 | 2 | 93 | 54.32 |
| Quake II RTX, wait 500 | 98.5881% | 0.1146 | 2 | 29 | 55.91 |
| Quake, wait 40 | 43.2327% | 2.5942 | 19 | 34 | 35.02 |
| Quake, wait 130 | 8.2028% | 7.1355 | 38 | 187 | 28.37 |

Quake II RTX looked close with isolated bright differences. The captures do not establish temporal equivalence. In Quake the Command image had more light in the fog around the torch and bars. Removing notifications reduced the numerical error but left that difference visible. Both paths reported the same sky exposure bake dimensions. The [fog shader](https://github.com/mstewart248/Q2RTX-MOD/blob/v1.1.11/src/refresh/vkpt/shader/froxel_scatter.comp#L297-L303) uses inline queries. The stock driver does not advertise them. How that affects the visual difference is unresolved. Compare visibility and exposure before drawing conclusions about the quality gap.

## Stability and run identity

* Stock NVIDIA lost the device during Overdrive's scaled 1280×720 test at 14:18:21. The table uses the separately completed, unscaled 1024×576 pairs. The first Command Overdrive attempt at that setting ended with status 0xc0000374 and five rejected shader modules. The general translator now handles unused AS declarations and instance transform reads. The corrected runs exited successfully. The cause of the earlier process failure is unconfirmed.
* The first successful Command timing's game process returned zero. An early audit expected a screenshot directory even for timing-only runs. The corrected launcher rechecked the original saved files. The raw error is retained.
* After the shared-schedule refactor, pr16 completed a profile. The next unlayered Quake II RTX control returned device lost at 14:32:59. We stopped repeating GPU tests. The System log recorded NVIDIA events 13, 13 and 153 at each stock failure. There were no test processes, scheduled test tasks or turn locks left. Both stock failures remain open. There is no stability claim for 960×540, unattended runs or long play.
* The paired results belong to `pr14` and `pr15`, both DLL SHA-256 `74446874cdaef23bc663fadb743b2c7bf6e6156bf523aa357fe434910d2ab630`. The NVIDIA Quake control also used the earlier pr11 test harness with no layer. The source checkout's shared schedule is pr16, DLL SHA-256 `3a91ba12dde17f695ce0a0480f675e0fab4e9d1c4e04cd0bebb69f0d03d0ca40`. Do not transfer the median to the refactored binary.

## Pi 5 and verification

The [native driver handoff](../ordered-queue.md) records the ARM64 V3DV package and separate CPU, compiler and device gates. Physical Pi testing remains queued until operator handback.

The compute test build passed 112 checks. These comprise translation and SPIR-V validation with counters off and on for 25 inputs, plus 12 end-to-end CPU Vulkan geometry tests. The additional Overdrive shaders include volumetric lighting, sky, audio and modules with unused declarations. The order tests check every active triangle, child link, bound and primitive ID, include ties and inactive geometry and execute the eight-ray oracle. The layer's separate validation check passed with two hits and six misses.

Private evidence is in `work/ray-query-1216/compute-profile/`. Verify it there with `shasum -a 256 -c SHA256SUMS`. The 301 files in `win-results.tgz` include failed controls and the negative check. The paired Quake II RTX timing session is `pr14/runs/242530437-37144`, with images under `pr15/runs/242623343-34332`. The first Quake pair is in `pr11/runs/242050984-36168` and `pr14/runs/242477375-42636`. The repeats and clean captures are in `pr15/runs/242701921-36156` and `pr15/runs/242667687-38068`. `pr15.tgz` is the tested layer and launcher. `pr16.tgz` is the shared-schedule build. `tested-source.tgz` preserves the paired-run source. `shared-source.tgz` contains the current driver, harness and queue. The private `odescape.dm2` replay stays alongside the evidence. No reusable game assets are included in those packages.
