# Signed stencil selection

[select.patch](select.patch) extends the existing per-draw evaluator with
signed comparisons, min/max and arithmetic right shift. Sign-bit inversion
maps signed order to unsigned order. Complementing a negative input and the
logical shift result implements sign fill without shifting a signed value.
The client uses floor division as an independent reference. The proof still
requires draw-wide operands and retains the recursive depth bound.

Build both C++17 programs as in [the shift tests](../../extended/glmore/README.md).
Pass `--select` first on both programs. This adds 120 draws to `--math`,
testing both orderings, equality, the sign boundary, and high bytes folded
into the reference. The last draw restores ordinary state.

On M5, llvmpipe passed all 92,416 pixels twice. The private V3D shim recorded
361 draws and 360 clears per arm. Compare complete stderr from the observed
driver with `stencil_trace --select --baseline` before applying the patch
and `stencil_trace --select` afterward. Both arms had 1,443 tokens. The
fixed references increased from 216 to 324 with the same 36 varying inputs
and one ordinary draw. The self-test rejected 8,660 alterations. The older
519-draw observer also passed. This checks the selected state. V3D pixel
results still need independent hardware verification.
