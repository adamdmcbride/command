# Pi 5 V3DV: half-precision floats in 2x16 pairs (claude/upscale-fp16)

Owner request R-0670 (half-precision upscale shaders on the Pi 5). This lane owns the V3D
compiler's 16-bit float work for the Vulkan lane; it is stacked on the Vulkan 1.4 lane and
meant to be taken into it.

## Stack

Clean Mesa `5040b58efe` + `../next/Pi5-next.patch` (sha256 d9fc6f7a…, checked strictly) +
`../vk14/patches` 0001–0033 as committed on `claude/pi5-vk14` @ e05f1ce + `patches/0039-v3d-half-float-pairs.patch`.
`series` lists the order. The number 0039 leaves room for 0034–0038, which the Vulkan lane
had built on the M5 (v59) but not committed when this was made.

## What upstream already has, and what was missing

Upstream V3DV already exposes `shaderFloat16`, `shaderInt8`, `shaderInt16`,
`storageBuffer16BitAccess`, `uniformAndStorageBuffer16BitAccess` and `storagePushConstant16`
on V3D 7.1 (`v3dv_device.c`, `ver >= 71`; `storageInputOutput16` false). The compiler keeps
fadd/fsub/fmul/fmin/fmax/fneg/fabs 16-bit and emits them as the 2x16 VF* instructions, but with
one value per register: every 16-bit vector is scalarised, so a half-precision shader does the
same number of float operations as the 32-bit one, plus conversions, `vfabs` instructions (the
32-bit abs is a free input unpack) and more register pressure. Measured on the Pi, half-precision
FSR 1 EASU was 38 % slower than 32-bit. Godot picks the FSR 1 half-precision pipeline whenever
the device has these features, so Studio's FSR 1 on the Pi paid that cost.

## 0039: two halves in one register

New C++ file `src/broadcom/compiler/v3d_half.cpp` (+ `v3d_half.h`), small hooks in `vir.c`,
`v3d_compiler.h`, `nir_to_vir.c`, `meson.build`:

- `v3d_nir_pair_half` (V3D 7.1 only, after the late algebraic loop): `nir_opt_vectorize` at
  width 2 over the pairable 16-bit ops (fadd, fsub, fmul, fmin, fmax, fneg, fabs, and
  f2f16/f2f16_rtne from 32 bits), then copy propagation and DCE.
- `ntq_emit_alu_half_pair`: a 2-wide 16-bit op becomes one VFADD/VFSUB/VFMUL/VFMIN/VFMAX/VFNEG/
  VFABS (or VFPACK for the conversion) on a packed register. Operand swizzles use the A-input
  unpacks (REPLICATE_L/H_16, SWAP_16); the B input, which has no unpack, is materialised with
  VPACK/ROR/SHR. Commutative ops swap operands so the swizzled one is A. Constants become one
  packed uniform. The pair is recorded so later pairs read it directly; scalar users get `.x`
  as the low half and `.y` through one SHR.
- `ntq_read_half_pair_high`: a scalar float instruction whose first operand is `.y` of a pair
  reads the pair with the H (or REPLICATE_H_16) unpack, so the SHR goes dead.
- `V3D_HALF_PAIRS=0` turns it off (for A/B runs).

No 32-bit shader changes: every 32-bit and RelaxedPrecision variant compiles to the same
instruction count with and without the patch, and the Pi output pictures are byte-identical.

## Results

M5 (no-device shim, `results/m5-f1-f2.txt`), instructions / TMU spills, pairs on vs off:

| shader (half precision) | off | on |
|---|---|---|
| Godot FSR 1 EASU | 3540 / 122 | 2160 / 39 (32-bit: 2584 / 114) |
| Command EASU | 588 / 15 | 424 / 0 (32-bit: 496 / 13) |
| Command RCAS | 158 | 146 (32-bit: 152) |
| Command SGSR 1 | 278 | 271 (32-bit: 271) |

Lane tests T1–T4 pass, T5 identical (`results/m5-f1-f2.txt`). Mesa unit tests
(`meson test --suite broadcom --suite compiler --suite nir`): 10 OK including `nir_tests` and
`qpu_disasm`; the 4 glcpp tests fail because the `glcpp` program is not built by this lane's
targets (the test cannot start it), not because of this patch, which does not touch glcpp.

Pi 5 (Command OS r26, flock + command-fan-max, fan 4/4), 1280x720 → 1920x1080 compute, median
GPU ms battle / units picture (`results/pi-system.txt`, `pi-f2-pairs.txt`):

| shader | f32 | f16 stock | f16 + 0039 |
|---|---|---|---|
| Godot FSR 1 EASU | 180.9 / 181.8 | 255.7 / 249.1 | 123.9 / 124.2 |
| Command EASU | 96.0 / 97.4 | 132.6 / 134.0 | 63.1 / 62.8 |
| Command SGSR 1 | 38.7 / 27.4 | 39.2 / 28.0 | 33.2 / 27.7 |
| RCAS (FSR 1 / Command) | 42.4 / 34.3 (battle) | 50.5 / 34.9 | 33.0 / 38.9 |

Every output picture with 0039 (f32 and f16, all shaders, both pictures) is byte-identical to
the stock driver's. `pi-f1-*.txt`: the first version (pairs only) and its V3D_HALF_PAIRS=0
control.

dEQP-VK 16-bit subset on the Pi with 0039 (`results/pi-cts.txt`, 1451 cases): 1219 Pass,
227 NotSupported, 3 Fail, 2 crashes. All five are float64 <-> 16-bit conversions
(`compute.fconvert.float64_to_float16[_no_storage]` crash with `Unknown NIR ALU inst:
pack_64_2x32_split`; `fconvert.float16_to_float64[_no_storage]` and
`convertstof.int16_to_float64` give wrong results). They fail the same with
`V3D_HALF_PAIRS=0`; the stock driver reports no float64. For the Vulkan lane: 0002's fp64
lowering does not cover conversions to and from 16-bit types. Pictures and the graph side: Command-Engine branch
`claude/upscale-fp16`, `studio/tests/upscale_half/RESULTS.md`.

Kit v87 (the Pi graphics session's build with 0039 as 0044 plus 0045/0046, `results/pi-v87.txt`):
half FSR 1 EASU 40.3 ms (f32 68.6), Command EASU 20.6 (f32 33.8), Command SGSR 1 9.5 / 7.6,
RCAS 8. All 26 compute outputs byte-identical to the 0039 kit; fragment chains unchanged
(bilinear 3.03, SGSR 1 10.56, SGSR 1 gather 9.32, SGSR 2 rgba8 13.72 ms).

## Overlap

0039 edits `src/broadcom/compiler/{vir.c,nir_to_vir.c,v3d_compiler.h,meson.build}` at
three small hook points (pass call after the late-algebraic loop; `half_pairs` table next to
`def_ht`; first lines of `ntq_emit_alu` and the store at its end). `claude/pi5-gl46`
(register allocator, spills) and `claude/pi5-hw` (TCS/TES) also edit this directory; the hooks
avoid `vir_register_allocate.c` and the TCS/TES paths, so conflicts should be context-only.

## Build

On the M5 host: copy this folder to `~/Developer/command-build/command-os/work/claude-fp16/`,
put `../vk14/patches/0001`–`0033` beside 0039 in its `patches/`, and add `kit-in/` (the upscale SPIR-V from the Command-Engine branch, `upbench.cpp`, `in.half`),
then `bash scripts/run-m5.sh RUN`. It uses `../vk14`'s M5 folder (`claude-vk14`) for
Pi5-next.patch and `tests.sh`, and the build lane `gl27-claude-fp16`.
