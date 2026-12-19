# Pi5-next: speed branch + SPIR-V + clip + two crash fixes (Dec 18)

`Pi5-next.patch` applies to clean Mesa `5040b58efe` with
`git apply --whitespace=error-all`, in place of `Pi5-combined.patch`. It is
`../speed/Pi5-speed.patch` plus `next.patch`, which stacks:

1. **`ingest`** (Codex `native18`, `../spirv/ingest2.patch`): turns on
   `GL_ARB_gl_spirv` and `GL_ARB_spirv_extensions`, plus a Mesa fix:
   `GL_NUM_SPIR_V_EXTENSIONS` always read 0 because the state tracker fills
   `supported[]` but never sets `count` (`../spirv/spirv-count.patch`).
2. **`clip`** (Codex `patchio46`): clip-distance addressing for packed
   outputs, with a cast added to clear three sign-compare warnings.
3. **`tcsclip.patch`** (new): separately linked programs with a TCS or TES
   that use `gl_ClipDistance` crashed in `nir_unlower_io_to_vars` (NULL
   variable, SIGSEGV at 0x20; this was check T3c, Codex's open item). The GLSL
   linker records clip/cull array sizes only for VS, TES and GS outputs, so a
   TCS (and the per-vertex inputs of TCS, TES and GS) reports size 0. The
   size is now taken from every clip/cull access in the shader, counting all
   components of vector accesses. Two earlier versions were wrong and were
   caught on the Pi GPU: taking the size from one access (36 of 252 draws
   wrong), then counting each access as one element (18 wrong: a TES reads
   all four distances in one vec4 load, so clip[1..3] folded to 0). This
   version's TES code reads .y/.z/.w on the M5, and on the Pi GPU all 252
   draws are correct (wrong=0, both runs identical, the same sequence as
   Codex's llvmpipe reference; `pi-results/stage-*.out`).
4. **`flrp64.patch`** (new): `mix()` on doubles aborted the compiler
   (`Unknown NIR ALU inst: pack_64_2x32_split`) because the soft-FP64 options
   never asked for 64-bit `flrp` lowering and the FP64 library has no
   software `flrp`. Found on the Pi as the 4 crashes in
   `KHR-GL40.gpu_shader_fp64.builtin.mix_*` with Codex's driver; reproduced
   and fixed on the M5 (`../scripts/fp64/`).

Still GL 4.0 core and ES 3.2 (`next.caps`); the SPIR-V extensions are the
only capability change.

## M5 checks (no GPU, `m5-checks.txt`)

Build GL `58bca1ec`, Vulkan `ef92b30f`; the same 9 warnings as Pi5-combined.
T1, T2, T3a, T3b, T4 pass; **T3c now passes**, matching Codex's llvmpipe
reference sequence (252 draws; offline, no pixels); T5 clip probe identical across runs and
`clipsem` passes 3392 records; all six double `mix` forms compile.

## Pi checks

`stage-gpu.cpp` is Codex's separate-stage test with its pixel checks run on
the real V3D. Pi results: see `../README.md`.

## Pi GPU results for this build (2026-12-18, Command OS r26)

- stage-gpu (separate-stage programs, clip widths 1/4/5/8): `END draws=252
  pixels=252 wrong=0`, twice, identical. The two earlier fixes gave 36 and 18
  wrong; the Pi5/combined drivers crash (SIGSEGV) at clip(1).
- spirv-gpu (GL_ARB_gl_spirv): `PASS mode=gpu`.
- Not re-run on this build: the glcts/deqp lists. The full conformance run
  waits until all lanes are done.
