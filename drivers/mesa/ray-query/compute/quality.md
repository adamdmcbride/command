# GTX 1070 Ti path tracing, stability and image comparison

16 December 2026 · Family-PC · GeForce GTX 1070 Ti (10de:1b82) · NVIDIA 582.78 · Windows

The [later visibility-mask experiments](traversal.md) supersede this benchmark. **NVIDIA was faster in this session.** The Command median rose from 56.49 to 67.97 FPS, a 20.3% gain over the [earlier session](profile.md). The current NVIDIA pipeline reached 74.06 FPS. Command needs to save about 1.21 ms per frame to draw level at this setting.

## What the numbers measure

The renderer generates paths, shades materials and denoises. Command handles inline queries through a Windows Vulkan layer, including its own GPU traversal and a builder shared with the private Mesa experiment. NVIDIA supplies the underlying Vulkan driver and executes compute shaders. The NVIDIA control keeps its native ray pipeline, acceleration structures and shader binding table. For stability the same generic compute transformations were enabled on both processes. This is a comparison of two complete rendering paths, including the game's choice of pipeline versus queries. It cannot isolate traversal performance. The unmodified NVIDIA driver without a layer previously lost the device. There was no new timed run of that unsafe control.

Quake II RTX 1.8.1 ran the 631-frame `q2demo1` with one full-resolution indirect bounce, caustics on, VSync and dynamic resolution off, 640×360 internal and 1280×720 output. Each pair matched all 89 saved settings apart from the player name and API. The order was NVIDIA, Command, Command, NVIDIA, NVIDIA, Command. Neither GPU profiling nor ray counters ran during timing. The screenshots in these sessions occur after the timedemo. Each Command case reported 3,155 query dispatches, 1,262 top-level builds and zero vendor ray launches. Each NVIDIA case recorded 3,155 vendor launches and zero translated modules.

| Backend | Run 1 FPS | Run 2 FPS | Run 3 FPS | Median FPS | ms per frame at median |
| --- | ---: | ---: | ---: | ---: | ---: |
| Command | 68.275261 | 67.966393 | 65.260109 | 67.97 | 14.71 |
| NVIDIA pipeline | 74.905029 | 74.061028 | 74.008911 | 74.06 | 13.50 |

The test used `pr22/runs/244970968-10892`. The earlier paired build with just the paired loads (`pr19`) reached 60.69 FPS against 74.63. Separate captures used `pr22/runs/245087640-6244` and `245119375-11684`. The tolerance below counts pixels whose three decoded RGB channels all differed by at most one 8-bit level. P99 is the 99th percentile of the maximum channel error per pixel.

| Internal size | Wait | Within one | Mean absolute error | P99 | Peak | PSNR dB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 640×360 | 120 | 98.3556% | 0.112886 | 2 | 98 | 52.52 |
| 640×360 | 300 | 98.3587% | 0.084679 | 2 | 93 | 54.69 |
| 640×360 | 500 | 98.6595% | 0.115996 | 2 | 59 | 55.81 |
| 960×540 | 120 | 97.8810% | 0.143082 | 2 | 225 | 48.83 |
| 960×540 | 300 | 98.2305% | 0.131066 | 2 | 86 | 52.58 |
| 960×540 | 500 | 98.3852% | 0.131529 | 2 | 45 | 55.39 |

The rare large differences remain measurable. This establishes close sampled output at matched settings. It does not establish pixel identity or equivalence throughout motion.

## GPU work

The [walker](walker.cpp) reads adjacent bounds and child pointers in aligned pairs and keeps the inner loop on box traversal until it reaches a leaf or runs out of deferred nodes. It preserves the ray flags, instance transforms, mask tests, barycentric calculations, and candidate and committed intersection logic. The [sorting schedule](order_steps.h) and [GPU kernel](spatial.cpp) now sort small static segments and finish larger merges within a shared tile. The change preserves original primitive IDs. There is no selection by game name, shader hash, scene or resolution in the implementation.

| Build | Separate profiled demo FPS | First indirect pass, mean ms |
| --- | ---: | ---: |
| pr18, shared merge and guards | 60.61 | 8.359 |
| pr19, paired bounds and link loads | 63.18 | 8.138 |
| pr22, inner traversal loop retained | 68.72 | 6.527 |
| pr23, paired triangle loads | 68.92 | 6.539 |
| pr24, compute deferred internal links | 66.63 | 6.843 |

