# Intel Iris 5100 GPU traversal in Quake II RTX

17 December 2026 · [Previous CPU and GPU split](linux-relay.md) · [Run directory](../../../../work/ray-query-1217/mac94/linux/) · [M5 measurements](mac-sah.md)

## What the Linux Mac ran

There are two separate execution paths. On the direct path, Command HasVK on the Iris 5100 builds bottom-level and top-level structures and traverses them in a Vulkan compute probe. On the live game path, the unmodified Quake II RTX 1.8.1 executable uses the CPU Vulkan device for the main renderer. The Command Vulkan layer sends traversal to a separate HasVK process on the Iris. The CPU continues to build structures, shade, run candidate decisions, filter lighting and present images. Even a run with zero CPU traversal is a hybrid render.

### Extended run

The [60-frame test](../../../../work/ray-query-1217/mac94/linux/sixty.command) exercised five query groups over 300 dispatches with **50,052,732 GPU answers consumed and zero CPU traversal fallbacks**. Another 346,593 requests had an empty mask or null tree, giving 50,399,325 requests in total. All 18,882,854 nonempty indirect queries used Iris results. The [worker](../../../../work/ray-query-1217/mac94/linux/sixty/worker.log) evaluated 61,280,554 speculative rays over 378 batches with 246,677 candidate events. The [layer](../../../../work/ray-query-1217/mac94/linux/sixty/layer.log) reported 120 top-level builds and no errors. The [strict checker](../../../../work/ray-query-1217/mac94/linux/sixty-strict.tsv) passed.

The [game](../../../../work/ray-query-1217/mac94/linux/sixty/quake2rtx/baseq2/logs/console.log) reported **0.269 FPS** over 223.39 seconds, including startup work. The two screenshots show gameplay at [wait 12](../../../../work/ray-query-1217/mac94/linux/sixty/quake2rtx/baseq2/screenshots/quake000.png) and [wait 57](../../../../work/ray-query-1217/mac94/linux/sixty/quake2rtx/baseq2/screenshots/quake001.png). At wait 12, FLIP was [zero against the earlier hybrid run](../../../../work/ray-query-1217/mac94/linux/sixty-v-events.tsv) and [0.004212 against the CPU image](../../../../work/ray-query-1217/mac94/linux/sixty-v-cpu.tsv). No matched reference was measured at wait 57. This confirms live GPU traversal in a hybrid renderer. It is far from playable.

### Initial run

The [15-frame game run](../../../../work/ray-query-1217/mac94/linux/broad.command) used q2demo1 with one indirect bounce, caustics, 480×270 internal resolution and 640×360 output. [Game log](../../../../work/ray-query-1217/mac94/linux/broad/quake2rtx/baseq2/logs/console.log) · [Worker](../../../../work/ray-query-1217/mac94/linux/broad/worker.log) · [Layer](../../../../work/ray-query-1217/mac94/linux/broad/layer.log) · [Reconciled counters](../../../../work/ray-query-1217/mac94/linux/broad-strict.tsv)

| Pipeline | Requests | GPU answers consumed | CPU traversal | Empty mask or null tree |
| --- | ---: | ---: | ---: | ---: |
| Primary | 3,916,800 | 3,916,800 | 0 | 0 |
| Reflection and refraction | 1,196 | 1,196 | 0 | 0 |
| Direct with caustics | 3,916,800 | 3,874,801 | 0 | 41,999 |
| First indirect | 4,765,975 | 4,708,306 | 0 | 57,669 |
| Total | 12,600,771 | 12,501,103 | 0 | 99,668 |

The worker processed 15,309,256 speculative rays across 97 batches, returning 76,111 candidate events. The final shaders used GPU answers for every nonempty request. The 5,781,358 direct triangle-hit counter excludes application-confirmed candidates. The two earlier trials had [two](../../../../work/ray-query-1217/mac94/linux/events.tsv) and [four](../../../../work/ray-query-1217/mac94/linux/candidate.tsv) fallbacks. A longer hash search did not remove them. A larger candidate capacity eliminated fallbacks in this 15-frame sample. The prior implementation needed 22,473 CPU traversals in the same segment.

This was slow. The game reported **0.129 FPS** over 116.47 seconds, including a cold run. A [full-image FLIP comparison](../../../../work/ray-query-1217/mac94/linux/broad-v-events.tsv) at wait 12 was zero against the earlier two-fallback capture. Against the [older CPU reference](../../../../work/ray-query-1217/mac94/linux/broad-v-cpu.tsv) mean FLIP was 0.004212, with a 0.4071 peak. That single image does not establish playback parity.

## Direct rendering blocker

