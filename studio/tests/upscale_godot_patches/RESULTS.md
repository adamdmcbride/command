# Godot upscale patches: build and test on the M5 (2026-12-19)

Patches tested:

- `studio/engine/suboptimal-swapchain.patch` (from `claude/upscale-display`, byte-identical)
- `studio/tests/upscale_half/godot-fsr-half.patch` (from `claude/upscale-fp16`, byte-identical)

## Source

The Godot fork was cloned on the M5 at the pin `tools/command-godot/GodotRevision` = `13c17c4d7f4f`. Then:

1. `python3 -I -B studio/engine/pipeline_overlay.py apply mac` from Command-Engine main `9c4168b02`. This is the Studio overlay that
   `kit.sh mac` applies, and it already changes `rendering_device_driver_vulkan.{h,cpp}`.
2. Both patches applied **unchanged** on top of it, with offsets only: swapchain .h +6 lines, .cpp +48; fsr.h +3. They also apply
   unchanged on the bare pin. No changes to either patch were needed.
3. `tests-build.patch`: two test-only fixes so that `tests=yes` builds under the Studio module set. These are not for the product build.
   - `Main::test_setup` calls `GraphicsRecovery::remember_command_line(argc, argv)` with no argc/argv in scope. This bug is already at
     the pin (d78beb7f6d2) and is never seen because Studio does not build tests.
   - `test_concave_polygon_shape_3d.cpp` links GodotPhysics3D, which Studio turns off (`module_godot_physics_3d_enabled=no`).

**Integration gap:** `pipeline_overlay.py` checks SHA-256 pins on `rendering_device_driver_vulkan.{h,cpp}` before and after it applies
its stack. If the swapchain patch goes into the source ahead of the overlay, `kit.sh` refuses to build. Land it as a patch the overlay
applies, or update the `GRAPH_FIXED`/`base` digests. `fsr.{h,cpp}` are not pinned by the overlay.

## Build

`build.sh` uses the flags of kit.sh's `mac` engine(): template_debug, vulkan, use_volk, arm64, optimize=speed, the same modules off,
plus `tests=yes`, with no Studio custom module. Built under build-lock.sh. Result: `bin/godot.macos.template_debug.arm64`, 0 errors.

## Tests (`test.sh`)

- doctest `--source-file=*servers/rendering*`: 92/92 cases, 790/790 assertions passed.
- doctest, full suite: 1500/1503 passed. The 3 failures are all `[Generic6DOFJoint3D]` drive-limit tests. They fail because the
  GodotPhysics3D module is off (dummy physics server), not because of either patch.
- Godot has no unit tests for FSR or the swap chain.
- Windowed, on the M5 under a shared GPU turn: KosmicKrisp (Mesa) ICD and the loader from Command Engine Studio.app, Forward+, Apple M5
  Max, `half_supported=true`. FSR 1 at 0.67 scale, 1280x720.
  - Both pipelines are built at start-up. `rendering/scaling_3d/fsr_half_precision` was flipped at run time, true→false and
    false→true, with one capture each way. Both images were non-black (mean luma 0.474). The half and full images differ slightly:
    PSNR 46.6 dB, mean abs 0.21/255. So the setting really switches the pipeline. No errors.
  - A resize (1100x650 and back) gave 2 extra swap chains and no crash.
  - Forced SUBOPTIMAL through the test layer `subopt_layer.cpp` (rewrites the vkQueuePresentKHR results, counts vkCreateSwapchainKHR):
    - baseline: 3 swap chains (start-up).
    - `SUBOPT_AT=120,240`: 5 chains, created exactly at presents 120 and 240. That is one rebuild per SUBOPTIMAL.
    - `SUBOPT_FROM=120` (persistent, 300 forced presents): 4 chains. One rebuild at 120, and then it stopped asking (the
      `suboptimal_rebuild_useless` path). No periodic hitching, no crash.

Not checked here: a real SUBOPTIMAL from kwin or Hyprland and the direct-scanout gain. These need the Pi or Iris. Also not checked:
Android (the patch is `#ifndef ANDROID_ENABLED`), and timings for `fsr1` against `fsr1_half`.

Running on the M5: `KosmicKrisp` needs `DYLD_LIBRARY_PATH=<Studio.app>/Contents/Frameworks`. Put `env` after `/usr/bin/timeout`,
because SIP strips `DYLD_*` when it runs a protected binary.
