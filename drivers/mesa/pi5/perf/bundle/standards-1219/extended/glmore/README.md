# Multiplication and logical shifts in fixed stencil exports

Apply math.patch after offsets.patch in the private 68a497d comparison.
Its scope is the existing draw-wide evaluator for proven 32-bit values.
NIR imul keeps the low 32 bits. NIR ishl and ushr take the low five bits
of the shift count for a 32-bit input. See src/compiler/nir/nir_opcodes.py.
All test shaders use defined counts from 0 through 31. Signed right shifts,
wider results, unproven loads and primitive-dependent values remain outside
the new cases.

The first 120 draws retain the addition, subtraction and mask tests.
Each new shader adds 40 draws with both faces, stencil-fail and depth-fail
REPLACE operations, plus a uniform to varying to uniform transition.
The last draw restores the original plain shader. Folding the top and
bottom bytes of each product and left shift tests upper bits even though
stencil export keeps only the low byte. Right shifts of 0xffffffff by 25
and 0x80000001 by 31 must produce 127 and 1, respectively.

From ../../followup/glnext build stencil_failure.cpp with C++17, EGL and GL. Build stencil_trace.cpp
separately with C++17. Pass --math first to both programs for these tests.
Omit it for the original 121-draw modes. Retain both logs and compare the following results.

* The software reference expects 241 draws, 61,696 pixels and no bad rows.
* The trace reader's --self-test expects 5,780 rejections.
* In the V3D no-device shim, enable the same isolated stencil observer
  in each build and run the client with --record-only. The complete stderr
  stream goes to stencil_trace. Use --baseline for the original driver.
  Expect 108 fixed references there and 216 on the revised driver.
  Both streams have 963 tokens including 240 clears. Reversing the reader
  modes should produce 108 mismatches per arm and exit 1.
* Reverse the patch and compare original identities. Keep diagnostic
  observers separate from the uninstrumented driver. Neither the software
  pixels nor the shim packets establish hardware behavior.
