# Quake II RTX through Command Vulkan on Apple M5 Max

16 December 2026 · [Private evidence](../../../../work/ray-query-1216/mac89/) · [Timing verifier](check_mac_vulkan.cpp) · [Earlier isolated Metal replays](metal-captures.md)

## Result

Quake II RTX 1.8.1 completed the 631-frame `q2demo1` timedemo in an ARM64 macOS process on the physical M5 Max. The game does the path integration, material evaluation, denoising and presentation in both configurations. The comparison switches how the same inline Vulkan ray queries build and traverse the scene. It measures end-to-end game throughput with VSync off. It does not measure display refresh, standalone ray throughput or a separate Apple game renderer.

| Default HUD, four timed runs each | FPS by run | Median FPS | Frame time at median FPS |
| --- | --- | ---: | ---: |
| Apple Metal ray queries | 205.00, 205.47, 205.67, 205.54 | 205.50 | 4.87 ms |
| Command compute | 129.68, 129.41, 129.46, 129.54 | 129.50 | 7.72 ms |

Apple won all four pairs. The median ratio was 1.587×. Command used 2.86 ms more per frame and delivered 37.0% fewer frames per second. The run order was A C C A C A A C. Each process got a fresh profile. The game timer excludes initialization and shader compilation before the demo. Each timed job omitted screenshots, proof atomics, shader dumps and driver timestamp instrumentation. All runs used the shared M5 coordinator's exclusive GPU turns.

[Timings](../../../../work/ray-query-1216/mac89/summary.tsv) · [Batch output](../../../../work/ray-query-1216/mac89/m5/log/bench89.txt) · [Binary hashes](../../../../work/ray-query-1216/mac89/m5/log/runtime.sha256)

## What loaded

The same ARM64 executable and game files ran in both paths. The client loaded the private Vulkan 1.4.363 loader, `VK_LAYER_COMMAND_compute` and Command's ray-tracing fork of Mesa KosmicKrisp (`build-rt5`, Mesa 27.0.0-devel, git-4f1b3462ac) on Metal. The loader and driver were selected only for these processes. The executable, game module, 50 shader files and three media archives were hash-checked. No Quake code, shaders or assets were patched. No shader or application name matching is used in the layer.

* A passes the original SPIR-V ray queries through the Command layer into KosmicKrisp. A separate debug run dumped seven Metal `raytracing::intersection_query` declarations and 36 `.next()` sites. This establishes the Apple Metal RT API path. No low-level hardware utilization counter was measured.
* C lowers the ray-query instructions to the Command walker and uses Command's GPU BVH builder. Its debug dump has no Metal intersector or intersection query. In 15 frames its proof shader recorded 50,387,039 rays and 24,995,830 commits.
* Full runs on both sides used four query modules, 1,262 top-level builds and 3,155 query dispatches. The game varied bottom-level build counts slightly between processes. No claims of identical random effects or ray sequences are made.

[Driver](../../../../work/ray-query-1216/mac89/m5/log/driver.txt) · [Metal proof](../../../../work/ray-query-1216/mac89/m5/log/ap1/layer.log) · [Compute proof](../../../../work/ray-query-1216/mac89/m5/log/cp1/layer.log) · [Game console](../../../../work/ray-query-1216/mac89/m5/log/ct1/quake2rtx/baseq2/logs/console.log)

## Visual comparison

Both used a 640×360 point Retina window with 1280×720 output, viewsize 75, 960×540 rendering, a 60×68×2 first dispatch, one indirect bounce, caustics on, dynamic resolution off, SDR and the same ray-query renderer. The [audit](check_mac_vulkan.cpp) compares saved profiles within each series after removing only the generated player name. A negative control with viewsize 50 fails. PNG dimensions are checked during scoring.

