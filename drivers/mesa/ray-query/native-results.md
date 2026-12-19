# Native Mesa ray queries and GTX 1070 Ti retest

2026-12-16 · Command OS base `2348bcf` · Valve Deckard Mesa `4e819fcaa252b5de6d726d714fe49602a6001f6a`. Private working files, with no system ICD or kernel changes. [Build and tests](README.md) · [Windows commands](pascal/README.md) · [Earlier baselines](verification.md)

## Which code actually ran

| Target | Evidence | Limit |
| --- | --- | --- |
| Family-PC, GTX 1070 Ti, Windows driver 582.78 | Five complete Quake II RTX 1.8.1 demos at 960×540 and vkQuake 1.38.0 shadows on/off | The NVIDIA Vulkan ICD executed the game via a per-process compatibility layer |
| ARM64 Linux, Mesa Lavapipe | Standard KHR builds, descriptors and query readback. Real vkQuake and Quake II RTX demos ran with the compute builder | CPU rendering only |
| Mesa NVK GP104 and V3DV 7.1 | Built the Mesa libraries, compiled game shaders, recorded device builds and typed descriptor writes | DRM shims, zero submissions. Physical Mesa readbacks and GPU game runs still pending |
| Pi 5 | Offline package and rejection checks only | Reserved pending handback. No contact or automatic job |

## 960×540 device loss

The earlier 75% configuration lost the device. FSR1, reducing two workgroups, padding the ray dispatch grid and reducing effects each failed a longer test. The two-workgroup change passed 183 frames before failing the full test. A diagnostic that waited after every submission logged `wait_error=-4 frame=424 batch=2548 builds=2730 traces=2085`. The submission order in the pinned renderer pointed to post-processing after the ray launches. This observation alone does not identify the failing shader.

The [revised profile](pascal/prepare_shaders.cpp) changes the workgroup dimensions and matching dispatch counts for 12 post-processing shaders, corrects edge reads and preserves histogram coverage. No queue-wide diagnostic waits, lower ray grid or reduced effects were used in the successful profile. All 18 generated shader modules passed SPIR-V validation. The same DLL was used throughout the five successful runs. Original game executables and the previous launcher are intact.

| Session | Timed frames | Mean FPS | Ray launches | Post dispatches |
| --- | ---: | ---: | ---: | ---: |
| `237307125-37348` | 631 | 35.36 | 3,155 | 15,775 |
| `post75continuous`, capture after demo | 631 | 36.36 | 3,155 | 15,775 |
| `237409437-6420` | 631 | 36.34 | 3,155 | 15,775 |
| `237521781-33832` | 631 | 36.28 | 3,155 | 15,775 |
| `237544687-28176` | 631 | 36.17 | 3,155 | 15,775 |

The first trace grid was 480×540×2 with 1280×720 output in all five runs. The median game-reported mean was 36.28 FPS. Windows System recorded zero events matching `nvlddmkm` or IDs 41, 6008 and 4101 from 12:59:56 to 13:04:40 local time. No test locks, scheduled test tasks or game processes remained. A repeat audit rejected copies missing the correct grid, a required module or the trace count. The observed fix covers this game version, card and demo. Long play and other games still need verification.

Session `237445781-32712` used the final launcher. At present 384 vkQuake reported 1,709,120 rays, 1,047,752 blocked and 139 translated dispatches. The shadow-off control was zero for all three. Quake II RTX completed the 183-frame 640×360 regression at 72.76 FPS. Diagnostic vkQuake counters affect timing. Use the separate `rt1216-post` launcher on Family-PC with `--q2-540` for play and `--verify-540` for verification. The original `rt1216` launcher retains its 50% profile. Ignore earlier scratch DLLs in its candidate directory.

## Mesa evidence and gaps

The [driver patch](0005-compute-build.patch) and [device-side builder](command_bvh.cpp) take game-supplied KHR geometry. No game identity or terrain assumptions enter the Mesa path. The full test build passed 29/29. The subsequent 16 KiB probe change and hardware-mode rejection guards passed all 19 affected compiler, readback and recording tests. The CPU driver hash stayed unchanged. The V3DV shim also logs an empty-path device-open diagnostic during discovery. It continues to the simulated compiler target. A simulated result never counts as a board pass.

