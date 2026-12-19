# Live Vulkan query relay on the Linux Mac

17 December 2026 · [Evidence](../../../../work/ray-query-1217/mac93/linux/) · [CPU reference](mac-traversal.md)

The [candidate replay follow-up](linux-candidates.md) supersedes the event protocol, gather count and measurements below. The original run remains a baseline.

## Scope

The Intel Iris 5100 runs the Command traversal compute shader through Command HasVK. The game still uses the private CPU Vulkan device for shading, building trees, ray collection, denoising, UI and presentation. This measures how much real traversal can be delegated to the GPU on a machine whose physical Vulkan driver cannot run the full renderer. It does not enable the missing descriptor features in HasVK. No Vulkan driver, extension list or layer is installed system-wide.

The first [Quake II RTX run](../../../../work/ray-query-1217/mac93/linux/first.command) used an unmodified Linux client, one indirect bounce, caustics and a 640×360 window at 50% view size. Eight demo frames took 184.87 s including first-use shader compilation, or **0.043 FPS**. This is a functional test. The 56 batches included 3,679,704 speculative rays. Of 3,030,509 actual queries, 26,007 bypassed traversal because of an empty mask or null root. The final shaders used **3,004,502 GPU results** including 1,395,702 triangle hits. No query needed a CPU traversal fallback. Both logs closed normally. [Layer](../../../../work/ray-query-1217/mac93/linux/first/layer.log) · [Worker](../../../../work/ray-query-1217/mac93/linux/first/worker.log) · [Console](../../../../work/ray-query-1217/mac93/linux/first/quake2rtx/baseq2/logs/console.log) · [Frame](../../../../work/ray-query-1217/mac93/linux/first/quake2rtx/baseq2/screenshots/quake000.png) · [Cross-check](../../../../work/ray-query-1217/mac93/linux/first.tsv)

## Verification with a persistent worker

The follow-up [15-frame run](../../../../work/ray-query-1217/mac93/linux/verify.command) used 75% view size, giving a 480×270 target before workgroup padding. The worker kept its device, pipeline and allocation between batches. The gather shader could discard its unused traversal loop. This build added per-pipeline consumption counts. The CPU front end and Iris worker both exited successfully. The compiled worker kernel and the layer without debug sections [matched the rebuild](../../../../work/ray-query-1217/mac93/linux/equivalence.sha256).

| Query pipeline | Requests | GPU answers used | GPU triangle hits | CPU traversals | Bypassed |
| --- | ---: | ---: | ---: | ---: | ---: |
| Primary | 3,916,800 | 3,896,473 | 1,958,400 | 20,327 | 0 |
| Reflection and refraction | 1,196 | 1,196 | 598 | 0 | 0 |
| Direct with caustics | 3,916,800 | 3,874,801 | 927,470 | 0 | 41,999 |
| First indirect | 4,765,975 | 4,706,160 | 2,894,888 | 2,146 | 57,669 |
| Total | 12,600,771 | 12,478,630 | 5,781,356 | 22,473 | 99,668 |

The GPU handled **99.82% of queries requiring traversal** and 99.95% in the indirect pass. Including the empty requests, these shares were 99.03% and 98.74%. The worker actually processed 15,309,256 rays across 97 batches. Only exact matches consumed by the application are counted as GPU answers. [Reconciled counts](../../../../work/ray-query-1217/mac93/linux/verify.tsv) · [Worker](../../../../work/ray-query-1217/mac93/linux/verify/worker.log) · [Layer](../../../../work/ray-query-1217/mac93/linux/verify/layer.log) · [Pipeline definitions](../../../../work/ray-query-1216/mac89/src/src/refresh/vkpt/path_tracer.c)

The [game](../../../../work/ray-query-1217/mac93/linux/verify/quake2rtx/baseq2/logs/console.log) took 89.67 s for 15 frames, **0.167 FPS** versus [0.206 FPS for the earlier CPU run](../../../../work/ray-query-1217/mac92/linux/verify13/quake2rtx/baseq2/logs/console.log). Both are short runs that include startup costs. They are unsuitable for sustained performance claims. The CPU front end still shades each pixel and does extra work to gather requests. At wait 12 the full 640×360 [GPU-assisted frame](../../../../work/ray-query-1217/mac93/linux/verify/quake2rtx/baseq2/screenshots/quake000.png) compared to the [CPU frame](../../../../work/ray-query-1217/mac92/linux/verify13/quake2rtx/baseq2/screenshots/quake000.png) scored **0.004212 mean LDR FLIP**, p99 0.02856 and peak 0.40713. The only saved configuration change was the random player name. This single pair has no repeat control. [FLIP](../../../../work/ray-query-1217/mac93/linux/flip.tsv) · [Settings](../../../../work/ray-query-1217/mac93/linux/settings.diff) · [Binary hashes](../../../../work/ray-query-1217/mac93/linux/verify/selection.sha256)

