# Stencil conversions and host queue validation

This private experiment starts with the [mutable descriptor export](../mutable/README.md).
It leaves Vulkan, the package selection and the installed drivers unchanged.
Use the [parent assembler](../README.md#assembly) with the mutable combined
patch as its second argument. The two rows in series.sha256 apply in order.

| Artifact | Digest or Git tree |
| --- | --- |
| Input patch | `9359d8ca7354e15c8ae058c65fac45cd6d7304bccce75da1a1f7ab1be6e733d9` |
| Input tree | `bb63cbc3477ee287452cfdc7f91b6c5207bd4f2b` |
| Output patch | `f76ce110d637944e43c8549c8f1379b4e19c506454c213c96bbd1e029e8b20b6` |
| Output tree | `2da6f6c71e1fc8e0ba1822c5b56c1bdb50e608eb` |

The M5 rebuild reproduced the full patch, restored the original Mesa tree
and rejected a modified queue patch.

## Offline ARM64 tests

The stencil evaluator can now use a proven one-bit predicate converted
to a 32-bit word. The Boolean test in gl/client.cpp and gl/reader.cpp
uses the stencil observer and the record-only DRM shim. Before the change
108 expectations failed. After it all 721 rows matched, including 648
constant cases and 72 varying controls. The earlier 519-row trace
also matched. The reader rejected 17,300 synthetic mutations. Reversing
the changes restored the parent driver and a second build reproduced
the changed driver. This run checked no hardware pixels.

Rusticl rejects device queues in clFlush and clFinish. The implicit
flush in clReleaseCommandQueue still works with both types of queue.
In the shim, cl/clsim.cpp reproduced erroneous acceptance on the parent
and after reversal. All three corrected runs returned -36 on device
queues, with success on host queues. Each run covered four queues,
eight flushes, eight finishes and eight releases. Five finish and eight
blocking-event controls passed. No hardware readback was attempted.

## Physical client sources

The [stencil client](physical-gl/README.md) and the
[compute client](physical-cl/README.md) each produced identical binaries
across two Linux ARM64 builds. The stencil controls checked 364 phases
and refused 3,640 bad samples. The Rust receipt reader rejected 3,896
synthetic transcripts. The compute client exited 64 with no DRM device.
These offline results do not qualify the physical device, runtime
dependencies, advertised feature levels or default driver selection.
