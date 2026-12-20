# Separate image and sampler bindings

A shader can name a constant array element without executing the access.
For a [partially bound set](https://docs.vulkan.org/refpages/latest/refpages/source/VkDescriptorBindingFlagBits.html)
an unused descriptor can be absent. The experimental change tests the existing
V3D 7.1 dynamic handle path separately for images and samplers. Only the
sampler change is retained. Keep this
comparison offline. The compiler test cannot establish memory lifetime or
synchronization.

## Compile and inspect

Use the [existing no-device client](../../vk/README.md). Also compile
[split.comp](../../vk/split.comp) with `glslangValidator -V --target-env vulkan1.3`,
using `-DIMAGE_SLOT=I -DFILTER_SLOT=F` for I and F independently in {0, 2}.
Write the four outputs as `spv/splitIF.spv` with the digits substituted.
The push constant gates a signed integer texture lookup. Image binding
0 and sampler binding 2 each have three entries. Binding 1 is the output.

Follow the [storage comparison](../../followup/vknext/README.md) using
`split-before`, `split-after`, [sampler.patch](sampler.patch) and the diagnostic
[observe.patch](observe.patch). Apply the latter only for recorded and revised
traces. Compile [maps.rs](../../followup/vknext/maps.rs) with Rust 2021
and run `maps RESULT_DIR split`. Save each stdout as `TAG.map` and stderr as
`TAG.code`. All four initial rows must have empty maps.

For each index pair the harness varies ordinary, update-after-bind,
partially bound and both flags independently on both bindings. The four
ordinary/update-after-bind combinations supply distinct comparison programs.
Check each side's static map independently. An ordinary binding uses
`1 << selected_index` as its mask. A dynamic binding uses zero. Only
partial samplers without update-after-bind change from static to dynamic.
The image binding keeps its previous selection.

The compiler comparison changed 16 of 64 programs. The other 48 stayed
byte-identical. Both older 32-program comparisons and 16 runtime-array
programs matched their previous results. The reader also checks reversal and
repeat, rejects swapped or truncated output and verifies that adding
the observer preserves shader code. The compiler phase issues no submissions.

## Image memory regression

The initial [image and sampler experiment](diagnostic/excluded.patch)
changed 28 programs. All 64 shader checks passed. The mock dispatches
showed that the image allocation was missing in 8 of 16 submissions.
Reversing the patch recovered every handle. The experiment is excluded
from [the series](../series.sha256).

The image's dynamic path uses QUNIFORM_DESC_ADDR for the descriptor
pool. It skips the static P0 path that records the texture allocation.
The queue's device-address list cannot supply an ordinary image allocated
without VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT. Keeping a descriptor
pool alive alone does not verify the lifetime of its contents.

## Submission check

Use an isolated guest with no /dev/dri. Apply [the client delta](diagnostic/client.patch)
to a temporary copy of ../../vk/runtime.cpp. Add the diagnostic directory
to the C++ include path for record.hpp. Apply [watch.patch](diagnostic/watch.patch)
to the matching temporary driver. Keep observe.patch out of this test.
Use the same no-device shim and SPIR-V binaries. The client submits to the
shim in the four combinations without update-after-bind, for all four
index pairs. All descriptor slots are populated. Each case binds a
separate image and output buffer without device-address allocation flags.

Build [check.rs](diagnostic/check.rs) with Rust 2021. Supply a stdout
trace path for each arm. Each complete trace must include two allocations
per job and their handles in the final compute list immediately before
the submission ioctl. Require zero exit status and unchanged QPU text
for each retained arm. The checker exits 1 on a missing image and rejects
malformed input independently.

| Starting with the preceding export | Client mode | Missing images |
| --- | --- | ---: |
| Original | `split-before` | 0/16 |
| Excluded patch alone | `split-experimental` | 8/16 |
| Reversal | `split-before` | 0/16 |
| Retained sampler change | `split-after` | 0/16 |

This covers direct compute with populated descriptors. Empty image
slots behind skipped reads, descriptor replacement after recording,
variable counts, indirect dispatch, graphics queues and hardware
synchronization remain open. Resolve live image allocations at submission
without reading invalid or unused views. Repeat the check for the existing
bindless paths before hardware tests. The observed omission does not
identify the cause of the earlier physical DeviceLost.