The indirect pass dropped 21.9% in the pr18 to pr22 profiles, each with 575 timestamp samples for that stage. Single profiles vary and include dependencies. The extra triangle code provided no clear benefit. The final selection uses pr22. It retains full paths and sample density.

## Device loss investigation

The Windows System log recorded `SKEDCHECK19_CTA_REGISTER_CONSUMPTION failed` on the previous NVIDIA failures at 14:18:21 and 14:32:59. The first new attempt, pr17, folded only groups over 256 lanes. At 960×540 it completed at least 128 presents, then failed submission with device loss and the same event at 14:51:40. It is excluded. The exception points to scheduling or resource consumption. [NVIDIA's Pascal guide](https://docs.nvidia.com/cuda/pascal-tuning-guide/#occupancy) describes the finite register budget shared by threads on an SM. It does not identify the exact shader.

The opt-in [SPIR-V transform](lower.cpp) now partitions supported groups over 128 lanes into sequential slices. It reconstructs the original local, global and linear indices, carries supported local state across a uniform barrier and bounds dynamic indexing in fixed-size shared arrays. It leaves unsupported folding shapes alone. Subgroup-dependent code, several barriers, arbitrary control flow and live SSA dependencies are outside the folding subset. The bounds checks and extra folding were tested together. Their individual effect on the exception is unknown.

Both pr18 cases and both selected pr22 capture cases at 960×540 completed all 631 frames. The first pr18 pair reached 29.23 and 37.12 FPS for Command and NVIDIA. This was a stability check, with one timed demo each. The pr22 capture cases had 60×68×2 compute groups and 480×540×2 native ray launches per primary pass. The Overdrive 1280×720 regression also checks the actual selected scale. One early replay completed at 100% and the audit rejected it. The launcher now reapplies the requested 50% after initialization and checks the saved settings, log and launch dimensions. Both APIs use identical game options. This only changes the benchmark launch sequence.

The pr25 scaled stability cases both finished all 457 frames with one screenshot each. The settings audit matched 526 saved settings. The log showed a 320×360×2 primary ray grid on the native pipeline and a 40×45×2 primary workgroup grid for Command. The session IDs were `245059671-4644` and `245366906-19132`. The final mixed capture session was `245167296-4340`.

The 40 Windows launches following pr17 all exited successfully, including development profiles and captures. 39 passed the launcher audit, with only the reset-to-100% case rejected. No further NVIDIA exceptions, display resets or system restart events appeared through 15:17:31. The PC had zero remaining benchmark processes, scheduled test tasks or PC turn directories. This is bounded regression evidence. It cannot establish stability for unrelated workloads, a long play session or an unmodified driver.

## Quake and the missing fog

The Necropolis uses the 457-frame recording of original Quake in [Overdrive v1.1.11](https://github.com/mstewart248/Q2RTX-MOD/releases/tag/v1.1.11). It shares renderer ancestry with Quake II RTX. The captures were at 1024×576, 100% scale, one indirect bounce, caustics on, no dynamic resolution or VSync and no console notifications. The launcher matched 526 saved settings after excluding the API and generated name. The capture runs stop after 135 frames. They are excluded from timing.

The 1070 Ti advertises the ray pipeline and lacks the inline-query extension. The [renderer chooses one API at device creation](https://github.com/mstewart248/Q2RTX-MOD/blob/v1.1.11/src/refresh/vkpt/main.c#L3457-L3472). Its [standalone fog shader](https://github.com/mstewart248/Q2RTX-MOD/blob/v1.1.11/src/refresh/vkpt/shader/froxel_scatter.comp#L297-L303) still uses inline queries. The resulting pipeline control showed substantially darker fog around the torch and at the bars. The Command image was not dimmed to mimic this.

The [auxiliary mode](layer.cpp) keeps NVIDIA's native structures and ray launches. It builds a second tree in a separate part of each allocation, translates native instance references through a sorted address table and routes compute-only AS bindings through the Command walker. This lets us test the pipeline and inline effects together without changing the game's executable or shader packages. In pr21, the mixed control recorded 675 native launches and 494 compute query dispatches over six translated modules. The all-Command run recorded 899 compute dispatches across thirteen modules and no native launches. The two APIs can batch work differently. The improvement when both paths have working standalone queries supports the diagnosis, though it does not isolate the contribution of each shader.

| Pair | Wait 40 within one | Wait 40 MAE | Wait 130 within one | Wait 130 MAE |
| --- | ---: | ---: | ---: | ---: |
| Earlier stock pipeline vs Command | 43.23% | 2.594 | 8.20% | 7.135 |
| pr18, same stability guards, no auxiliary support | 43.13% | 2.602 | 6.19% | 8.055 |
| pr21, mixed pipeline vs Command | 98.16% | 0.151 | 62.14% | 1.446 |
| pr21, second mixed pair | 98.17% | 0.134 | 62.69% | 1.085 |
| pr25, selected traversal and mixed control | 98.06% | 0.148 | 49.73% | 1.586 |

MAE is mean absolute error in 8-bit RGB levels. Same-backend repeats of the second capture gave 61.34% within one for Command (MAE 1.474) and 63.70% for the mixed control (MAE 1.081). Individual particles visibly vary near the bars, and the logged exposure also changes. [The game seeds its random generator from wall-clock time](https://github.com/mstewart248/Q2RTX-MOD/blob/v1.1.11/src/common/common.c#L1685). We did not replace that generator or lock the exposure. Two repeats cannot prove equivalent quality in motion.

The separate 1024×576 full replays in `pr25/runs/245406000-24516` ran in Command, NVIDIA, NVIDIA, Command order. Command recorded 12.389188 and 11.958341 FPS, the NVIDIA pipeline 19.104551 and 18.991024 FPS. Their two-run averages were 12.17 and 19.05 FPS. The pipeline had the shared compute guards and no auxiliary translation. Treat these as diagnostic speeds only because the fog differs.

Do not count the mixed control as a stock NVIDIA timing result. It uses Command for the additional queries and pays for two sets of acceleration structures. The pipeline-only runs have a different image. Neither provides a fair second-game performance win.

## Verification and artifacts

The [offline Pi queue](../ordered-queue.md) records the current V3DV test package and the explicit operator handback requirement. No board access occurred. The clean ARM64 build passed 37 tests after correcting a doubled prefix in the two new game test names. V3D 7.1 compiled the sorting shader and recorded commands with zero submissions. The CPU Vulkan implementation executed the geometry checks and Quake II RTX. The 15-frame CPU runs had identical captures across both APIs and both order settings. The independent CPU reference differed in three pixels by one channel level. None of this measures VideoCore VII throughput.

The compute layer passed 114 tests. These include a synthetic 576-lane group with a shared tile, a barrier, local values used in the second phase and an eight-element readback. The second new test runs simultaneous native and mirrored builds, then checks the mirror using the ray oracle under Vulkan validation. The small fixture initially lacked storage for two trees and the address table. The separate larger allocation applies only to the CPU mirror test. The auxiliary synchronization check initially found Vulkan barrier rule 06257. The current conversion uses general memory access masks for the combined dependency and the rerun was clean. Offline validation of 52 transformed compute modules and the separate 15-frame CPU fold checks also passed.

All private evidence is relative to `work/ray-query-1216/quality` in Command OS. Verify the saved set with `shasum -a 256 -c SHA256SUMS`. The [launcher guide](README.md) lists the options. Earlier measurements and raw data remain under `compute-profile`. Each Windows archive contains its matching executable, DLL and process-local Vulkan manifest. Game assets are separate. No system-wide driver registration, timeout changes, clock changes or persistent test tasks were used.

* `pr22.tgz` contains the measured DLL, SHA-256 `7cd8da1bd34a8604fbc9f67d6d8c6667db75542356a63b144b04becb83cd4d5c`. `pr25.tgz` has the corrected scaled test launcher. Its DLL SHA-256 is `411a9d2517e319b41f9559c732c86e78b20d3c914ea965525d25cf6c8880960e`. The six differing bytes are in the PE timestamp, export timestamp and checksum. The corresponding source snapshots end in `-source.tgz`.
* `earlier.tgz` holds the Windows evidence through pr24, including the failed pr17 attempt and the rejected 100% scale case. `final-windows.tgz` contains pr25. `receipts.tgz` holds the ARM64 test logs and captures, including earlier failures. `command-v3dv-probe-aarch64.tar.gz` is the offline probe package.
