# Image residency, stencil references and blocking events

Private development comparison on the M5 ARM64 Linux guest. No device,
packaging, version, extension selector or boot changes. The earlier
[bindings experiment](../bindings/README.md) and its failing trace are
still separate. Keep other branches based on that export independent
until they have been combined and retested.

Use [assemble.rs](../assemble.rs) as in the [assembly guide](../README.md)
with the full bindings export as input. It selects [this series](series.sha256).
Do not stack full exports. Source-only assembly reproduced the same
patch twice, rejected a modified input and returned the temporary index
to the original Mesa tree after forward and reverse checks. The full
export inherits the b1220 blank-line warning. The three incremental
patches applied with whitespace errors enabled.

| Identity | Value |
| --- | --- |
| Mesa commit | `5040b58efe5f8b3894ef58aafa6b9ea67698f25f` |
| Input SHA-256 | `6bbe808eeb97f7645cbb6f501d019969dadcfcbfe4ff65cab6882350c04f9d95` |
| Original development tree | `4857725c8b24f67ffee4fc50cf92beeae64252f2` |
| New development tree | `5337dd7594c6eab8733c9248c53335d9ed15ecce` |
| Combined export SHA-256 | `ae7487c033375142099a5cc75be29a8a97831df89d46ef046b3d009ca6b18770` |
| Gallium SHA-256 | `d41001d45624d262410219ba60bf018c324586c7ebeb140872aae4f5f22c90f0` |
| V3DV SHA-256 | `08f15a7abbd9a694200aedfd891b8b92e79252f315c5d3ab7e5a96bf2fb256e1` |
| Rusticl SHA-256 | `a3ddae630dcc4604a11db84d6ae06ee98e111878cbb518d2f8f468aecf65111e` |

## Vulkan

The old experiment routed partially bound images through the descriptor
table. The uniform writer retained the table's buffer, but the queue
did not include the backing memory for the sampled images. That left
the shader unchanged while eight command submissions omitted an allocation.

The new candidate keeps a list of image bindings per job. Nested jobs
merge the uses and clones borrow the original list. Each image descriptor
publishes a weak allocation ID for each plane when written or copied.
The device tracks live allocations by ID. The queue takes a local snapshot
under its mutex, deduplicates handles and holds the lock through submission.
This avoids retaining a stale image view across updates or changing the
recorded job's buffer list when resubmitting it. A failed allocation
aborts collection. Unpopulated entries use ID zero. All populated entries
of a tracked binding may contribute to the list, including unused ones.

