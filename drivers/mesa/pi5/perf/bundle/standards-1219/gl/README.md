# Stencil export and failure operations

The earlier g87 report covered 463 of 480 stencil operations. The old
gl46/tests/probe.c skipped full comparisons for 17 depth-fail replacements.
Its expected values and the old compiler both saturated the signed shader
reference. This made that probe unsuitable for deciding correctness.

[ARB_shader_stencil_export, issue 5](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_shader_stencil_export.txt)
requires discarding higher bits. With eight stencil bits, 300 becomes
44 and −5 becomes 251. This applies before masking and comparing and
also to stencil writes. The rule is different from setting the API
reference with glStencilFunc. The new reference compares every row.
After correcting the arithmetic, 19 of the original 480 rows pass stencil,
fail depth and select REPLACE.

## Candidate

Use the exact 793607694ea GL series or the corresponding integrated source.
Apply 0080-stencil-fixed-reference.patch, byte-offset.patch,
export-bits.patch and preserve.patch in order. The optional stencil-observer.patch goes last.
Reverse in opposite order. This directory contains no public cap or
version changes.

When stencil failure can update a value, the driver attempts to prove that
the one final exported reference is invariant for the draw. The proof
accepts integer literals, static default-uniform loads and selected arms of
bounded equality/inequality tests. A varying arm that is actually selected
retains 0070. Uniform values are checked against enabled user buffer 0 with
no resource or nonzero offset. The shader already went through
v3d_nir_lower_uniform_offset_to_bytes. Literal index shifts by 4 and folded
byte offsets are both handled, and vector channels use four bytes each.
A 1-bit NIR constant is read with nir_scalar_as_uint, whose implementation
uses value.b. The driver reevaluates before its dirty-state return. A route
change dirties the shader and stencil state. A reference-only change dirties
the packet and reuses the compiled variant. Both faces use the truncated
reference and original hardware compare/ops. This variant omits the raw
stencil TLB store while keeping late Z. The driver never changes the API
reference itself.

Genuinely varying sfail updates, varying zfail REPLACE, unsupported control
flow and general arithmetic remain open. There is no claim that 0070
implements these correctly. The test includes varying draws in the
already-supported depth-pass path as controls. It does not qualify those
unsupported failure paths.

## Targeted checks

Build the two C++17 clients in the normal isolated Linux SDK. Link
stencil_failure.cpp with EGL and GL. Run stencil_failure --record-only with
the observer driver and no-device shim. Pipe its saved stderr to
stencil_trace. The expected trace has 519 marked draws and 518 internal clear draws.
The reader requires exactly one observation per draw, checks each clear
between draws and rejects missing or reordered markers. Expect 64 fixed selections,
including 30 original rows configured with depth-fail REPLACE and 34
targeted rows. Four changing primitive/flat selectors exercise varying
fallbacks. A final plain shader restores the API state. The observer reports
the encoded selection (reference + 1 or zero), compiled shader face bits
and front/back reference fields before packing. The reader handles retained
state when neither packet is reissued. Use stencil_trace --expected to
print the canonical expected state with redundant writes materialized.
A shim trace establishes no pixel result.

Without --record-only the client reads the stencil byte and green channel
at all 256 pixels for every row. Require 132,864 checked pixels and
zero bad rows. The uncorrected clamping model produced 78 wrong rows
against the independent Mesa 25.0.7 llvmpipe reference on the M5.

## Link-time regression

An intermediate build using export-bits.patch still emitted 64 incorrect
selections. It had a valid 16-byte fragment uniform buffer but the linked
shader only loaded the selector. The linker had moved the inner conditional
to the vertex stage, leaving a flat input where the reference was needed.
The recorder included every clear separately, so changing how the records
were counted did not resolve the mismatch.

preserve.patch gives Gallium V3D an option to keep expressions in the
fragment stage when that stage stores a stencil export. The link pass
checks the actual stores. It skips backward motion for this shader pair
while retaining forward propagation, compaction and the later passes.
This can increase fragment cost for other outputs in the same shader.
The other drivers leave the option unset. Test with a fresh shader cache.
