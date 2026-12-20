# Descriptor lifetime, stencil complements and user events

Private M5 ARM64 Linux tests only. Keep the Pi hold and existing driver
selection in place. The [assembler](../assemble.rs) recognizes the full
[residency export](../resident/README.md) as input for [this series](series.sha256).
Use a clean Mesa checkout and the [existing build recipe](../README.md).
Each full export already includes its predecessors.

| Input or output | Identity |
| --- | --- |
| Mesa commit | `5040b58efe5f8b3894ef58aafa6b9ea67698f25f` |
| Prior export | `ae7487c033375142099a5cc75be29a8a97831df89d46ef046b3d009ca6b18770` |
| Output tree | `7992b1f6f577430f4cf5ec173627051f0c393244` |
| Combined patch | `f43abe85e138da43e6e1cf10ec6f39de9ef59c9d4d501cf3bb0271659cdd3e35` |
| Gallium | `b4f48395e0b6d79c363df7782eff6a73020326c527260b5759e350745642cca7` |
| V3DV | `971c9c2fe15f0e31e3dfade38d910fe66b31c5950e97f8271f6199f884054617` |
| Rusticl | `f00fa20b2e8d8f95cffd9f65f85f2ab28b18dd9ab1d81c997830dd44e4cfd7e1` |

All six assembly plans reproduced their exports. The assembler rejected
a changed lifetime patch. The full export inherits the original blank line
warning. Removing the stencil patch restored the isolated Rusticl build
`7f127626da697a37a52f127b46e085971d368b84bd0d85a484403605f539c592`.
Reapplying it reproduced the combined Rusticl library above. Gallium and
V3DV matched their respective isolated builds.

## Vulkan

A shader using a descriptor address can read a buffer through its
descriptor table. Holding that table alone can leave the backing
allocation out of the kernel submission. [The patch](vk/next.patch)
extends the image binding collector to uniform and storage buffers and
both corresponding texel buffer types. A buffer write publishes its
allocation ID into slot zero. The existing copy and queue logic handles
these IDs, so the recorded job need not keep a buffer view alive.
The collector scans all populated slots of tracked bindings. Keep the
cost of large descriptor arrays under review.

Build [lifetime.cpp](vk/lifetime.cpp) with C++17, the existing vkt-api.h,
Mesa headers and libdl. Compile [lifetime.comp](vk/lifetime.comp) with
`glslangValidator -V --target-env vulkan1.3 -DKIND=N` for N from 0 to 3
as `kindN.spv`. Use the [temporary observer](../bindings/vksplit/diagnostic/watch.patch)
on the parent and candidate independently. Use the same no-device shim
as [the split test](../bindings/vksplit/README.md) with VKT_GPU unset.
Pass the private ICD path and shader directory to the client. Keep QPU
text on stderr separate from the handle list on stdout. Compile
[verify.rs](vk/verify.rs) with Rust 2021 and pass both stdout files
in parent then candidate order.

The client checks slots 0 and 2, ordinary and partially bound arrays,
each with and without update-after-bind. It binds the output separately.
For update-after-bind, wait for the first submission, replace the input
through a descriptor update template, and resubmit the same recording.
The two inputs remain allocated so stale references are observable.

The first reader assumed all ordinary bindings worked on the parent.
It stopped when both ordinary uniform texel cases omitted the allocation.
The revised reader requires the exact control pattern below and rejects
any omission, stale input, zero or duplicate handle on the candidate.

| Missing input by type | Ordinary | Update after bind | Partial | Both |
| --- | ---: | ---: | ---: | ---: |
| Uniform buffer | 0 | 4 | 2 | 4 |
| Storage buffer | 0 | 4 | 2 | 4 |
| Uniform texel buffer | 2 | 4 | 2 | 4 |
| Storage texel buffer | 0 | 4 | 2 | 4 |

The original omitted 42 of 48 inputs. The candidate retained all 48,
with no stale input. The QPU listings were identical. The reader refused
288 corrupted lists. The same comparisons passed on reversal and replay.

For nested graphics prepare the [draw client](../resident/README.md)
through the rename to draw.hpp, then apply [nested.patch](vk/nested.patch)
to draw.cpp and draw.hpp. Build once for each DRAW_SECONDARY_DEPTH
of 1, 2 and 4. Use the draw and allocation observers from that recipe
and run [submits.rs](../resident/vk/submits.rs) with `draw` on each log.
Deeper cases require nested command buffer support. The image replacement
checks passed 32 submissions per depth with 192 altered traces rejected
per depth. These tests observe the handle list passed to the DRM shim.
They provide no GPU output or execution timings.

## OpenGL

[The evaluator](gl/next.patch) now computes the full 32-bit integer
complement before any later shift or stencil-byte conversion. It still
rejects nonuniform sources and boolean-width operands. The test covers
`~x`, `~(x | y)` and `(~x) >> y`, including shifts of 0, 24, 25 and 31.

Use [the C++ client](../followup/glnext/stencil_failure.cpp) with
`--complement` on llvmpipe 25.0.7. Both software runs matched 153,856
pixels across 601 draws. Add `--record-only` for the V3D shim with the
[diagnostic observer](../gl/stencil-observer.patch). Read stderr with
[the checker](../followup/glnext/stencil_trace.cpp) and `--complement`.
The parent mismatched at 108 draws and matched its own `--baseline`
expectations. Fixed references rose from 432 to 540, with 60 varying
controls and one ordinary draw. The prior 519-row test passed.
`--complement --self-test` rejected 14,420 malformed traces. Actual
failed-sample pixel behavior still needs the Pi.

## OpenCL

[Rusticl](cl/next.patch) now checks and publishes completion under the
same event lock. The existing status path releases the lock for callbacks.
This enforces the [single successful transition](https://registry.khronos.org/OpenCL/specs/unified/refpages/man/html/clSetUserEventStatus.html)
when two threads compete to complete one user event.

Build [clsim.cpp](../cl/clsim.cpp) with C++17, pthreads and the OpenCL
loader. Use the private Rusticl ICD and no-device setup in [the original
guide](../cl/README.md). Run `--race-control` on the parent and after
reversal, then `--race-event` on the fix. The control requires at least
one duplicate success. Failure to reproduce is inconclusive. The fixed
case requires one success and one CL_INVALID_OPERATION for each event,
matching callback, queried status, wait behavior and late setter rejection.

The first control at both 8,192 and 65,536 events observed no collision.
Both test batches therefore retain a nonzero exit. The byte-identical
restored driver reproduced one double completion in the smaller batch
and three in the larger one. In all four cases the callback disagreed
with the later event query. Three repetitions per batch on the fixed
driver saw no duplicate completion or callback mismatch. The combined
driver also passed three runs of 65,536 events and the blocking,
dependency, finish and callback regressions. A finite stress run cannot
exclude every interleaving.

These are host API tests with no compute readback. Preserve the previous
shim parameter 4096, no-device export and libclc diagnostics. Validate
the real target libraries and GPU results separately. No conformance or
public version claim follows from these comparisons.
