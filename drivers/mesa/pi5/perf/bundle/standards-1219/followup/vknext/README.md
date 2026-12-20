# Partially bound storage arrays

Build ../../vk/runtime.cpp and its shader variants as described in
[the array regression](../../vk/README.md). The original control and
fixed modes still compare sized and runtime arrays. Use partial-before
and partial-after for this test on the isolated ARM64 V3D shim.

A partially bound array can contain descriptors that the application
did not populate. Reserving all three record-time texture slots creates
a dependency on unselected entries. Route these storage images and
storage texel buffers through V3DV's existing dynamic handle path on
the supported device. Leave the binding flags and limits unchanged.

Run both versions without instrumentation, then with observe.patch.
The observer reports static texture-map entries after lowering. It
does not change the candidate. Save stdout as TAG.map and stderr as
TAG.code. Capture the following tags using the exact same shaders.

| Tag | Mode | Partial fix | Observer |
| --- | --- | --- | --- |
| baseline | partial-before | off | off |
| recorded | partial-before | off | on |
| revised | partial-after | on | on |
| clean | partial-after | on | off |
| reverse | partial-before | off | off |
| repeated | partial-after | on | off |

Compile maps.rs with Rust 2021 and pass the directory containing the
captures. Compile with --test as well. Check the four setup entries
before PARTIAL_BEGIN separately from the eight groups of four test
pipelines. Each group covers ordinary, update-after-bind, partially
bound and both flags in that order. Recheck the original fixed mode
before and after. Keep the observer out of the exported driver.

This checks shader generation and map selection only. Queue execution,
views of actual images, texel-buffer results, memory lifetimes and
reset recovery all require separate testing. The previous DeviceLost
has no confirmed connection to this change.