[NVIDIA FLIP](https://github.com/NVlabs/flip/tree/6540b718977062a930874cd054e82b866a2e8a70) was evaluated at 67.02 pixels per degree using sRGB-decoded full-frame PNGs. Each capture sequence ran twice per path in A C C A order, separately from timing. Each mixed score averages two pairs per wait. Each repeat score uses one pair per wait within one path. No masking, per-image exposure fitting, resizing or noise subtraction.

The default HUD captures at waits 120, 300 and 500 had a mean cross-path FLIP of 0.005035. Apple repeats averaged 0.004602 and Command repeats 0.003456. The worst mixed frame p99 was 0.031990. At wait 500 the repeatable error at (1028,677) was 0.54523 and 0.54527, compared with 0.00003 and 0.00064 within paths. The FLIP map spells out the weapon name. In the unmodified client, `SCR_DrawSelectedItemName` in `src/client/screen.c` uses elapsed wall time to fade this label. We retained those frames and tested the game's stock **Always show** setting on both paths as a separate control.

[Apple](../../../../work/ray-query-1216/mac89/m5/log/as1/quake2rtx/baseq2/screenshots/quake002.png) · [Command](../../../../work/ray-query-1216/mac89/m5/log/cs1/quake2rtx/baseq2/screenshots/quake002.png) · [FLIP map](../../../../work/ray-query-1216/mac89/scores/mixed1-2-flip.png) · [FLIP scores](../../../../work/ray-query-1216/mac89/scores/flip.tsv) · [Repeat peaks](../../../../work/ray-query-1216/mac89/scores/peaks.tsv)

### Expanded comparison with the weapon label held visible

The single changed menu setting was `scr_showitemname 2` for both paths. Both samples of the previously identified [label pixel](../../../../work/ray-query-1216/mac89/steady/hud.tsv) at wait 500 fell below 0.0005 FLIP. The control confirms a HUD effect. It does not explain every difference in the world.

| Wait | Cross-path mean FLIP | Apple repeat | Command repeat |
| ---: | ---: | ---: | ---: |
| 60 | 0.002481 | 0.000750 | 0.000591 |
| 120 | 0.003330 | 0.001623 | 0.004166 |
| 210 | 0.039172 | 0.037132 | 0.040794 |
| 300 | 0.003212 | 0.003964 | 0.001607 |
| 400 | 0.003436 | 0.001419 | 0.002559 |
| 500 | 0.003396 | 0.001982 | 0.001873 |
| 600 | 0.011586 | 0.010796 | 0.011299 |
| **Overall** | **0.009516** | **0.008238** | **0.008984** |

The extra waits change the sample set. Compare the rows within this series. The [wait 210 error map](../../../../work/ray-query-1216/mac89/steady/mixed1-2-flip.png) shows scattered particles during combat. Both paths also vary substantially between their own runs here. The frame remains included. A low overall mean cannot establish visual equivalence.

A localized difference survives both pairings at wait 60. At (78,403), on the upper edge of the left health pack, mixed FLIP was 0.70353 twice. Repeat scores were 0.00016 and 0.00007. In the 16×16 region starting at (64,400), Command was darker by 6.58 luma levels on the 8-bit scale in both passes. The cause is unresolved. A useful next test is to compare primary hit IDs, barycentrics and shadow visibility on the same rays before the temporal filter. No game-specific code or postprocessing correction has been applied.

[Apple frame](../../../../work/ray-query-1216/mac89/m5/log/as3/quake2rtx/baseq2/screenshots/quake000.png) · [Command frame](../../../../work/ray-query-1216/mac89/m5/log/cs3/quake2rtx/baseq2/screenshots/quake000.png) · [FLIP map](../../../../work/ray-query-1216/mac89/steady/mixed1-0-flip.png) · [Full scores](../../../../work/ray-query-1216/mac89/steady/flip.tsv) · [Repeat peaks](../../../../work/ray-query-1216/mac89/steady/peaks.tsv)

The [separate timing control](../../../../work/ray-query-1216/mac89/steady.tsv) used C A A C order and omitted screenshots. Apple measured 203.71 FPS and Command 128.70 FPS by median. Apple again won both pairs.

## Compatibility and scope

The driver reports `pipelineStatisticsQuery=false`. The initial strict launch returned `VK_ERROR_FEATURE_NOT_PRESENT`. The game unconditionally requests this feature in `src/refresh/vkpt/main.c`, while the profiler in `profiler.c` creates a timestamp pool. The layer now has an explicit, generic `COMMAND_QUERY_OPTIONAL_STATISTICS=1` workaround for clients that over-request pipeline statistics. If the ICD lacks the feature, the layer copies and clears that one request, leaves feature reporting unchanged and rejects attempts to create real pipeline-statistics pools. This deliberately relaxes device creation. Leave it off for conformance tests and applications that require these statistics. The driver still lacks the feature. No system Vulkan files were changed.

The [native probe](mac_query_probe.cpp) verified Metal RT support on the same named device. For both legacy features and a chained Features2 request, the default path rejected unsupported statistics. With compatibility enabled, timestamp pool creation succeeded and real pipeline-statistics pool creation returned the expected error. These intentional negative tests are separate from all game runs. [Probe output](../../../../work/ray-query-1216/mac89/m5/log/probe.out) · [Original strict rejection](../../../../work/ray-query-1216/mac89/m5/log/n01/layer.log)

This comparison covers the KHR ray-query path using Command's Vulkan layer and Command's KosmicKrisp RT driver. The GPU performs the compute work on both paths. It does not qualify arbitrary RT pipeline games, a system-wide installation, Quake 1 or another GPU. The Pi remains offline pending handback.

## Reproducing the measurements

The macOS build uses Vulkan SDK 1.4.363.1, the prepared shader headers from the Linux build, libpng and the pinned FLIP headers. Use metal-cpp for the optional device probe. The client was built from the existing Quake II RTX 1.8.1 source (reported revision `2ab526a`) with the upstream game module and shaders. Its bundled SDL and OpenAL use an ARM64 release build. No renderer source changes are required.

```sh
cmake -G Ninja -S "$COMPUTE" -B layer -DCMAKE_BUILD_TYPE=Release \
  -DVULKAN_HEADERS="$SDK/include" -DPREPARED="$PWD/prepared" \
  -DFLIP_INCLUDE="$FLIP/src/cpp" -DMETAL_CPP="$METAL_CPP"
cmake --build layer
layer/check-mac-vulkan m5/log
layer/check-mac-vulkan m5/log --steady
```

Set `VK_DRIVER_FILES` to the private Command KosmicKrisp ICD JSON and `VK_LAYER_PATH` to the build folder containing the generated macOS layer manifest. Select `VK_LAYER_COMMAND_compute` via `VK_INSTANCE_LAYERS`. Set `COMMAND_QUERY_ENABLE=1`, `COMMAND_MESA_ORDER=1`, `COMMAND_QUERY_OBSERVE=1` and the optional statistics switch in both processes. Use `COMMAND_ONLY_FOLD=1` for A and `0` for C. Leave `COMMAND_FOLD_GROUPS` off for both. Select a unique `COMMAND_QUERY_LOG` and empty profile for every launch. Use `MESA_KK_DEBUG=msl` and `MESA_SHADER_CACHE_DISABLE=true` only in the isolated proof jobs, with `COMMAND_QUERY_PROOF=1` on the compute side.

The exact launch commands and inputs are retained in the [default batch](../../../../work/ray-query-1216/mac89/bench89.command) and [HUD control](../../../../work/ray-query-1216/mac89/steady89.command). These are machine-specific records. Use a new directory when repeating them, keep the M5 scheduler enabled and preserve completed runs. The default order is `as1 cs1 cs2 as2 at1 ct1 ct2 at2 ct3 at3 at4 ct4 ap1 cp1`. The control order is `as3 cs3 cs4 as4 ct5 at5 at6 ct6`. The letters s, t and p denote captures, timing and proof.

Score each full-size PNG pair in order and repeat within paths. For each wait, use the same image index in all four runs. Example for the normal HUD at wait 500, from the [local evidence directory](../../../../work/ray-query-1216/mac89/).

```sh
pic=quake2rtx/baseq2/screenshots/quake002.png
layer/flip-score 1280 720 --png --maps example m5/log/as1/"$pic" m5/log/cs1/"$pic"
layer/flip-score 1280 720 --repeat-png m5/log/{as1,cs1,as2,cs2}/"$pic"
layer/flip-score 1280 720 --repeat-png m5/log/{as3,cs3,as4,cs4}/quake2rtx/baseq2/screenshots/quake005.png 1028 677
```

The rebuilt [local Linux test suite](../../../../work/ray-query-1216/mac89/cpu-tests.txt) passed all 151 tests. These are separate from the M5 game runs.