* The validated KHR probe built two triangles and three instances, including one masked instance. Eight rays returned the two expected hits and six misses. The closest-hit distance, primitive and instance IDs matched.
* In compute mode the first bottom-level builds in vkQuake and Quake II RTX contained 12,246 and 21,188 primitives respectively. Both also built top-level structures. The harness rejects native Lavapipe builder markers in these runs.
* The two Q2RTX API modes produced identical PNG hashes after 15 timed frames. Against the independent baseline 3 of 76,800 pixels differed by one channel level. The original comparison without the compute builder remains exact.
* A [separate CPU replay](pascal/replay.cmake) used 960×540 internal rendering and 1280×720 output. With the revised profile 64 of 921,600 output pixels differed by one channel level from the same driver without it. This comparison covers one early capture. The two measured tolerances are specific to these captures.

The private GPU path implements a subset of acceleration structures and inline queries. Leave `COMMAND_MESA_COMPUTE_AS` unset outside controlled tests. The builder accepts three-component 32-bit float positions, non-indexed and 16/32-bit indexed triangles, instances and AABBs. The 16-bit reader fetches aligned words, so unpadded boundary cases remain open. Updates rebuild the tree. General descriptor arrays and reindexing, geometry formats, copy, compaction, serialization, cross-queue synchronization, procedural behavior and Vulkan conformance remain open. GPU ray pipeline stages, shader groups and shader binding tables are separate work. There is no general DXR replacement. An arbitrary game can depend on any of these features.

## Earlier machine queue

See the [current Pi package and handback requirements](ordered-queue.md) and [new Windows path tracing results](compute/profile.md) before using the historical artifacts below.

* **Pi 5** stays queued until explicit graphics handback after the earlier 704 allocation failures. Online status does not release the reservation. Confirm operator 02 has released the device and check memory, locks and display health. The new package below supersedes the earlier test package for this revision. Verify the hashes and dependencies. Follow the packaged README for the 8 KiB packed probe first, then the 16 KiB KHR probe only after a clean result and a fresh readiness check. Additional driver allocations are unbounded by these sizes. Stop on memory, display or timeout faults. Never replace the desktop driver. No automatic follow-up game launch.
* **Linux GTX 1070 Ti** needs a native x86-64 NVK build on a compatible Linux/Nouveau system. Follow the [hardware probe recipe](README.md#linux-gtx-1070-ti). The Windows test used NVIDIA's driver. No OS switch was made.
* **After valid Mesa GPU readbacks** check each game's required extensions before running it. Start with vkQuake's query shadows and a disabled control. Keep the query and pipeline variants of Q2RTX separate.

## Private artifacts

All paths below are relative to the ignored `work/ray-query-1216/native` directory in Command OS. The dedicated Linux guest's build is `~/cmdrt/release`, with the same tool path as the earlier build. The CPU paired replay uses `~/cmdrt/post`. The guest was used only for offline work.

| File | SHA-256 |
| --- | --- |
| `command-rt-win64-540.tar.gz` | `3b82cfe926def8998fec4fe229e42e6018f60d67e83fe22632357cc5fa6473e8` |
| `command_pascal.dll` | `581f90e46369419979df105d28fc7a22343d42f31d4e4e1b42ae5f495cad8c9c` |
| `gtx540-results.tgz` | `adcd4c33d6d830313f0cb3c4a81b13ad06fe55922a0fe757525358d140f231dc` |
| `command-v3dv-probe-aarch64.tar.gz` | `2b7b887d9166044aec394ca439dbcf157bb58c7a220ea03a1b9dfd8b86e5f395` |
| `command-rt-cpu-aarch64.tar.gz` | `3a0a53a59b2316e1f1a5053d070f2749e6d4b5e510d64288fd15472a1cee99f2` |
| `native-evidence.tar.gz` | `30782068bd77b770e3bbf25d3459325d11bac2e9f9431d65d1ce2058af91e144` |
