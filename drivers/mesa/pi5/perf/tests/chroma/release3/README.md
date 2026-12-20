# NV12 and pixel-local storage on release3

Use the same unmodified December 19 [release3 input](../../../../vk14/regressions/constant-uploads/README.md).
The original [0008](../../../patches/0008-v3d-chroma-notify.patch)
was tested on b1220. It failed to apply to v3dx_draw.c and v3dx_emit.c
on release3, where pixel-local storage (PLS) also uses the second color target.

In a disposable copy of the release3 source, set `perf` to an absolute path
to this repository's perf directory. Run in the Mesa source root.

```sh
git apply "$perf/patches/0007-v3d-import-notify.patch"
git apply --exclude=src/gallium/drivers/v3d/v3dx_draw.c \
          --exclude=src/gallium/drivers/v3d/v3dx_emit.c \
          "$perf/patches/0008-v3d-chroma-notify.patch"
git apply "$perf/tests/chroma/release3/route.patch"
```

Reverse those same commands in reverse order with `git apply -R`,
retaining both exclusions. Do not also apply the original draw and emit hunks.

The replacement keeps the zero-instance and discarded-draw checks before
resource preparation. NV12 preparation only runs for a current or pending
plane. PLS preparation requires a shader using the extension. Color masks
still apply the NV12 conversion before forcing the PLS channels writable.
The PLS target mask now serves both blend enable and color write packets.
The existing framebuffer checks for incompatible uses still apply.

## Offline comparison

Keep the original clean Gallium digest, then compare 0007 alone with all
three commands above. Verify the clean candidate with `ldd -r`. Use the
[ordinary draw and simulated plane tests](../README.md) in a disposable
instrumented build of each variant. Also append the [sampler test](../../imported-shadow/README.md)
in that same build. Never package any instrumentation.

Compile pls.cpp with C++17 and link EGL and GLESv2. Use only a guest without
/dev/dri, the V3D no-op shim, private EGL vendor file and private libraries,
no shader cache or API overrides. The three passes write, update and consume
16 bytes of PLS per pixel. The first two set a selective application color
mask and the flush before the third forces a job split. The client checks
compilation, linking, framebuffer state and recording errors only.

In v3dx_emit.c print `GLMASK %u %u\n` to stderr using the target index and
rt_mask immediately before translate_colormask. Save only GLMASK lines in
`gl.ARM.CLIENT.REPEAT.mask` with ARM prior or fixed, CLIENT ordinary or
pls, and REPEAT 1 or 2. Compile masks.cpp with C++17 and pass the containing
directory as its only argument. It requires eight ordered masks per group,
equal streams across builds and repetitions, and a group with application
mask 5 and storage mask 15. A changed mask must fail. Count the before-draw
and mask calls in v3d_pls.cpp separately from the four YUV callbacks.

Rebuild after removing the probes and reversing all changes. Check the clean
binary against the original. These tests cover recording, simulated plane
transfers and CPU call counts. They leave physical texture contents, desktop
presentation and performance against the installed driver unmeasured.

## M5 a2 results

[The paired Vulkan record](../../../../vk14/regressions/constant-uploads/README.md)
identifies the tested source and receipts. Both clean release3 GL builds
before and after reversal matched
`e3f6234b3c3a1feedaf2fa0d52d4eaa434458927e027b215d5653e92912361b0`.
The clean joined library SHA-256 was
`df9622d3cd14caff7e4a0717ef638d3724c9c15e894d0ae97e127356618b7917`.

The ordinary client requested GL 4.0 core and ES 3.2. The shim returned
GL 4.6 core and ES 3.2. Each recorded 256 instanced draws and 16 clears.
The 30 internal blitter draws brought the total to 542. Before the
change, all 542 draws entered the YUV and PLS preparation functions.
The remaining YUV callbacks ran 32 times for clears, twice for clear
colors and 4,336 times for masks. PLS also had 4,336 mask lookups.
All six counts became zero on this ordinary workload.

The PLS workload retained all three required draw calls. Its 16 mask
lookups fell to two. All 542 ordinary groups and two PLS groups of eight
color masks matched exactly across both repetitions. Changing the hidden
target mask to 5 caused rejection. Both builds reported the same unknown
priority query in the shim.

Of 1,024 simulated chroma cases, stale data fell from 384 cases to zero.
The fix added 384 required loads and removed 128 unnecessary loads and
128 unnecessary stores. All 1,431 sampler checks remained correct.
The tests count executed callbacks and simulated transfers. No stock
timing, physical render or conformance result follows from these counts.

## December 20 paired check

The [a4 comparison](../../../../vk14/regressions/constant-uploads/README.md#december-20-integration-on-651860b)
repeated these controls from the bindings export. The GL mask streams,
sampler results and per-arm callback counts matched a2. Both candidates
remain private.
