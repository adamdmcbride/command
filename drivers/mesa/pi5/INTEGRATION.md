# Pi 5 driver source map · December 19

These directories preserve candidate source, experiments and historical test
records. They do not select a driver, build an OS image or qualify a device.
Installer changes and measured results require their own review.

## Choose one starting point

Start with clean Command Mesa `5040b58efe5f8b3894ef58aafa6b9ea67698f25f`.
The four consolidated patches below are alternatives. Each applied and
reversed independently on the M3. Use `git apply --whitespace=error-all`.

| Source | Purpose |
|---|---|
| [base](base/BUILD.md) | The December 17 combined source in `Pi5.patch`. |
| [combined](combined/README.md) | Forward changes and fixes in `Pi5-combined.patch`. |
| [speed](combined/speed/README.md) | Speed work in `Pi5-speed.patch`. |
| [next](combined/next/README.md) | `Pi5-next.patch` at `d9fc6f7a` includes the revised clip and cull sizing. |

For a byte comparison of the base series, verify `base/series/bundle.sha`,
copy `base/series/saved.h` to `src/mesa/state_tracker/command_bc_shaders.h`
and apply the 134 patches in `order.txt` order. Follow `base/deliver2.cmd`
for the final normalization. Verify the original SHA-256 of
`src/mesa/state_tracker/quotient_nir.hpp` is
`764d60ce12629531c2482aec7ae75cc218ba43056745a51a6b211e2a13ac1de6`
before removing its single extra blank line at EOF. All 129 entries in
`base/content.sha` then agree with the flat patch. All 713 files in
[pending](pending/MANIFEST.tsv) matched their recorded hashes. They are
independent inputs and include superseded and experimental variants.

## Follow the base recorded by each lane

| Lane | December 19 offline checks and boundaries |
|---|---|
| [Vulkan](vk14/FINAL_SERIES) | Verified all 81 hashes and applied the ordered series strictly on next. 0056 is parked. The M3 reference at `acea4f5` began on older next `f6dc0401`. Its entire `src/` matched after changing the base version of `nir_unlower_io_to_vars.c`. The reference omits subproject package files. |
| [OpenGL](gl46/FINAL_SERIES) | Verified all 72 hashes and applied strictly after the pinned M5 `bundle-793607694ea.patch` on next. This base uses an earlier Vulkan subset. |
| [Performance](perf/FINAL_SERIES) | Verified all six digest prefixes and applied and reversed on next. |
| [Standards](standards/FINAL_SERIES) | Verified 41 digest prefixes. The b1220 and VA changes have separate prerequisites. |
| [Hardware](hw/FINAL_SERIES), [OpenCL](opencl/FINAL_SERIES), [video](vkvideo/FINAL_SERIES), [FP16](fp16/README.md) | Consult the named base, order and status for each experiment before combining any of them. |
| [Khronos](khronos/STATUS.md) | [The SYCL reproducer](khronos/sycl/repro-byval/SHA256SUMS) preserves three small SPIR-V inputs and two assembly variants. All three binaries passed spirv-val. Device compilation and execution are separate questions. |
| [V3D kernel](../../pi5/kernel/v3d/README.md) | Separate kernel experiments. No kernel changes were installed. |

These checks cover source reconstruction. The Pi hardware checks in the
individual reports apply only to the named builds. Preserve the stated
failures and incomplete runs when preparing another build.

## December 19 worktree comparison

The ten local Pi and Intel worktrees had 119 modified or untracked files.
116 matched the M5 upload snapshots by Git blob ID. The additional files
were two OpenCL probes (`async2d.cl`, `fatom16_64.cl`) and the GLES probe
`esext18.cpp`. All three are included here. Of the 119 files, 110 match
the integrated content exactly. The only source difference is one trailing
space removed in `hw/scripts/pi-show.sh`. Eight Intel performance reports,
logs and PID files remain together in the private snapshot `abf843c`.
The bundle export `f137942` is a distribution copy. The earlier main
snapshot `433da76` combines the ray-query work with the fan recheck
already covered by the combined Pi and MacBook fan controller.

The eight probe snapshot merges leave the active patch lists unchanged.
Use [the Intel manifest](../../intel/mesa/README.md) to reproduce the
combined Intel tree. None of these probe results authorizes a device change.

- All 32 shell scripts parsed. All 13 patch files parsed as unified diffs.
- All 17 Vulkan shaders compiled and validated. The three `toff` tests
  exercise maintenance8 and require the corresponding offset operand option
  in spirv-val. Validation without that feature correctly rejects them.
- Host syntax checks passed for 16 C/C++ sources and the half/double
  atomic OpenCL probe. The VA/EGL probe still needs libva headers.
  The async copy probe requires extended async copies and the async
  work-group copy fence, both absent in the local Clang OpenCL headers.
- No device timings, hardware support or conformance verdicts follow from
  these host checks. Original test results remain tied to their own kits.
