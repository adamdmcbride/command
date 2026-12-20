# Pi 5 Mesa arithmetic, sampled descriptors and event callbacks

This private comparison starts with the exported patch from
[the earlier build](../followup/README.md). Keep that input intact.
The selected OS package, driver defaults and capability flags are unchanged.

## Reproduction

Build ../assemble.rs with rustc --edition=2021. Supply a local Mesa
repository containing 5040b58efe5f8b3894ef58aafa6b9ea67698f25f, the
earlier exported patch, the components/mesa/pi5 directory, and a fresh
output directory. The patch digest selects [this series](series.sha256).
No diagnostic observer is included. Use a private tree and the same
compiler toolchain when comparing binary hashes.

| Identity | Expected value |
| --- | --- |
| Prior full patch SHA-256 | `bdf3de10bd1847a3e144836084ce0498528a5bf6add087ad035de2b7faf7d7cf` |
| Prior tree | `2f11e2aa0a1cdd722032d8972a3132bc3f67400f` |
| Revised tree | `ff89281e4f5bb5e347062c7b236b433aea6b5869` |
| Revised full patch SHA-256 | `95da6a7968eb3644fe5f1ce698d5ab3128652a20c11b5ee96c45d79770199a12` |
| Original tree after reversal | `966a7e2b2749fb526dcb15ecf857e0d697ad181e` |

## M5 results

All driver comparisons used a private Linux ARM64 guest without a DRM
device. The recorded shader commands do not provide GPU readback.

* [OpenGL](glmore/README.md) selected 216 fixed stencil references
  across 241 draws, up from 108. The 24 varying inputs and plain shader
  followed the expected paths. The older 519-draw regression passed.
  The new trace reader rejected 5,780 mutations. The independent
  llvmpipe reference matched all 61,696 pixels twice.
* [Vulkan](vkmore/README.md) changed eight partially bound programs
  and kept the other 24 identical. Constant slots 0 and 2 previously
  used one static texture entry. Both now use the same descriptor
  lookup as the update-after-bind control. The previous 32 partially
  bound storage test programs and 16 ordinary runtime-array programs
  were identical to their earlier results. No queue submission.
* [OpenCL](clmore/README.md) produced seven single deliveries.
  Late callbacks for failed events changed from zero to −77 and −5,
  respectively. Successful delivery and earlier registrations were
  unchanged. The blocking write and clFinish on the failed queue
  continued to return −5. The driver did not complete a hardware kernel.

The shim still reports unknown DRM parameter 4096 and failed exports.
The callback test requires the export error. The SDK uses upstream
libclc 0.2.0 and warns that the Mesa variant is missing. Do not infer
kernel correctness from callback delivery. Retain the inherited patch
warning about a blank line at the end of a file.

## Combined build and rollback

The assembler reproduced all three source plans and their reversals.
The exported patch rebuilt with the following ARM64 identities.

| Library | SHA-256 |
| --- | --- |
| Gallium | `aab82ec2265bacc148d7a81a91ced6e40f521a4fc16321755f915882dcd5864c` |
| V3DV | `6b5ea77647858f96623c880d58cfe1b8e02495788e253d57391ff91696d9a772` |
| Rusticl | `306122ff9d012e1cca8f7e15558c10c710d67b331ae31191724d52dddbfaceea` |

The combined GL and Vulkan drivers matched the isolated builds.
GL preserved the original 121-draw trace. All 12 simulated Vulkan
import failures passed. Rusticl matched the incremental three-patch
build. Three callback reruns produced identical logs. The five finish
errors, three failed events and nine packet captures matched the prior
expectations. Removing instrumentation restored all three binaries.

## Before physical testing

The historical DeviceLost and incomplete recovery check remain open.
Keep all Pi work with the coordinator and operator 02. After an explicit
release, first check successful device fences and exact kernel output,
stencil and color readback, and enabled versus skipped descriptor reads.
Check for resets and verify cleanup after each test. Full conformance is
deferred until the port is stable.
