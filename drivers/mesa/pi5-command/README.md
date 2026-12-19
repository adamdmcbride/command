# Command Pi driver (merged Mesa): /opt/command-os/mesa-command

One Mesa for the Pi 5 that replaces the side-by-side experiments (mesa27, mesa27-cachefix, mesa-vk14).

Base: Mesa main `2054aebe68a` (27.0.0-devel, 2026-12-11), which already carries Igalia's V3D/V3DV work up to that date
(compiler, early-Z and CFG fixes, tile allocation, FP16, Perfetto GPU tracepoints, device-lost handling, ...).
Command patches (`patches/0001`, one combined diff, rebased from `../vk14` 0001/0003/0004 and `../cachefix` 0001):
VK_KHR_push_descriptor (MR 42842), pipeline-cache blob validation (double-free fix), Vulkan 1.4 advertisement,
dynamic_rendering_local_read (colour only), global priority (MEDIUM), float_controls2, pipeline_protected_access,
1.4 limits, dynamic descriptor array indexing, variablePointers.
Apply `patches/0002-cache-export.patch` after 0001. This ports only the export hunks from
the local v3dv-warm experiment. Keep 0001's import validation. A short export now
reports only complete records and finalizes their counts. If only the standard
header fits, return that header with VK_INCOMPLETE. Below 32 bytes return zero bytes.
To revert the cache change, omit 0002 and rebuild in a separate directory.

Apply [0003](patches/0003-v3dv-local-read.patch) after 0001. It works with or
without 0002. The synthetic subpass now checks dynamic input indices against
the size of the location map, including sparse indices. Unmapped slots still
use the existing invalid marker. Pair it with the target's Expat ABI and a
Vulkan loader that recognizes `VK_KHR_surface_maintenance1`.

For render-only presentation apply [0004](patches/0004-v3dv-render-only-wsi.patch)
and [0005](patches/0005-v3dv-drm-nodes.patch) in order after 0003. A render
device can allocate ordinary V3D storage when the display device is absent.
The physical display path retains its vc4 allocations and error handling.
Only query primary nodes present on the selected GPU and compare server
devices against valid descriptors.
See the [Pi regression and full-suite procedure](tests/cts/README.md).
The later experiments cover [0006 descriptor arrays](tests/cts/buffers.md), [0007 render-pass continuation](tests/cts/secondary.md) and [0008 transfer windows](tests/cts/copy-windows.md). Follow the source revision in each experiment. See the [combined run](tests/cts/combined-run.md) for the separate conformance effort.
Valve's "default to zink" loader patch is not needed: mainline selects the native v3d/vc4 drivers.

## Build and private verification

Follow [the native verifier instructions](STAGE.md) to build `command-v3dv`.
Run `command-v3dv build SRC BUILD DESTDIR JOBS` on the separate Debian arm64 builder
with this patched source and fresh, absent BUILD and DESTDIR paths. Preserve failed
directories for diagnosis. Meson and Ninja still build the upstream project including
GL/GLES/EGL/GBM, V3DV, Perfetto and the V3D producer. The Rust host checks both the
built and installed ICD against the reviewed decoder imports. Direct Ninja builds
bypass these checks and cannot serve as verification.

The archived A76 ICD imports three unavailable XML functions. Review the actual
decoder headers and flags before another build. Keep the reference Expat unchanged.
Only a separate two-file Vulkan input can enter the private trial. The old remote
installer is retired. No current build has deployment approval. Keep system graphics
selection and the existing installation unchanged.

## Targeted regression (2026-12-16, Pi 5)

With only the Expat correction, 6 of 37 selected cases passed and 31 failed.
With 0003 and loader 1.4.370, all 37 passed on V3D 7.1.10.2. This comparison
used the 0001 base without 0002. The intermittent geometry readback passed
on both runs. Its underlying cause remains open. Neither run establishes
full conformance or changes the installed driver.

On the Default CTS build, 0003 alone passed 39 cases before a headless
swapchain failed to allocate. With 0004 and 0005, all 49 cases passed on the
same Pi, including headless, Wayland, XCB and Xlib presentation. The display
tests used a private virtual compositor. Direct display remains unqualified.

