# Fixed stencil references from integer expressions

Use the private baseline specified in [the comparison](../README.md).
The baseline includes the earlier reference preservation change.

NIR defines iadd, isub, ineg, iand, ior and ixor in
src/compiler/nir/nir_opcodes.py. The new cases require 32-bit operations
and proven operands. Unsigned math preserves the 32-bit result through
intermediate operations including negating INT_MIN. The caller discards
all but the low byte on export. The existing recursion bound, selector
proof, final store check and default-uniform bounds remain intact. No
new support for arbitrary branches, indirect loads or varying stencil
failure operations is assumed.

Link stencil_failure.cpp with EGL and GL using C++17.
Compile stencil_trace.cpp separately as C++17. Run these paired checks.

1. Run stencil_failure on the isolated llvmpipe software reference.
   Expect 121 rows and 30,976 pixels with zero bad rows. Check the
   renderer identity. Each draw tests both stencil and RGBA.
2. Run stencil_trace --self-test. Expect 2,900 rejections in the two
   reader modes, including an attempt to exchange the two streams.
3. With the original V3D no-device shim and only ../../gl/stencil-observer.patch
   added to 8a841925, run stencil_failure --record-only. Feed its complete
   stderr to stencil_trace --baseline. Expect 0 fixed references.
   The same stream given to stencil_trace should fail with 108 mismatches.
4. Repeat with offsets.patch and the same observer. Expect stencil_trace
   to accept 108 fixed references, 12 varying cases and 1 ordinary draw,
   with exactly 120 interleaved clears. Baseline mode must now reject.
   Additional NIR dumps require a separate diagnostic run. The reader
   recognizes the historical shim parameter and export warnings only
   at the outer boundaries of the stream.
5. Reverse the arithmetic patch, match the original identities, and retain
   the previous 519-row regression alongside this one. Remove the observer
   before any candidate comparison. No-device output proves selection
   only. It does not prove pixel correctness, fence completion, performance
   or operation on a physical GPU.

Each of three expressions uses the same two faces and eight operand pairs.
Every pair exercises stencil-fail and depth-fail REPLACE separately.
The final four active draws per face use the same stencil state while
the shader switches between a uniform, a flat triangle input, the primitive
number and the uniform again. A plain shader checks API state restoration.
