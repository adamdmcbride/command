# GTX 1070 Ti results for the Command Mesa compute layer

16 December 2026 · Family-PC · NVIDIA GeForce GTX 1070 Ti, PCI `10de:1b82`, Windows driver 582.78 · [Reproduction](README.md) · [Pi queue](../ordered-queue.md) · [Earlier measurements](playback.md)

Windows runs Command's [Mesa acceleration builder](../command_bvh.cpp), [SPIR-V ray-query translation](lower.cpp) and [triangle traversal](walker.cpp) in an opt-in Vulkan layer above the installed NVIDIA ICD. The games supply their path tracers. No executable, map, game shader, light or material is recognized by the renderer. Only the test launcher selects the game, data, replay and settings. The packaged DLL SHA-256 is `56ab4ad3ca8ece491e6bef707c628b8a4583d5a26ffba835d69e9ae0b7da27fa`. Results apply to these tested compute workloads. A pipeline-only game cannot automatically use the query translator.

## Vulkan CTS on the physical GPU

**68 of 68 passed** in the selected build (pr69), with no skips, warnings or waivers. This covers 43 built-in, 18 ray-flag, four traversal-control and three watertightness cases from the [Khronos mustpass list](https://github.com/KhronosGroup/VK-GL-CTS/blob/vulkan-cts-1.4.7.2/external/vulkancts/mustpass/main/vk-default/ray-query.txt). The stock driver alone reported `NotSupported` for all 68 because it lacks `VK_KHR_ray_query` on this card. Its Vulkan ray-tracing pipeline ran the Quake II RTX control. This diagnostic subset of 49,359 listed ray-query cases confers no [Vulkan conformance](https://docs.vulkan.org/guide/latest/vulkan_cts.html) or game performance score.

| Build | Passed | Change tested |
| --- | ---: | --- |
| pr62 | 65 | Sized device feature chains using the actual Vulkan ABI. Two query termination shaders failed creation and single-hit geometry reported duplicate intersections. |
| pr64 | 67 | Preserved independent states in dynamically indexed arrays of queries. Aligned Windows instance records to 128 bytes. |
| pr65 | 68 | Projected triangles into ray space. Precise edge products and a consistent half-open boundary rule resolved the single-hit failure. |
| pr66 | 68 | Evaluated an alternate edge formulation. It ran slower in the profile and was dropped. |
| pr67 | 68 | Deferred ownership checks to exact boundaries and reused a reciprocal. |
| pr68 | 68 | For fast-trace geometry, selected the lowest combined bounding-box surface area among the three pairings of each final group of four. |
| pr69 | 68 | Reused the existing ray for exactly identity instances. All other transforms still use the inverse matrix. |

The old single-hit output contained 443 double hits and one 14-hit result in the failed grid. Shared boundaries can change which surface supplies a shading sample. The fix handles this generally, following the [Vulkan ray traversal rules](https://docs.vulkan.org/spec/latest/chapters/raytraversal.html). It does not establish that every previous game outlier had this cause. The [probe](mask_probe.cpp) separately checks candidate count and primitive ownership on a shared edge under both build policies. The CPU, compiler and shader suite passed 141/141 including these two regressions and two array tests.

The [unmodified Khronos test code](https://github.com/KhronosGroup/VK-GL-CTS/tree/vulkan-cts-1.4.7.2/external/vulkancts/modules/vulkan/ray_query) was built on the PC from `vulkan-cts-1.4.7.2`, commit `bd3cef040530c66b56a7ad0dbb4d853e44588d5b`. The source tar SHA-256 was `3d476287c2eecb1d2e325cb69dd2659ff23b69555ed020853da4c30950066cae`. The archive build reports `unknown` and `0xcafebabe` in its QPA metadata. All 33 files in the ray-query module matched the tagged Git tree by blob ID. The full mustpass file and the 68-case selection matched byte for byte. The executable SHA-256 was `3d823215ce32a518b5814cfa591c7e9b626c4422bb109125b12444d9a11a1cca`.

Build tools were CMake 4.5.1, Ninja, MSVC 14.44 and Windows SDK 10.0.26100.0. The CPU test runner used Release with `/Od /DNDEBUG` and C++ `/bigobj`. Vulkan video tests were disabled. See [Khronos build instructions](https://github.com/KhronosGroup/VK-GL-CTS/blob/vulkan-cts-1.4.7.2/external/vulkancts/README.md). The [launcher](cases.cpp) set the process-local driver and layer, selected device 1 and requested a QPA without image or shader-source logging. No game workgroup guard or instrumentation was active. Each passing run recorded 68 translated modules, 684 builds including 68 top-level builds, 111 translated dispatches and 111 submissions, with no vendor ray launches or layer errors.

## GPU profile

The same 631-frame Quake II RTX replay at 640×360 internal resolution supplied 575 indirect lighting samples per profile. These individual runs helped select the candidate. They are excluded from the timing comparison.

| Build | Mean indirect pass, ms | Profile FPS |
| --- | ---: | ---: |
| pr62 | 5.557 | 82.56 |
| pr64 | 5.019 | 87.06 |
| pr65 | 5.364 | 82.31 |
| pr66 | 5.517 | 81.17 |
| pr67 | 5.233 | 84.38 |
| pr68 | 5.181 | 84.69 |
| pr69 | 5.046 | 85.84 |

The fastest incomplete build failed the single-hit test. Comparing pr65 to pr69, the mean indirect pass fell 5.9%. The selected build measured 6.656 ms at the 95th percentile for this pass, with 1.864 ms mean primary and 1.605 ms mean direct lighting. These are pass measurements. The timedemo does not report frame-time percentiles.

## Quake II RTX 1.8.1

Each replay rendered the same 631 frames of q2demo1, output at 1280×720 with one full indirect bounce and caustics, with DLSS, dynamic resolution and VSync off. All 89 saved settings compared by the launcher matched after excluding the generated player name and the ray API. Both paths used `--fold` for the same workgroup protections required after the earlier device losses. No profiling or screenshot collection during the timed interval. The control used NVIDIA's KHR ray pipeline. The Command path used the game's inline queries with common traversal implemented by the layer. This measures the two complete game paths, which use different shader entry points.

The first three pairs at each size started NVIDIA, Command and NVIDIA respectively. The last three reversed those starts. All pairs are retained. Lead is the ratio of median FPS minus one. Average FPS below is the arithmetic mean of the six per-run rates.

| Internal | Command median | NVIDIA median | Lead | Pairs won | Mean FPS, Command / NVIDIA | Previous lead |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 640×360 | 83.44 | 74.45 | 12.08% | 6/6 | 83.43 / 74.54 | 7.84% |
| 960×540 | 41.38 | 36.35 | 13.84% | 6/6 | 40.67 / 36.41 | 11.61% |

| Internal | Provider | FPS in paired order |
| --- | --- | --- |
| 640×360 | Command | 85.91, 85.41, 84.81, 80.45, 82.08, 81.91 |
| 640×360 | NVIDIA | 75.54, 74.86, 74.83, 74.00, 73.97, 74.06 |
| 960×540 | Command | 42.36, 41.05, 36.85, 41.71, 42.26, 39.82 |
| 960×540 | NVIDIA | 36.78, 36.33, 36.24, 36.35, 36.39, 36.35 |

Relative to the [prior six-pair series](playback.md), Command medians changed by 4.07% and 2.29% respectively. Separate runs have clock and scene variability. The increase over the prior version is less certain than the direct comparison against NVIDIA. At 960×540 the closest pair was 36.85 versus 36.24 FPS. None was excluded. Each measured Command replay showed 1,262 top-level builds and 3,155 translated dispatches with zero vendor ray calls. Each control showed 3,155 vendor launches.

### Image checks

The [image tool](measure.cpp) compares the full RGB8 captures at waits 120, 300 and 500. Within one is the fraction of pixels for which all channels differ by at most one. Peak and p99 use the largest channel error at each pixel. ΔY is mean output luma for Command minus control, in 8-bit levels. The tile column is the largest absolute 16×16 mean shift, with its sign retained.

| Internal | Wait | Within one | p99 | Peak | Pixels over 16 | SSIM Y | ΔY | Worst tile |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 640×360 | 120 | 98.29% | 2 | 175 | 268 | 0.99885 | −0.090 | −3.02 |
| 640×360 | 300 | 98.44% | 2 | 93 | 187 | 0.99898 | −0.027 | −3.03 |
| 640×360 | 500 | 98.95% | 2 | 26 | 17 | 0.99940 | +0.010 | −1.63 |
| 960×540 | 120 | 97.72% | 2 | 239 | 377 | 0.99836 | +0.217 | +3.78 |
| 960×540 | 300 | 98.16% | 2 | 66 | 201 | 0.99852 | +0.082 | −2.64 |
| 960×540 | 500 | 98.26% | 2 | 45 | 31 | 0.99930 | +0.003 | +0.99 |

The biggest individual error was at (735,648). Comparing NVIDIA's own 960×540 first frame against its previous capture produced a 214-level outlier at (735,642). Cross-path differences also include more pixels above 16 levels than the repeat controls. These checks support close visual agreement at matched settings. They leave intermittent differences and do not prove identical output in motion.

In the worst sample, 21 of the 3,600 tiles shifted by more than one luma level. The new regression checks equal and opposite patches so neither is lost in the overall mean.

## Original Quake under normal playback

Two unmodified Overdrive v1.1.11 clients played the same `odescape.dm2` in The Necropolis. Both used 1024×576 output and internal size, caustics, one indirect bounce, no VSync or dynamic resolution. Each screenshot includes the HUD. The game reported `timedemo 0` and `fixedtime 0` at every capture. Both processes share a GPU and synchronize after each presentation. Frame durations remain variable. These are playback diagnostics, excluded from FPS measurements.

The mixed control uses the NVIDIA pipeline plus Command auxiliary inline queries for effects including fog. The other side uses Command for all queries. Both mixed clients matched 527 saved settings, excluding the ray API. The self-control used Command twice and matched 528. There is no clean NVIDIA-only benchmark for this game on this card.

### Why timing alone failed

The first long mixed replay (255032390-4628) had equal release hashes for 258 presentations with no late returns. The fourth pair nevertheless shows a shift of roughly 120 pixels between the red pickups in [Command's image](../../../../work/ray-query-1216/official/long69/runs/255032390-4628/od-compute-image-clean/baseq2/screenshots/quake003.png) and [the control](../../../../work/ray-query-1216/official/long69/runs/255032390-4628/od-native-image-clean/baseq2/screenshots/quake003.png). Both logged matching exposure readbacks. That run reached only 22.41% of pixels within one, with a worst luma SSIM of 0.87563. The evidence is retained. It cannot separate scene motion and lighting.

Both clients advance their own clock after leaving Vulkan. The reference client code clamps unusually long frames and interpolates between demo messages. A shared timestamp inside the layer cannot guarantee the subsequent client state. The [launcher](bench.cpp) now requests the stock `cl_viewpos` and `cl_viewdir` macros in the same command batch as every live screenshot and compares all five pairs. It rejects a missing or different camera readback. These are rounded values at command execution, to 0.1 position units and 0.001 per direction component. They cannot prove that the entire stochastic history or transient effects match. No change to traversal, game code, camera, light intensity, exposure or simulation speed was used to align these images.

### Frame comparisons

Each row covers five image pairs with both clients playing the same recording. The first series checked presentation timing only. The last series also checked the camera. Each column reports its own worst case over those five samples. Brightness and channel errors are in 8-bit output levels. “Tiles” counts 16×16 regions with an absolute mean shift over one, out of 2,304. Short samples use waits 8, 24, 42, 65 and 90. Long samples use 8, 65, 130, 190 and 245.

| Test | Lowest within one | Lowest SSIM Y | Max absolute ΔY | Mean absolute per-pixel ΔY | Worst tile | Tiles | Peak channel error |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| [Short mixed](../../../../work/ray-query-1216/official/live69-scores.txt) | 99.0558% | 0.999216 | 0.00910 | 0.08158 | 2.295 | 4 | 44 |
| [Short mixed repeat](../../../../work/ray-query-1216/official/again69-scores.txt) | 97.5723% | 0.998629 | 0.00964 | 0.10932 | 4.838 | 32 | 35 |
| [Short self](../../../../work/ray-query-1216/official/self69-scores.txt) | 100.0000% | 1.000000 | 0.00004 | 0.00008 | 0.005 | 0 | 1 |
| [Long mixed, different views](../../../../work/ray-query-1216/official/long69-scores.txt) | 22.4135% | 0.875632 | 0.93837 | 2.93441 | 28.171 | 1648 | 253 |
| [Long self](../../../../work/ray-query-1216/official/control69-scores.txt) | 99.9985% | 0.999990 | 0.00015 | 0.00136 | 0.031 | 0 | 3 |
| [Long mixed, camera checked](../../../../work/ray-query-1216/official/views69-scores.txt) | 99.0541% | 0.999349 | 0.00223 | 0.07108 | 2.695 | 6 | 35 |
| [Short mixed, camera checked](../../../../work/ray-query-1216/official/short69-scores.txt) | 98.9839% | 0.999341 | 0.00981 | 0.08236 | 3.013 | 6 | 74 |
| [Long mixed repeat, camera checked](../../../../work/ray-query-1216/official/replicate69-scores.txt) | 98.7791% | 0.999302 | 0.00709 | 0.09807 | 2.732 | 7 | 47 |
| [Long self, camera checked](../../../../work/ray-query-1216/official/matched69-scores.txt) | 99.2525% | 0.999524 | 0.00592 | 0.07118 | 0.953 | 0 | 22 |

### Interpretation

Across the 15 camera-checked mixed images the smallest within-one fraction was 98.7791%, SSIM Y stayed at or above 0.999302 and the largest absolute frame-average shift was 0.009809 levels. The worst 16×16 tile shifted by 3.0127 levels. At most seven tiles in any image changed by over one level. Twelve pairs had p99 RGB error at most one and the other three had p99 two. The largest channel difference was 74, a single pixel above 16 levels on the edge of a red highlight at (939,486) in [Command](../../../../work/ray-query-1216/official/short69/runs/255267109-42788/od-compute-image-clean/baseq2/screenshots/quake004.png) and [the control](../../../../work/ray-query-1216/official/short69/runs/255267109-42788/od-native-image-clean/baseq2/screenshots/quake004.png).

The long camera-checked self-control differed by at most 22 levels in one channel, and no tile shifted by more than one. The mixed-path differences exceed that control in places. The earlier [15 mixed captures](playback.md) reached a minimum SSIM of 0.998282 and a worst tile of 12.459 levels. The replay clock can select different instants across sessions. These numbers describe each set and do not isolate the effect of the geometry fix. I found no consistent scene-wide brightness shift in the camera-checked images. Individual residuals remain, and a separate camera check does not repair the game's own timing.

## Offline Pi work

The shared final triangle pairing is in the [native Mesa ordering kernel](spatial.cpp). Four old dispatch count assertions failed on the first offline run as the fast-trace path gained one pass. The expected counts now include that pass. The recheck passed all 37 tests. The CPU Quake II RTX query and pipeline screenshots were byte-identical. The V3D shim recorded commands with zero hardware submissions. All six private ARM64 payload hashes matched after transfer to the host. See [the handback queue](../ordered-queue.md). No physical Pi connection, deployment or test occurred.

## Local records

The evidence directory is [work/ray-query-1216/official](../../../../work/ray-query-1216/official/). Run `shasum -a 256 -c SHA256SUMS` there to recheck the packages and reports. The following files contain the original or independently derived results.

* [Case outcomes](../../../../work/ray-query-1216/official/win/pr69/cts/compute-254015640/cases.tsv), [raw QPA](../../../../work/ray-query-1216/official/win/pr69/cts/compute-254015640/results.qpa), [driver counters](../../../../work/ray-query-1216/official/win/pr69/cts/compute-254015640/compute.log), [second raw QPA](../../../../work/ray-query-1216/official/win/pr69tests/cts/compute-255177453/results.qpa) and [stock driver](../../../../work/ray-query-1216/official/win/pr62/cts/native-253657687/cases.tsv). The [offline verifier](check-cts.cmake) accepted both selected runs and rejected incomplete records and the earlier failing runs.
* [Timing audit](../../../../work/ray-query-1216/official/full-audit.log) and [Quake II image metrics](../../../../work/ray-query-1216/official/q2-luma-scores.txt). The raw Windows records are in `profiles.tgz`, `q2.tgz`, `quakes.tgz` and `cameras.tgz`. The first two failed CTS attempts are retained. All ten standalone GPU tests passed in `pr69tests` for both build policies, covering grazing rays, ray attributes, acceleration addresses, array termination and shared edges. Each observed two commits, with 16 rays for the array tests and eight otherwise.
* `runner.tgz`, `cts-inputs.log`, `cts-binaries.log`, `source-git.log` and `source-expected.log` document provenance. The original tested source snapshot is `pr69-source.tgz`. Later probe, measurement, verification, camera reporting and documentation changes are in `selected-source.tgz`. The renderer did not change across those packages.
* [Final machine check](../../../../work/ray-query-1216/official/final-state.log) and [launch audit](../../../../work/ray-query-1216/official/verified-launches.log). All 53 game clients exited cleanly. The Windows event check saw no new display resets, NVIDIA errors in the monitored event IDs, or unexpected shutdowns. No test processes, temporary scheduled tasks or turn locks remained.
