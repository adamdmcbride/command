# Desktop GL cube filtering check

[The sampler](cube.cpp) measures how an implementation filters across cube
faces. It creates a 1×1 GLX pbuffer and reads one pixel per draw from a 1×1
RGBA8 framebuffer. It does not change Mesa or request a higher GL version.

Use a Linux system with X11 and desktop OpenGL development headers. Build in
an existing temporary directory. For the reference, use Xvfb with a direct
llvmpipe context and an environment without GL overrides.

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Werror cube.cpp -lX11 -lGL -o "$out/cube"
timeout 20 xvfb-run -a "$out/cube" reference
```

On an isolated direct V3D GLX display, the hardware mode is `cube v3d`.
Record the renderer, GL version, every filter row and the exit status.
Verify the loaded Mesa files separately. Exit 17 rejects an indirect or
unexpected renderer. Exit 64 rejects bad arguments or one of the checked
environment variables. A prefix check alone cannot identify a driver build.

Each filter samples 24 directed edges at three distances from the seam.
Distinct constant 8×8 face colors make clamping and cross-face blending
distinguishable. The expected neighboring face weights are 1/8, 2/8 and 3/8.
The test allows a one-byte difference in red and requires opaque alpha.

| State | Nearest | Linear |
| --- | --- | --- |
| Supported, default | 72 clamped | 72 clamped |
| Supported, enabled | 72 clamped | 72 blended |
| Supported, disabled again | 72 clamped | 72 clamped |
| Toggle unavailable, default only | 72 clamped | 72 clamped or 72 blended |

The ARM64 llvmpipe reference produced all 432 expected results. A driver
without a core or extension toggle gives 144 readings. In that case inspect
the linear row even on success. Uniform default blending alone does not
qualify the extension. This check excludes corner ties, mip transitions,
other formats, full conformance and frame time.

The [V3D regression suite](v3d/README.md) covers the subsequent filtering, compute and compiler trials.