See [Vulkan descriptor binding flags](https://docs.vulkan.org/refpages/latest/refpages/source/VkDescriptorBindingFlagBits.html)
for the update and partial-binding rules. Keep this variant private.
Large arrays increase host memory use and submission work. The regression
uses ordinary tiled images with separate allocations. The legacy linear
copy path assumes a stable singleton and cannot service a late-bound array.

### Reproduce offline

Use the four split shaders and private ARM64 no-device setup from the
[previous comparison](../bindings/vksplit/README.md). Compile the original
runtime with `split-experimental` on the new driver. Compare all 64 programs
byte-for-byte against the earlier image experiment. For submission checks
apply [watch.patch](../bindings/vksplit/diagnostic/watch.patch) to the
driver only temporarily and repeat the shader comparison on stderr.

Prepare each client independently from a fresh copy of [runtime.cpp](../vk/runtime.cpp)
and the original [record.hpp](../bindings/vksplit/diagnostic/record.hpp).
Use `git apply` inside the copy, compile the C++17 client there and pass
the driver, SPV directory and `split-experimental`. Compile each listed reader
with Rust 2021 and pass it the respective stdout file.

| Client patch | Reader | Expected behavior |
| --- | --- | --- |
| [Original diagnostic](../bindings/vksplit/diagnostic/client.patch) | [check.rs](../bindings/vksplit/diagnostic/check.rs) | Image and output in 16 submissions. Reject the earlier 8 omissions. |
| [Replacement](vk/change.patch) | [submits.rs](vk/submits.rs) with `compute` | Record once, replace the image, submit, copy the original back and submit again. Current image and output only across 32 jobs. Reject 192 mutations. |
| [Holes](vk/sparse.patch) | [sparse.rs](vk/sparse.rs) | Rename the patched header to `sparse.hpp`. Four submissions with a single populated image and four with the read disabled and no images written. |
| [Indirect counts](vk/counts.patch) | [counts.rs](vk/counts.rs) | Rename the patched header to `counts.hpp`. Recompile the patched split shader. Add [observe.patch](vk/observe.patch) for the outer CPU and inner compute lists. |
| [Graphics](vk/draw-client.patch) | [submits.rs](vk/submits.rs) with `draw` | Rename the patched header to `draw.hpp`. Build [draw.cpp](vk/draw.cpp) instead of runtime.cpp and pass only the ICD and SPV directory. |

For indirect dispatch include a fresh copy of [split.comp](../vk/split.comp)
before applying the patch. Moving the image to the highest binding lets
its allocation count be zero, one or three. Four populated and four empty
cases passed. The outer operation carried the argument handle once and
the inner operation omitted it. The 16 original submissions, 32 updates
and eight holes cases all passed as well. The earlier faulty image
experiment failed the same reader in exactly eight of 16 cases.

For draw recording add [draw.patch](vk/draw.patch) to the watched driver.
Build [draw.vert](vk/draw.vert) as `drawIF.spv` with the same two index
defines as the split shaders. The vertex shader samples into a storage
buffer. Rasterization is disabled, so these are checks of submitted
memory references only. Both runs produced identical lists across
16 pipelines and 32 draws. The common reader rejected 192 altered
records for graphics and 192 for compute, including duplicate handles,
missing output, missing image and stale images.

The diagnostic patches are excluded from the driver series. No kernel
or GPU executed these submissions. Nested jobs, allocator failure,
concurrent updates and multi-plane imports still need targeted tests.
Do not infer a cause for the earlier physical device loss.

## OpenGL

The signed evaluator missed unsigned comparisons, min, max and their use
in clamps. Only the signed ordering needs a sign-bit bias. Both use full
32-bit operands until the final stencil-byte conversion.

Run [the C++ client](../followup/glnext/stencil_failure.cpp) with
`--unsigned` on the software reference. The two llvmpipe 25.0.7 runs
matched byte for byte, each with 481 draws and 123,136 correct pixels.
Use `--unsigned --record-only` on the V3D no-device stack with the
existing stencil observer. Run [the reader](../followup/glnext/stencil_trace.cpp)
on stderr with `--unsigned --baseline` for the parent or `--unsigned`
for the candidate. The latter rejects the parent at 108 positions.
Use `--unsigned --self-test` for 11,540 negative checks.

The V3D trace moved from 324 to 432 fixed references. The 48 varying
controls and one ordinary draw stayed separate. All 519 previous trace
rows still matched. The reference pixels are independent of the V3D
trace. Varying failed-sample behavior still needs hardware testing.

## OpenCL

The blocking enqueue used to publish a retained event before the queue
had finished checking dependencies. Rusticl now publishes the handle
after successful completion for blocking calls. The nonblocking path
continues to publish before queueing.

Build [clsim](../cl/clsim.cpp) as C++17 against the OpenCL loader.
Under the private Rusticl ICD and no-device shim run `--blocking-control`
on the parent and after reversal, then `--blocking-event` on the fix.
The eight cases combine read/write, same/cross queue and failed/pending
markers. Every call returned -14 and the 16 callbacks retained their
statuses. The control exposed four extra handles. The candidate exposed
zero across three repeats. The dependency, callback and finish controls
also passed. This checks error handling only. There was no device transfer
or readback.

The no-device logs include the existing DRM parameter 4096 diagnostic
and an upstream libclc warning. Keep both visible and verify the target
compiler library and physical compute results before qualification.
