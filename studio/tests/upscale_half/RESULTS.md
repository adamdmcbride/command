# Half-precision upscale shaders on the Pi 5 (R-0670)

In short: stock V3DV computed 16-bit floats one per register, so half precision was slower
(Godot's FSR 1 half path: +38 %). Command-OS patch 0039 puts two halves in one register.
With it, half FSR 1 EASU takes 124 ms against 181 for f32, and Command's EASU 63 against 97.
The pixels match the stock half output byte for byte. The graph gets `fsr1_half` as its own
timed impl. Neither compute path fits a 60 fps frame on the Pi. The fragment SGSR 1 and SGSR 2
that could fit gain nothing from half precision, and SGSR 2's picture changes, so both stay
f32. SGSR 1 gets 14 % faster with gathers instead (same picture as exact reads). The 16-bit
CTS subset passes except five float64 conversions, which come from vk14 0002, not 0039.
On kit v87 (0039 plus the CSD supergroup fix) every compute pass is 2.6–4.6x faster still and
half FSR 1 EASU is 40 ms; only bilinear fits the 4 ms upscale budget at 60 fps.

Pi 5, Command OS r26 (kernel 7.4.0-rc6-command-pi5-r26), V3D 7.1.10.2, Mesa 27.0.0-devel
git-5040b58efe. Every run under `flock ~/claude-gpu.lock` and `command-fan-max` (fan 4/4 before,
during and after; 45–55 °C). 1280x720 → 1920x1080, compute, GPU timestamps around each
dispatch, 10 timed dispatches x 5 rounds after a warm-up round, median ms. Two pictures:
`battle` (a Command match frame with HUD) and `units` (2000-unit scene).

Variants: `f32` = 32-bit; `f16` = explicit 16-bit floats (Godot's FSR 1 `A_HALF` path,
`float16_t` in Command's shaders); `mp` = the 32-bit source with `mediump` (RelaxedPrecision).

## Timings (median GPU ms, battle / units)

| shader | f32 | f16, stock V3DV | f16, V3DV + 0039 | mp |
|---|---|---|---|---|
| Godot / AMD FSR 1 EASU | 180.9 / 181.8 | 255.7 / 249.1 | **123.9 / 124.2** | (no mp variant) |
| Godot / AMD FSR 1 RCAS | 42.4 / 31.5 | 50.5 / 39.2 | 33.0 / 32.8 | |
| Command EASU | 96.0 / 97.4 | 132.6 / 134.0 | **63.1 / 62.8** | 95.9 / 97.6 |
| Command SGSR 1 | 38.7 / 27.4 | 39.2 / 28.0 | 33.2 / 27.7 | 38.9 / 27.4 |
| Command RCAS | 34.3 / 36.5 | 34.9 / 37.7 | 38.9 / 35.8 | 34.3 / 35.9 |

f32 and mp columns: stock driver. With 0039 the f32 and mp shaders compile to the same code
(same instruction counts) and time within a few percent of stock: FSR 1 EASU f32 180.9 /
183.2, Command EASU f32 97.0 / 98.5 (Command-OS `components/mesa/pi5/fp16/results/pi-*.txt`).
RCAS medians move ±5 ms between runs (its p90 is up to 10 ms above the median), so RCAS
differences under that are noise.

## Pixel error, f16 vs f32 (8-bit steps; the same with and without 0039)

| shader | battle max / mean / PSNR | units max / mean / PSNR |
|---|---|---|
| FSR 1 EASU | 19.05 / 0.046 / 65.6 dB | 11.7 / 0.082 / 58.2 dB |
| FSR 1 RCAS | 0.62 | 0.62 |
| Command EASU | 16.56 / 0.036 / 69.6 dB | 1.99 |
| Command SGSR 1 | 0.69 | 1.62 |
| Command RCAS | 0.25 | 0.37 |

mp output is byte-identical to f32: the driver ignores RelaxedPrecision. The f16 output with
0039 is byte-identical to the f16 output of the stock driver (every shader, both pictures), so
0039 changes speed only. The worst pixels are single edge pixels;
`pictures/*-crop.png` shows f32, f16 and |f16 − f32| x 32 at 4x around each worst pixel
(the HUD clock in `battle`, a unit edge in `units`). They look the same.

## Decision

- Stock V3DV: half precision is never faster and FSR 1 EASU is 38 % slower. Studio's Godot
  picks the half-precision FSR 1 pipeline whenever the device reports 16-bit floats, so on the
  Pi it runs the slow one today.
- V3DV + 0039 (Command-OS `claude/upscale-fp16`, `components/mesa/pi5/fp16`): half precision
  wins where the shader is float-heavy. FSR 1 EASU f16 124 ms against f32 181 (−32 %), Command
  EASU f16 63 against 97 (−35 %), with the same pixels as before. SGSR 1 and RCAS are
  texture-bound and stay the same in f16 (within noise), so there is no reason to switch them.
- Keep FP16 only where measured faster with the same picture: the graph decides it, per
  machine.
- These are compute dispatches. On V3DV compute with storage-image writes is 7–13x slower
  than the same work as a fragment pass (the temporal agent's numbers), so even half FSR 1 at
  124 ms is nowhere near a 16.7 ms frame. 0039 makes the compute path cheaper; it does not
  make it usable. The Pi's real candidates are the fragment passes below.

## Fragment SGSR 1 and SGSR 2 (the Pi's candidates)

The temporal agent's shaders (`claude/upscale-temporal` 37967744f, `studio/upscale/`) and its
`upchain` tool, same chains (post at 720p, then the upscale pass, 1080p rgba8 out), 9 reps,
GPU ms. Half builds (`sgsr/build.sh`): SGSR 2's upscale pass is Qualcomm's and already
declares `precision mediump float`, so `spirv-opt --convert-relaxed-to-half` turns that into
16-bit arithmetic; SGSR 1 gets a mediump copy (`sgsr/sgsr1.glsl`, positions stay highp) and
the same conversion. Pixel error is the upscale output against its f32 output, one frame.

| pass | f32 | half, stock | half, 0039 | half vs f32 pixels |
|---|---|---|---|---|
| SGSR 1 upscale pass (chain) | 8.71 (10.58) | 9.27 (11.14) | 9.16 (11.04) | max 22, mean 0.05, 46,616 px > 1 step |
| SGSR 2 upscale pass, rgba16f history (chain) | 10.09 (14.08) | 11.46 (15.45) | 10.17 (14.17) | max 78, mean 0.66, PSNR 41 dB |
| SGSR 2 upscale pass, rgba8 history (chain) | 9.73 (13.72) | 11.03 (15.02) | 9.69 (13.72) | max 78, mean 0.66, PSNR 41 dB |

Half precision does not help either fragment shader: with 0039 it only gets back to the f32
time, and SGSR 2 in half precision changes the picture visibly (78/255 at its worst pixel).
Both stay f32. Their cost is texture reads and the per-pixel overhead of 2 M fragments, not
float arithmetic.

What does help SGSR 1: its twelve green reads as five `textureGather` calls, the form
Qualcomm's `sgsr1_shader_mobile.frag` uses (Command's canvas port had them as single filtered
reads). `sgsr/sgsr1_gather.glsl`, same arithmetic, f32. Stock driver, two runs:

| SGSR 1 upscale pass | run 1 (46–49 °C) | run 2 (55–58 °C) |
|---|---|---|
| filtered reads (today) | 8.65 ms (chain 10.55) | 8.97 (11.27) |
| gathers | **7.43 (9.32)** | **7.74 (10.01)** |
| exact texelFetch reads (check) | | 9.38 (11.65) |

The gather picture is byte-identical to the exact-texelFetch build, so the gathers read the
right texels. Both differ from today's build (max 23/255, mean 0.08, 69,893 px over one
step): V3D's filtered read at a texel centre is not exactly the texel, and SGSR 1's 8/255
edge test flips at some pixels. `pictures/sgsr1-gather-crop.png` (today, gathers, |diff| x 8
at the worst pixel) looks the same. That is −1.2 ms (−14 %) for the pass, f32, any driver;
it is the temporal agent's shader, so it is offered to that lane rather than changed here.
`pictures/sgsr1-half-crop.png` and `sgsr2-half-crop.png` show the half builds' worst pixels.
The SGSR 2 test history is noise, so its picture is noise-like; the half build's differences
are spread over the whole frame, not single pixels.

## Rerun on kit v87 (0039 as 0044, plus the perf lane's CSD supergroup fix 0045/0046)

The Pi graphics session's kit `~/claude-vk14/v87` (libvulkan_broadcom sha256 21a92aef…), same
tools, one locked run under `command-fan-max` (fan 4/4, 42–45 °C). Compute, median GPU ms,
battle / units:

| shader | f32 before (stock) | f32 v87 | f16 before (0039) | f16 v87 |
|---|---|---|---|---|
| Godot FSR 1 EASU | 180.9 / 181.8 | 68.6 / 68.6 | 123.9 / 124.2 | **40.3 / 40.3** |
| Godot FSR 1 RCAS | 42.4 / 31.5 | 9.7 / 9.2 | 33.0 / 32.8 | 8.3 / 8.3 |
| Command EASU | 96.0 / 97.4 | 33.8 / 33.8 | 63.1 / 62.8 | **20.6 / 20.6** |
| Command SGSR 1 | 38.7 / 27.4 | 9.5 / 7.6 | 33.2 / 27.7 | 9.5 / 7.7 |
| Command RCAS | 34.3 / 36.5 | 8.0 / 8.0 | 38.9 / 35.8 | 7.8 / 7.8 |

mp stays equal to f32 (FSR 1 has no mp variant). The supergroup fix makes every compute pass
2.6–4.6x faster; half precision still saves 40 % on both EASUs and nothing on SGSR 1 / RCAS.
All 26 compute outputs are byte-identical to the 0039 (kit-f2) outputs, so the f16 vs f32
errors above still hold.

Fragment chains (post at 720p + upscale pass), chain ms, v87 / system driver in the same run:
bilinear 3.03 / 3.03, SGSR 1 10.56 / 10.57, SGSR 1 gather 9.32 / 9.32, SGSR 2 two-pass rgba8
13.72 / 13.71 (its upscale pass 9.73). v87 does not change fragment passes, and their
pictures are byte-identical to the system driver's and to the earlier runs.

A 60 fps frame at 720p → 1080p is 16.7 ms, and the graph gives upscaling `budget=4`:

- Fits the 4 ms budget: bilinear only (1.2 ms pass, 3.0 ms with post).
- Under 16.7 ms on its own but leaves 3–8 ms for the whole scene: SGSR 1 (gather fragment,
  7.4 ms pass; compute on v87 7.6–9.5 ms), Command RCAS (8 ms), SGSR 2 rgba8 (13.7 ms chain).
  None fits next to a rendered scene. The fastest SGSR 1 is the fragment gather build.
- Does not fit: FSR 1 (EASU + RCAS 48.6 ms in f16 on v87, 78 ms f32), Command EASU (20.6 ms f16).

## Graph lines (studio/binding/upscale_jobs.h)

```
impl fsr1_half for=upscale ours needs=forward_plus,float16
picture upscale fsr1_half score=65.3
impl fsr1_half for=upscale ours needs=float16        (scaled_jobs)
```

Why a separate impl and not "compile half where the device reports fast FP16": the device
reports `shaderFloat16` on V3DV whether or not the compiler makes it fast (stock: slower;
with 0039: faster), and no Vulkan property says "fast". A separate impl is timed like any
other and the graph keeps the faster one on each machine, with an approval that carries.
`studio/tests/upscale_half_policy.cpp` checks: no `float16` → never picked; slower → fsr1
kept; faster → fsr1_half; unapprove/fail → back to fsr1.

The picture score is fsr1's, not re-measured by `upscale_views_v1.gd`: the pixel numbers
above are the evidence it is the same picture.

Needed outside this lane (not changed here):

1. `studio/binding/command_drawing.cpp` (Codex): add `float16` to the machine's `has=` when
   `RenderingDevice::has_feature(SUPPORTS_HALF_FLOAT)`.
2. `studio/binding/adaptive_graph.h` (Codex): `Graph::upscale` maps winners to `Upscale`;
   it needs a value (or a flag on `Fsr1`) for `fsr1_half`, else an unknown winner falls to
   Fsr1 (FP32 after item 3, which is safe).
3. Godot: `godot-fsr-half.patch` (applies cleanly to godot-rt-1 9ff4d4b225; not built)
   builds both FSR 1 pipelines and picks with `rendering/scaling_3d/fsr_half_precision`
   (default true = today's behaviour). The graph would set it false for `fsr1`, true for
   `fsr1_half`.
4. The machine key should change with the driver build, so the same Pi re-times fsr1 against
   fsr1_half when the driver changes from stock (half slower) to 0039 (half faster).
   `upscale_half_policy.cpp` uses two keys for the two cases.

## Compiler change (Command-OS, claude/upscale-fp16)

`0039-v3d-half-float-pairs.patch` on Pi5-next + vk14 0001–0033: a C++ NIR pass
(`v3d_half.cpp`) pairs 16-bit float ops two-wide and the backend emits one 2x16 VF*
instruction per pair. See that folder's README. Instruction counts (no-device shim):
FSR 1 EASU f16 3540 → 2160 (f32 2584), TMU spills 122 → 39; Command EASU f16 588 → 424
(f32 496), spills 15 → 0.

Tests: lane tests T1–T4 pass, T5 identical; Mesa `nir_tests`, `qpu_disasm` and 8 other unit
tests pass (4 glcpp tests cannot start: the lane does not build `glcpp`). dEQP-VK 16-bit
subset on the Pi (`pi-cts.sh`, 1451 cases: compute float16 arithmetic/logical/conversions,
glsl precision_fp16 storage16b/32b, an eighth of graphics.float16, compute basic float16)
with the 0039 driver: 1219 Pass, 227 NotSupported, 3 Fail, 2 crashes. All five failures are
float64 <-> float16/int16 conversions: `pack_64_2x32_split` reaches the backend
(`Unknown NIR ALU inst`) or the result is wrong. They fail the same with
`V3D_HALF_PAIRS=0`, and the stock driver has no float64 (NotSupported), so they come
from vk14 0002 (fp64/int64 emulation) meeting 16-bit types, not from 0039. Not run: the same
subset on vk14 0001–0033 without 0039 (pairs off is the stand-in).

The test driver was installed only privately (`~/claude-fp16/kit-f*/`, `VK_DRIVER_FILES`);
the system driver was not touched.

## Not done or not verified

- FSR 2 was not measured: Godot's Forward+ does not start on V3DV, and the Mobile renderer has
  no FSR 2. SGSR 2 was measured as the fragment chain only (not its compute versions).
- The SGSR 2 comparison is one frame from a noise history, not a moving sequence.
- `godot-fsr-half.patch` was not built or run in Godot; the graph's `fsr1_half` line is not
  yet reachable until items 1–3 above land.
- In-game frame times were not taken; these are standalone compute dispatches.
- RelaxedPrecision (`mediump_16bit_alu`) was not turned on: mp output is today identical to
  f32, and turning it on would change pictures of shaders written for 32 bits.

## Files

- `upbench.cpp`: Vulkan compute timing and picture compare tool (`run`, `cmp`, `bmp`, `crop`).
- `shaders/fsr1_godot.comp` (Godot's FSR 1 with AMD's headers inlined),
  `shaders/command_upscale.comp` (Command's SGSR 1 / EASU / RCAS from upscale_shaders_v1.gd).
- `pi-run.sh` (all shaders, both pictures), `pi-ab.sh` (pairs on/off), `pi-cts.sh` (dEQP subset).
- `sgsr/`: half and gather builds of the temporal agent's fragment SGSR 1 / SGSR 2
  (`build.sh UPSCALE_DIR OUT`, `half.spec` for its `upchain`, `run-pi.sh`, `cmp.py`, `crop.py`).