## Historical results (2026-12-11, Pi 5)
CTS smoke subset (`../vk14/cts.py`, lists smoke3/info/idx/newext/vp), mesa27 vs this driver: no test that passed on mesa27 fails,
apart from one flaky geometry.layered readback (a different layered test fails in each driver on some runs; both pass in isolation, 3/3).
Same `device_extension_dependencies` failure in both. New features pass (+68 smoke, +158 idx, +400 vp tests pass) except 30
`dynamic_rendering.*.local_read.attachment_mapping_input_attachments*` tests (1-unit image mismatch; mesa27 does not expose the extension;
vk14 on the Valve base passed them; reverting upstream 59121411474 does not fix it; open, the game does not use local read).
Battle A/B (warm-up round, then 2 timed, hash 2df121d2ad04d3b4 in all): mesa27 89.6, 80.7 ms; this driver 66.9, 69.6 ms.
Picture: same frame, differences only in wall-clock UI (fps counter, selection ring pulse).
Shader stats (V3D compiler on the game's 190 fragment shaders): identical spill counts, 371545 to 370998 instructions.
The speedup is therefore in the driver runtime (submission, early-Z, CFG state, tile handling), not in the compiler.

## GPU trace on the Pi
Perfetto binaries (v56.1 linux-arm64: `tracebox`) are not on the Pi; copy `tracebox` from
https://github.com/google/perfetto/releases/download/v56.1/linux-arm64.zip. V3DV tracepoints are in `libvulkan_broadcom.so`.
Start `tracebox -o trace.pftrace --txt -c cfg.txt` with data sources `gpu.renderstages`-style `mesa.v3dv` tracepoints and
`gpu.counters` (V3D pps) and run the game with the default driver; `pps-producer` (`/opt/command-os/mesa-command/bin`) needs
`perfmon` ioctl access to `/dev/dri/renderD128`. See the status note for what was verified.

Check after any driver change: the first lines of the game log must say `Vulkan 1.4.370 - ... V3D 7.1.10.2`, not just exit 0.

## Pipeline cache export regression

Use a scratch directory on a reserved Pi with the source directory in `$src`.
Set `VK_DRIVER_FILES` to one absolute ICD manifest and `LD_LIBRARY_PATH` to its
dependency directory. Check the loader log for the expected library each time.

```sh
glslangValidator -V --vn shader -o shader.h "$src/cache.comp"
gcc -I. -Wall -Wextra -Werror "$src/cache-export.c" -lvulkan -o probe
MESA_SHADER_CACHE_DISABLE=true LD_DEBUG=libs ./probe 2>loader.log
```

The probe creates one compute pipeline and tests every capacity from zero to
the full size with two different buffer fills. It checks status, reported bytes,
a guard byte and reimport size for matching valid outputs. Exit 1 means a sweep
failure. To check incompatible caches with these same-size builds, run
`./probe a.bin -` then `./probe b.bin a.bin` under the other ICD in the same
scratch directory. Use fresh output names. The foreign cache must import as empty.

On Pi 5 V3D 7.1.10.2, Mesa 5040b58efe5 (base plus 0001) failed 2,724 of 2,757
capacities twice, including 2,716 with fill-dependent bytes. With 0002 both
sweeps passed. At 2,755 bytes the patch reported 600 complete bytes. Full
exports were 2,756 bytes and differed at 11 positions between processes on
each build. This check covers serialization within one process and incompatible
import. It does not measure rendering, game restarts or frame time.

### Compute dispatch across processes

Copy restart.c and restart.comp to scratch space. With the same ICD selection
and queue reservation as above, use a fresh directory per driver. The first
process writes the cache and subsequent processes import it. Set TEST_PARTIAL
only for the patched ICD. Each mode saves its readback before checking every
word, so the first mismatch can be inspected.

```sh
set -e
glslangValidator -V --vn shader -o restart.h restart.comp
gcc -std=c11 -O2 -Wall -Wextra -Werror restart.c -lvulkan -o restart
export MESA_SHADER_CACHE_DISABLE=true
unset TEST_PARTIAL
# For 0002 only, enable the extra short export before running cold
# export TEST_PARTIAL=1
./restart cold
./restart warm
cmp cold.out warm.out
if [ -n "${TEST_PARTIAL:-}" ]; then
    ./restart partial
    cmp cold.out partial.out
fi
```

Pi 5 results for this shader with 0002 and the control both showed an application
cache hit with compilation forbidden on the 3,328-byte warm restart. With 0002,
a 3,327-byte capacity yielded 964 bytes. The partial restart imported those
bytes and compiled the missing pipeline. All five dispatches matched the CPU
reference across 4,096 words. This test assumes V3DV queue family 0 supports
compute and Vulkan 1.3 pipeline creation cache control is available.
