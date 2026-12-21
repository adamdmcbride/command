# Checkerboard reconstruction prototype

A standalone test of checkerboard reconstruction. Each frame shades half of the 1080p
pixels (checkerboard or alternating columns). One fragment pass fills the other half
from the previous output, using motion and depth.

Keep this directory beside `../next/checkerboard/` when copying the test.
That directory supplies all shaders and headers, including the shared Vulkan
runner in `resolve_gpu.h`. The local entry point keeps the original checkerboard
timing labels. Run `./run.sh` here as before.

| File | What |
| --- | --- |
| `checker_resolve.frag` | The resolve: GLSL 450, Vulkan, one full-screen fragment pass |
| `resolve_ref.h` | The same resolve on the CPU, step for step: change both together |
| `scene.h` | A synthetic RTS scene: tilted textured ground, 1 px roads, rocks, 48 moving units, camera pans. Gives colour, linear depth and motion. |
| `cb_test.cpp` | Checks the CPU resolve against a full 1080p render (PSNR) and against 720p and 764p upscales |
| `vk_resolve.cpp` | Runs the shader on a Vulkan device, compares it with the CPU resolve on the same half-float inputs, and times it beside a bilinear 720p → 1080p pass |
| `upscale_bilinear.frag`, `fullscreen.vert` | The timing comparison pass and the full-screen triangle |
| `run.sh` | Build and run: `./run.sh cpu`, `./run.sh gpu [passes]`, `./run.sh all` |

Inputs to the shader: `cur` (W/2 x H, rgb + linear depth in alpha; pixel (x, y)
is texel (x >> 1, y) when shaded this frame), `cur_motion` (W/2 x H, output pixels,
previous = current + motion), `prev` (W x H, last output, rgb + depth). The output
has the same layout as `prev`. Push constants select the pattern, the frame parity
and the history filter (bilinear or Catmull-Rom).

## Running

```
./run.sh cpu                     # any machine with a C++20 compiler
GLSLANG=... VK_INCLUDE=... VK_LOADER=... ./run.sh gpu 300
```

The GPU part needs `glslang` (or `glslangValidator`), the Vulkan headers and a
loader. It loads the loader at run time, so on the Pi and the Iris laptop the system
`libvulkan.so.1` is enough. Take the machine's GPU turn or lock before timing, and
follow its fan rules.

Verdict lines: `CHECKERBOARD PASS` means the still scene converges exactly and the
checkerboard beats every low-resolution upscale in every sequence. `VK_RESOLVE PASS`
means the GPU output matches the CPU within 50 dB PSNR. It also requires fewer than
0.1 % of pixels off by more than 2/255, and the same for depth.

## Results so far (2026-12-19)

CPU (`cb_test`, the same on this Mac and on the M5), PSNR dB against a 1080p
render, frames 4–23:

| | still | units | pan 0.5 | pan 4 | pan 16 |
| --- | --- | --- | --- | --- | --- |
| checkerboard | 99 (exact) | 41.12 | 33.29 | 36.04 | 33.94 |
| columns | 99 (exact) | 39.15 | 33.42 | 35.00 | 33.75 |
| 720p bilinear | 27.48 | 27.46 | 27.31 | 27.39 | 27.42 |
| 720p Catmull-Rom | 28.89 | 28.87 | 28.60 | 28.74 | 28.73 |
| 764p Catmull-Rom (same pixel count) | 29.48 | 29.46 | 29.19 | 29.28 | 29.35 |

`cb_test --sweep` also lists bilinear history, tight or loose clamps and a spatial
mix. `--images DIR` writes the last frames as PPM.

GPU (`vk_resolve` on the M5 Max, KosmicKrisp, exclusive GPU turn): GPU vs CPU
79–85 dB, max difference 0.0026, no pixel over 2/255, no depth off, for both patterns
and both history filters. Times per 1920x1080 RGBA16F pass (median of 5 x 300):
resolve with bilinear history 0.081 ms, with Catmull-Rom 0.106 ms, bilinear upscale
0.023 ms.

Not run yet: the Iris 5100 and the Pi 5 (both busy).

## Sources

Written after reading PorQue4K (Google, Apache-2.0), Intel's integrated-graphics
checkerboard paper and sample (MIT), and mosaiikki (MIT). No code is taken from
them.