## How it works

1. A [private layer build](layer.cpp) accepts one CPU Vulkan device and one queue. It stages acceleration structures in coherent scratch memory. [Packing](query_snapshot.h) replaces tree addresses with indices, including references to child structures. The worker relocates them into its own address space.
2. The [gather shader](lower.cpp) removes application writes and dead-result counter increments. It declines unsupported operations such as live atomic increments and triangle vertex fetches. Each invocation records its query or uses an earlier exact answer. A second pass can discover rays that depend on a first hit. The gather pass never executes the CPU traversal loop. Speculative paths can differ, so use only trusted, replay-safe compute modules in a private experiment.
3. [The dispatcher](relay.h) synchronizes a host thread with the CPU device at the batch boundary. The [worker](vulkan_queries.cpp) requires a single physical GPU, reuses one Vulkan device and pipeline, grows the coherent arena only as needed, waits for completion and returns hits, including facing. It communicates through a private local socket. No application address is dereferenced on the other device.
4. The [cache](relay_cache.h) lasts for one dispatch. The [final shader](walker.cpp) checks all 12 input words including the exact tree, interval, mask and flags. Hash collisions alone never result in reuse. Results requiring application candidate code and uncached rays use the regular walker. Group numbers are zero-based query pipeline creation indices. Group 31 includes later groups.

The regular build has no relay thread, socket or speculative dispatches. Keep this option off for hardware comparisons. The proof buffer supports 524,288 gathered rays per dispatch across both passes and 128 MiB of staged tree slots. The worker checks a separate 128 MiB arena bound. A transport, capacity or validation error invalidates the run. Counters are intended for short runs before 32-bit wraparound. Do not combine with independent snapshot collection or assume support for indirect command buffers, additional queues, shader side effects that cannot be replayed, or concurrent tree replacement.

## Reproduction

Use the same pinned compiler inputs as the [normal build](README.md). Configure a fresh native header build with `COMMAND_QUERY_RELAY=ON`, `COMMAND_QUERY_PAIR_SLAB=ON` and the four input modules. This also generates the validated `service.spv` kernel and `check-relay`. Native Linux can build the worker with `COMMAND_QUERY_VULKAN_REPLAY=ON`. For cross compilation, pass the generated directory as `PREPARED` to a Linux build with `COMMAND_QUERY_RELAY=ON` and `COMMAND_QUERY_RESIDENT=ON`. The pairing flag belongs on the generator. A regular proof or snapshot header set fails the ABI check.

Run the worker as `vulkan-queries --serve /private/run/requests service.spv` with only the GPU ICD selected. Give the application the CPU ICD, the private layer, `COMMAND_QUERY_ENABLE=1`, `COMMAND_QUERY_CPU_TEST=1`, `COMMAND_QUERY_PROOF=1`, `COMMAND_MESA_ORDER=1`, `COMMAND_QUERY_ZERO_MEMORY=1` and `COMMAND_QUERY_SOCKET` pointing to that socket. Use a fresh directory with mode 0700. The recorded commands include host-specific paths, the exclusive GPU lock, the cooling request, temperature and power checks, timeouts and private Xvfb display. Respect other users of the machine.

Run `check-relay run-folder 8086:a2e` on the three files `rc`, `layer.log` and `worker.log`. Append a required query pipeline number for per-pass verification. The checker reconciles submitted work and final consumption separately. It rejects an unexpected device or an incomplete run. Inspect the unmodified console and images independently. [Relay tests](../../../../work/ray-query-1217/mac93/linux/check.tests) · [Wrong GPU](../../../../work/ray-query-1217/mac93/linux/bad-gpu.txt) · [Missing group](../../../../work/ray-query-1217/mac93/linux/bad-pass.txt)