The private `COMMAND_QUERY_DEVICE_BUILD=ON` build enables a limited compute-only implementation on a Vulkan 1.2 GPU with buffer device addresses, deferred host operations and no existing acceleration structure support. Both `COMMAND_QUERY_ENABLE=1` and `COMMAND_QUERY_DEVICE_BUILD=1` are required at runtime. The implementation declines unsupported acceleration structure feature requests. It supplies only the subset needed by these compute tests. Keep it private pending broader validation.

For [rebuild verification](../../../../work/ray-query-1217/mac94/linux/rebuilt.sha256), the relay layer and GPU service shader matched byte for byte. The worker and direct probe binaries matched [after removing debug information](../../../../work/ray-query-1217/mac94/linux/text-check.sha256). Host cache tests also passed under [address and undefined-behavior sanitizers](../../../../work/ray-query-1217/mac94/sanitizer.log). A [mismatched proof buffer](../../../../work/ray-query-1217/mac94/badrelay.log) failed configuration as expected.

The [direct probe](../../../../work/ray-query-1217/mac94/linux/device.command) passed eight combinations on PCI 8086:0a2e. Each built 257 or 4,097 primitives and evaluated eight rays for mask, exact-plane, grazing and shared-edge cases. [Example output](../../../../work/ray-query-1217/mac94/linux/device/SHARED_EDGE-4097.log) · [GPU counters](../../../../work/ray-query-1217/mac94/linux/device/SHARED_EDGE-4097.layer)

The first direct client launch needed the packaged legacy runtime libraries. With those present, [Xvfb lacked DRI3](../../../../work/ray-query-1217/mac94/linux/native/run.log). A separate headless-surface diagnostic got through GPU selection and query discovery. The [unmodified client](../../../../work/ray-query-1217/mac94/linux/offscreen/quake2rtx/baseq2/logs/console.log) then failed at `vkCreateDevice` with [VK_ERROR_FEATURE_NOT_PRESENT](../../../../work/ray-query-1217/mac94/linux/offscreen/run.log) for `descriptorIndexing`. The headless substitution remains outside the shipping layer.

The [actual driver report](../../../../work/ray-query-1217/mac94/linux/offscreen/device.log) also shows no nonuniform sampled-image or storage-buffer indexing, runtime descriptor arrays or min/max sampler filtering. It advertises 128 sampled images per stage and 768 per descriptor set. The client's [requested features](../../../../work/ray-query-1216/mac89/src/src/refresh/vkpt/main.c) and [8,192 global texture slots](../../../../work/ray-query-1216/mac89/src/src/refresh/vkpt/shader/constants.h) require a separate driver solution. Do not mask these requests or raise advertised limits without implementing their semantics. A useful next direct-device test is a standalone renderer exercising divergent descriptor indexing and filtered sampling, including out-of-resident-set textures, on the same driver. Continue using the real client as the acceptance gate.

## How to verify

* Generate the compute headers with `COMMAND_QUERY_RELAY=ON`, `COMMAND_QUERY_PAIR_SLAB=ON` and the current input modules. For the worker and layer use the same generated headers, `COMMAND_QUERY_RELAY=ON`, `COMMAND_QUERY_RESIDENT=ON` and `COMMAND_QUERY_VULKAN_REPLAY=ON`. The revised headers use the `relay_events` tag. Keep the worker, service shader and front end paired. Rebuild all three on any [protocol](relay_layout.h) change. See the [previous build notes](linux-relay.md) for runtime configuration.
* The [service shader](replay_query.cpp) saves the opaque hit before each nonopaque triangle and the candidate offered to the original shader. It returns a full list only if the stream fits 15 events per request. Unsupported procedural candidates or excess events leave the request for regular CPU traversal. A transport or arena error invalidates the run.
* The [cache](relay_cache.h) validates the complete batch before publishing any answer. The [walker](walker.cpp) restores the sequence at `Proceed`, honours earlier confirmations and terminates when requested. The [gather stage](lower.cpp) suppresses external writes and can follow previously answered candidate branches. There are up to three speculative dispatches per query pipeline, a 524,288-request maximum, a 16 MiB shared event arena and a 128 MiB worker arena. Treat the front end as an experiment for trusted replayable shaders on a single queue.
* Run `check-relay run-folder 8086:a2e 5 --no-fallback` with the worker log, layer log and application return code. The checker verifies the device, aggregate and per-group counts, event transport order and use of group 5. The last argument also requires zero CPU traversal across all groups. [Rejected CPU fallback](../../../../work/ray-query-1217/mac94/linux/bad-strict.txt) · [Rejected missing worker events](../../../../work/ray-query-1217/mac94/linux/bad-event.txt) · [Host and translation tests](../../../../work/ray-query-1217/mac94/relaygen.tests)
* Preserve the existing Iris scheduling lock, cooling lock, power and temperature checks in the launch scripts. No driver install, desktop reconfiguration or physical Pi access is needed.
