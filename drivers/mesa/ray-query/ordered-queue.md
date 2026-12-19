# Native Mesa spatial ordering and Pi 5 handoff

16 December 2026 · Private ARM64 development package · **Physical Pi 5 queued until explicit operator handback.** No connection, deployment or live test was made. Online status alone does not release the reservation after the earlier 704 allocation failures.

[Windows measurements and limitations](compute/lighting.md) · [Native build](README.md) · [Previous board queue](native-results.md)

## Current candidate

The [latest compute experiment](compute/lighting.md) shares a builder with this clean ARM64 candidate. It orders AABBs as well as triangles, partitions fast-trace trees using surface area and sorts exceptionally slender fast-build trees along their long axis. The order push constants include the leaf tag. Deploy the builder and shader together. All 37 offline tests passed. The two ordered CPU renders matched and the V3D shim recorded zero GPU submissions. The Windows hit-distance calculation is separate from the native V3DV NIR traversal.

The clean V3DV and Lavapipe build used Deckard Mesa `4e819fcaa252b5de6d726d714fe49602a6001f6a`. The private Mesa builder now uses the same [sorting shader](compute/spatial.cpp) and [dispatch schedule](compute/order_steps.h) as the Windows layer. They share the ordering algorithm. The generated shaders now differ because the Windows layer uses 64-byte nodes with visibility masks and Mesa keeps its 56-byte ABI. The ordering pass uses existing temporary bounds storage, a 128-invocation workgroup and 256 shared key/index entries. A native build requires both `COMMAND_MESA_COMPUTE_AS=1` and `COMMAND_MESA_ORDER=1` to opt into these operations. The installed Pi driver is unchanged.

V3DV retains the existing Mesa NIR ray query lowering and traversal. The Windows SPIR-V linker, application compatibility and GTX frame rates do not automatically carry over to the Pi. There is no demonstrated V3DV run of either path-traced game. Full pipeline support, game features, memory pressure and actual GPU performance remain open.

| Check | Evidence |
| --- | --- |
| Clean ARM64 V3DV and Lavapipe build, NVK off | All 37 CTests passed, including both hardware-only shim rejection tests for V3DV |
| V3D 7.1.7.0 no-op DRM shim | Compiled the kernel and recorded seven ordering dispatches for 257 triangles, the two KHR builds and a query dispatch. No submissions |
| Clean V3D shim matrix | 12 record-only cases at 128, 205, 256, 257, 513 and 2,049 triangles, each with fast-build and fast-trace flags |
| Clean ARM64 Lavapipe matrix | Same 12 cases executed on the CPU. All active leaves, bounds, links and the eight-ray oracle passed |
| Quake II RTX CPU integration | 15 frames on each of the query and pipeline paths with one bounce. Ordering ran on the 21,188-triangle structure. The two 320×240 output PNGs had the same SHA-256 |
| Earlier incremental ARM64 NVK build, before the shared merge change | GP104 shim compiled and recorded the same 12 cases with zero submissions. There was no Linux GPU execution |

The V3D no-op shim printed `Opening  failed: No such file or directory` during device discovery, also present on the earlier build. It then selected the V3D compiler target and recorded the commands. No display or physical device is verified. The last eight refit levels fit in one 128-thread workgroup. Each round reads the previous level before any thread replaces it. Two barriers separate rounds. The kernel reuses the centroid scratch arrays. It also expands triangle traversal bounds slightly to accommodate floating-point rounding at edges. Root and temporary bounds stay tight. For 257 triangles the previous fast-build schedule used nine preliminary dispatches to fit the unsorted tree plus six ordering dispatches. It now reduces just the root bounds and records seven dispatches in total after leaf generation. The V3D log records `event=ordered primitives=257 dispatches=7 prefit=0`. The new final pairing pass minimizes the sum of the two child surface areas for every group of four leaves on the fast-trace path. The 2,049-triangle fast-trace test now records 56 ordering dispatches and the 21,188-triangle Quake II map on the CPU renderer records 147. The original expectations of 55 and 146 failed on the first run. Those logs are preserved. Both exact count checks now include the new pass. Geometry and image checks are unchanged.

Both ordering modes skip the preliminary unsorted tree. Above 1,024 slots the fast-build path uses up to 128 partial bounds before the final root reduction. The ordered root writes bounds, the leaf offset and either packed sizes or a descriptor address. A zero `prefit` means no preliminary level ran. The initial leaf generation and separate top-level build are outside these counts. Physical performance is unknown. Measure the cost of dispatches on the board before enabling a default. No desktop driver or environment should be changed by these tests.

## Package and next test

The current clean package is `work/ray-query-1216/lighting/arm83/command-v3dv-probe-aarch64.tar.gz` in Command OS, SHA-256 `95483a26a7b2818555142abbf24890f566ae4cff73d8da7fcf83d65fd95cb727`. This replaces the candidate for future testing only. Keep the earlier artifacts. The packaged V3DV library hash is `5ce20ba8a6342b4ed37689242a5c377759b7566cd3d518b275750567ad44f348`. No install step is required.

After handback, verify ownership, display, available memory including contiguous memory, and dependency readiness. Verify the archive and extracted file hashes. Follow the package README one diagnostic at a time. Stop for allocation failures, display faults, timeouts, a mismatched device or an incorrect ray result. Recheck the board between stages.

1. Use the original private packed probe with an 8 KiB application buffer.
2. After a clean result, check native KHR builds and typed descriptors with the 16 KiB application buffer.
3. After the earlier checks pass and the operator clears the board for the next stage, use the explicit ordered-binding probe. It requests 257 triangles, validates every triangle and bound and expects two hits and six misses. The application buffer is 512 KiB. Driver memory is additional.

There is no automatic follow-up, background board job or global ICD installation. Keep live game testing separate from probe success. The current evidence is in [arm83-checks.tgz](../../../work/ray-query-1216/lighting/arm83-checks.tgz). All six package payload hashes matched on the development Mac. The query and pipeline CPU screenshots with ordering enabled both had SHA-256 `00ca074c6222a01210029574306dbebc3f49dc4eb17af0831d4efa25f75232c4`. Previous packages remain under `work/ray-query-1216/expanded/` and `work/ray-query-1216/official/`.
