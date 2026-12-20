# Mutable descriptors, stencil magnitudes and user event callbacks

Private ARM64 Linux development candidate. The Pi driver selection and
public capabilities remain unchanged. Run the [assembler](../assemble.rs)
with the [lifetime export](../lifetime/README.md) as input and the
[same assembly procedure](../README.md). Apply the resulting combined patch
once to clean Mesa. The observer patches are for separate diagnostics.

| Artifact | Identity |
| --- | --- |
| Mesa | `5040b58efe5f8b3894ef58aafa6b9ea67698f25f` |
| Lifetime input | `f43abe85e138da43e6e1cf10ec6f39de9ef59c9d4d501cf3bb0271659cdd3e35` |
| Output tree | `bb63cbc3477ee287452cfdc7f91b6c5207bd4f2b` |
| Full patch | `9359d8ca7354e15c8ae058c65fac45cd6d7304bccce75da1a1f7ab1be6e733d9` |
| Gallium | `20966b210c0fcb4087a2f3ff27d1ed9ede6ed0d02217be0055675fb43b38fbed` |
| V3DV | `51f391a1af82fb212b0a1bb612e6c9a8931cb5d423788ec84b59f2694aeb989b` |
| Rusticl | `d25819937f81363aaabb04f4a54917a0d901efa7bed78d2a9fbc07e274030d78` |

## Vulkan

[Mutable descriptors](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_mutable_descriptor_type.html)
can change active type. The shader lowering uses a concrete buffer type
while the layout retained by the job still says MUTABLE_EXT. The original
collector skipped these bindings. [Track the binding](vk/next.patch) and
read the live allocation identities when the submission is built. A sampler
rewrite can leave the previous buffer identity in the unused slot.
[Clear obsolete identities](vk/clear.patch) in the common write paths,
including template updates. Buffer replacements in mutable bindings also
clear any higher plane identities as a precaution. These cases do not
exercise a multiplanar image.

1. Copy [lifetime.cpp](../lifetime/vk/lifetime.cpp) to an empty directory.
   Apply [client.patch](vk/client.patch) there with `git apply`. Use the
   [lifetime recipe](../lifetime/README.md) for the four shaders, shim,
   observer and build flags. Preserve the QPU dumps separately from stdout.
2. Run with the private ICD and shader directory on the lifetime input.
   Then add vk/next.patch alone, repeat and run again with `--retag`.
   Retagging requires layout support for a standalone sampler. The shader
   reads slot 0 or 2. The other slot in each partially bound array switches
   from an unused live buffer to a sampler. The first write uses an ordinary
   update. The second uses a template after the first submission is idle.
3. Use both modes on the final export. Build [read.rs](vk/read.rs) with
   Rust 2021. Pass three stdout captures in order, the original without
   retagging, the intermediate with retagging, then the final with retagging.
   Repeat with the final ordinary trace as the last argument.

The initial control predicted 42 omitted input allocations from the
concrete layout. The mutable layout omitted 46 of 48. Ordinary UBO and
SSBO cases at both indices also missed their input. The corrected
control requires 12 misses each for uniform buffers, storage buffers and
uniform texel buffers and 10 for storage texel buffers. The first change
alone removed all 46 misses on the ordinary trace. All output allocations
were present in both runs.

With retagging, tracking alone retained stale handles in all 16 direct
and eight template replacements. The final export preserved the active
input and output and excluded the stale allocation in all 48 submissions
in each mode. Both modes produced identical handle traces and QPU text.
The reader rejected 288 corrupted traces per run. The 48 concrete-buffer
submissions and 32 nested draws at each of depths 1, 2 and 4 reproduced
the lifetime reference traces. All submissions went to the no-device shim.
No timing or rendering result is implied.

The M5 build verified the output twice using a private Git index. The
Rust assembler reproduced all seven plans and rejected an altered patch.
The baseline's trailing blank-line warning remains in the combined patch.

## OpenGL

The [compiler change](gl/next.patch) evaluates 32-bit integer absolute
value without signed overflow. Keep the full magnitude until subsequent
arithmetic and stencil narrowing. Follow the [stencil recipe](../lifetime/README.md)
using `--absolute` for both the client and reader. The inputs avoid
INT_MIN for the absolute operand. They cover a direct magnitude, an XOR
before magnitude and a right shift after magnitude.

Both llvmpipe 25.0.7 runs matched 184,576 pixels over 721 draws each.
The V3D observer recorded 108 wrong selections on the parent and zero
after the change. Fixed selections increased from 540 to 648. All 72
varying controls and the ordinary draw remained in the trace. The reader
rejected 17,300 mutations. These traces contain no hardware pixels.

## OpenCL

Use [clsim.cpp](../cl/clsim.cpp) with `--reentry` in the same private
Rusticl environment as [the previous probes](../lifetime/README.md).
The completion callback queries the event and registers another callback
on that same event. The client checks the requested status on success and
the negative status on failure, following the
[OpenCL callback rules](https://registry.khronos.org/OpenCL/specs/unified/refpages/man/html/clSetEventCallback.html).
It also checks invalid transitions, late callbacks, wait results and
unavailable profiling for user events.

Three runs each passed 4,096 events, 24,576 notifications and 4,096 waits.
All three 65,536-event concurrency runs reported zero duplicate completions
and zero callback disagreements. The existing blocking, dependency,
finish and callback cases also passed. Removing the stencil change restored
the prior Rusticl library byte for byte. Reapplying it reproduced the
new library. The OpenCL change in this series adds test coverage only.

These checks cover recording and host API behavior. Real Pi execution,
compute readbacks and standards conformance remain open.
