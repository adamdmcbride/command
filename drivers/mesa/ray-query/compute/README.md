# Command Mesa compute ray queries

This opt-in Vulkan layer compiles the [Mesa device builder](../command_bvh.cpp) and its [shader](../command_bvh_shader.cpp) into a Vulkan layer for Windows, macOS and Linux. The GPU runs builds, tree traversal and intersections in ordinary compute shaders. The selected Vulkan driver supplies memory, scheduling and shader execution. This is separate from the Linux NVK and V3DV ICDs and the [earlier game profiles](../pascal/README.md). See the [M5 paired traversal timings, FLIP and Linux Mac game tests](mac-traversal.md), [M5 indirect-lighting measurements, pickup fix and Iris 5100 Linux replay](mac-indirect.md), [M5 GPU profile, candidate timings and FLIP replay](mac-profile.md), [full M5 Quake II RTX game benchmark and FLIP comparison](mac-vulkan.md), [M5 Quake ray captures, numerical checks and performance](metal-captures.md), [multi-GPU tests and lighting comparison](lighting.md), [235 official cases and FLIP results](expanded.md), [previous 68 cases and game measurements](official.md), [prior playback comparisons](playback.md), [previous grazing-ray fix](coherence.md), [previous traversal](traversal.md), [stability investigation](quality.md), [first optimization pass](profile.md) and [earlier baseline](results.md).

[M5 Max traversal, lighting and exact replay](mac-box-tests.md) covers the 16-bin and 32-bin hierarchy trials, the optional projected hit distance, whole-tree capture replay, Apple hardware timings and four-run FLIP comparisons. The 16-bin paired-leaf profile remains the performance baseline.

[Iris unary BVH links and nested scheduling](iris-unary-jump.md) describes the opt-in changes, GPU replay checks and limits of the timing evidence.

Set `COMMAND_QUERY_PRESENT_TIMELINE=1` with `COMMAND_QUERY_LOG` to record native Vulkan presentation intervals. Timing starts on the first successful or suboptimal presentation after ray-query recording begins, skipping startup screens. Each device buffers up to 8,192 presentations and writes its series at teardown. A subsequent swapchain change, a batch containing multiple swapchains or capacity overflow invalidates the series.

Each interval gives elapsed nanoseconds and the number of direct query dispatches recorded since the preceding presentation. Recording can run ahead of submission or reuse a command buffer. Verify actual shader work separately using the application's hit counters or GPU timestamps. These times include pacing and measure return from the presentation API. They cannot establish how many frames reached the panel.

### Local X11 presentation on Linux

The [X11 preview](x11_preview.h) lets a single-queue application display its own swapchain images on a local X server without DRI3. The layer uses a headless Vulkan surface internally and copies every completed frame to the application's visible drawable. The copy path now checks transfer support and requests transfer-source usage when the renderer requests only color attachment usage. Native window system integration is unchanged.

Two optional switches overlap waits with useful work. Both default to off.

* `COMMAND_QUERY_PREVIEW_PIPELINE=1` allows one pending GPU copy on a matching drawable. For ordinary single-swapchain presents the copy takes the original waits and signals a semaphore for the acquired image. A fence protects host access. The next presentation displays the previous image, adding one frame of display latency. Shutdown drains the last frame. GPU proof counters, temporal traversal and detailed copy timing keep their synchronous path.
* `COMMAND_QUERY_PREVIEW_DEFER_CHECK=1` with `COMMAND_QUERY_PREVIEW_SHM=1` submits the checked shared-memory put and a following geometry request together. The layer waits for the reply and checks the put before writing that segment again or detaching it.

Compare `preview_total` frames and matched copies with `summary` presents. Reject incomplete series and any driver or preview errors. Frame costs on the pipelined path include the wait for the previous copy. Use wall-clock intervals for comparisons. A fixed simulation step is useful for matched images only.

For the Linux supervisor, `COMMAND_QUERY_MEMORY_GUARD=1` keeps a 1,536 MiB live reserve. `COMMAND_QUERY_WORKLOAD_MIB` sets the separate preflight estimate for measured workloads. The default is 3,328 MiB. The 2,560 MiB minimum leaves over 636 MiB above the peak measured draw across twelve smaller Studio runs. Require at least 4 GiB available before launching that profile. Keep the larger estimate for unmeasured workloads. This estimate has no effect on the live reserve, thermal limits or external stop files.

[Studio One on Iris 5100](../../../../work/ray-query-1217/mac95/linux/iris60/studio1219/RESULTS.md) records the adaptive graph, matched lightmap captures and thermal stops on the private Studio player. The short automatic run averaged 59.98 FPS at 720p. Both longer attempts stopped at the thermal guard. Keep the preview options off by default.

#### Direct shared images and frame pacing

The [one-minute Studio One trial](../../../../work/ray-query-1217/mac95/linux/iris60/studio1219/power/RESULTS.md) averaged 38.62 FPS with fixed quality, a 79°C peak and no thermal intervention beyond voluntary pacing. The last ten seconds averaged 30.70 FPS. The [Studio graph patch](../../../../work/ray-query-1217/mac95/linux/iris60/studio1219/power/engine/graph-fixed-quality.patch) exposes the optional clock and separates the quality hold from the frame cap.

Use these experiments only on the local, matching X11 shared-memory path. They are opt-in and independent.

* `COMMAND_QUERY_PREVIEW_IMPORT=1` requests `VK_EXT_external_memory_host`. For a compatible BGRA surface, the GPU transfers into one aligned slice per swapchain image in the X11 segment. The X server has a read-only attachment. A repeated image must wait for the previous put to finish before that slice is overwritten. The layer retains the host copy when import is unavailable, memory is noncoherent, the buffer would exceed 64 MiB or channels need reordering. Confirm `preview_import=1` on the device.
* `COMMAND_QUERY_GRAPH_PACING=1` with deferred checks looks up the player's optional Linux C function `uint32_t command_studio_present_hz_v1()`. The function returns the current graph-owned target in Hz, or zero to release the window clock. It must be safe on a rendering thread. A missing callback leaves the timing unchanged. The [deadline helper](preview_phase.h) carries fractions between frames, resets after long stalls and limits recovery to a quarter period. It sleeps once before the X11 request without spinning. The application's own frame cap and the thermal supervisor still apply.
* With `COMMAND_QUERY_FRAME_COST=1`, `window_post` records monotonic time after the X11 flush, cumulative player CPU time and the current window clock. This measures request delivery to X11. It excludes scanout, compositor CPU time and energy. A CPU clock of -1 invalidates CPU comparisons.
* Use `COMMAND_QUERY_PREVIEW_AUDIT=1` for deterministic image runs only. `window_rgb` reports a regression checksum of the visible RGB bytes immediately before each put. Reading back these bytes adds work. Keep this option off in timing trials and compare full matched captures with FLIP separately.

For a player with its own frame cap, run the Linux supervisor with `COMMAND_QUERY_ADAPTIVE=1`, `COMMAND_QUERY_FRAME_PERIOD_MS=1` and `COMMAND_QUERY_THERMAL_TARGET_HZ` set to the cap (20–240 Hz). Leave ramp mode off. This setting leaves pacing to the player while cool. The supervisor adds idle time through the existing delay channel when at least half of a second's samples reach 76°C. A spike starting at 78°C can trigger immediate relief. Recovery starts if the peak stays at or below 76°C and fewer than a quarter of samples reach 76°C. The supervisor never alters the renderer's settings. Check the graph separately since the application can change its own quality in response to longer frame times. Report wall time including all waits.

With a graph-owned display clock and the supervisor above, `COMMAND_QUERY_PACE_POST=1` moves the thermal floor to the X11 put. `COMMAND_QUERY_COALESCE_WAITS=1` also lets a previous GPU readback finish during the wait for that put. This requires imported slices, deferred checks and pipelined presentation with early copy disabled. An inactive or changing graph rate skips the advance wait. The layer still waits for the fence, acknowledges the X server read and checks the current thermal interval before the put. `preview_fence_sleeps` counts advance sleeps. The frame cost log counts their duration under sleep and excludes it from GPU wait. Compare actual window intervals and CPU time separately. The count alone does not establish power savings.

#### Native window pacing on Linux

On a working native Vulkan display connection, leave `COMMAND_QUERY_HEADLESS` and `COMMAND_QUERY_X11_PREVIEW` unset. In the single-queue Linux build with descriptor pages and X11 SHM support, enable `COMMAND_QUERY_NATIVE_PACING=1` and `COMMAND_QUERY_GRAPH_PACING=1` with the adaptive supervisor and 1 ms period above. This keeps the application's swapchain, present mode and semaphores. The layer avoids the preview readback and X11 image upload. After a successful present it sleeps only for the time remaining in the graph interval or the longer cooling interval. The first return, a missing or inactive graph callback, and multi-swapchain submissions retain ordinary supervisor pacing. The flag is off by default.

Use `COMMAND_QUERY_FRAME_COST=1` to record up to 8,192 `native_return` rows with monotonic and process CPU nanoseconds and the requested rate. Check the actual `native_swapchain` extent, `native_total` frame and clock ownership counts, and the independent present timeline. Return timestamps measure submission cadence. They cannot establish physical scanout or power draw. Use matched captures and the same thermal limits for comparisons.

[Iris 5100 compute and presentation timings](iris-compute-profile.md) covers masked step traversal, the shared X11 preview, GPU timestamps and repeated FLIP comparisons.

[Iris 5100 temporal reuse and scheduling](temporal-reuse.md) covers the optional distance predictor, workgroup scheduling, matched Quake II RTX runs, FLIP comparisons and hit replay.

[Iris 5100 frame budget](iris-frame-budget.md) covers the 60 FPS target, thermal ramp, frame timings, traversal experiment and preview updates on the Command OS Mac.

[Compact BVH traversal](compact-bvh.md) covers the opt-in GPU builder, exact-order fallback, Quake II RTX timing, FLIP captures and private builds. The regular 64-byte path remains the default.

[Path tracing on older GPUs](older-gpu-research.md) covers the published methods, the original [CPU replay](check_compact_nodes.cpp) over 6.7 million recorded rays and a TinyBVH ARM CPU benchmark.

[Direct Vulkan tests on the Linux Mac](linux-pages.md) cover the 631-frame Iris 5100 runs, both lighting fixes, frame pacing with CPU affinity, temperature monitoring and the limits of the private `COMMAND_QUERY_DESCRIPTOR_PAGES` profile.

[M5 Max hierarchy optimization and FLIP results](mac-sah.md) and [Linux Iris candidate traversal and direct-device limits](linux-candidates.md) cover the preceding hierarchy and GPU service tests.

[M5 Max indirect traversal and temporal lighting](mac-msb.md) covers the opt-in `COMMAND_QUERY_MSB_STACK` walker, a same-input GPU replay and the remaining lighting differences in the demo.

[Linux GPU traversal from a CPU Vulkan front end](linux-relay.md) describes a separate experimental build. It lets a second device answer queries during game playback. Only the worker executes on the physical GPU in this configuration.

## Reproduce on Family-PC

For the [previous game comparison](official.md) use a regular interactive session with `pr69` for Quake II RTX, `pr69view` for Quake and `pr69tests` for the updated standalone probes or CTS. All three use the same DLL. The game folders and shareware pack sit in the parent directory. Run each command separately. Keep the stability option on for these GPU tests. Earlier unprotected tests lost the device.

```bat
cd /d "%USERPROFILE%\command-build\rt1216\pr69"
command-bench.exe --frames --fold
command-bench.exe --timing --fold
command-bench.exe --timing-reverse --fold
command-bench.exe --frames --fold --scaled
command-bench.exe --timing --fold --scaled
command-bench.exe --timing-reverse --fold --scaled
cd ..\pr69view
command-bench.exe --quake-live --fold --aux
command-bench.exe --quake-live --fold --repeat
command-bench.exe --quake-live-long --fold --aux
command-bench.exe --quake-live-long --fold --repeat
command-bench.exe --quake-paired --fold --aux
command-bench.exe --quake-sequence --fold --aux
command-bench.exe --quake-sequence --fold --repeat
command-bench.exe --quake-sequence-fixed --fold --aux
```

The first six commands test Quake II RTX 1.8.1. The remaining commands test Quake through Overdrive. Without the optional scale change, the Quake II tests use 1280×720 output, 640×360 internal rendering, caustics on, dynamic resolution off and the same game data. The control uses NVIDIA's Vulkan ray pipeline. The compute test uses the game's inline query renderer with Command's traversal.

* `--fold` applies the same compute workgroup and shared-array guards to both processes. The control keeps the native NVIDIA pipeline. `--native` and `--sample` select a single full Quake II run. Append `--scaled` after `--fold` for the 960×540 internal regression. The old commands without `--fold` are retained for auditing and reproducibility.
* `--frames` captures three frames from each backend during `q2demo1` with one indirect bounce. Compare the PNG pairs in `baseq2/screenshots` with `measure`. It reports channel errors, counts of large differences, the worst location, PSNR, luma SSIM, signed mean output luma and the 16×16 block with the largest absolute mean luma shift. Pass the control first and Command second. `measure --self-test` checks identity, black versus white, symmetry, signed differences and cropped blocks. Exclude these runs from timing.
* `--timing` runs three full one-bounce demos per backend in the order NVIDIA, compute, compute, NVIDIA, NVIDIA, compute. `--timing-reverse` swaps the order inside each pair. The screenshot occurs after the timed portion. Compare the pooled medians of all six engine-reported averages per path, keeping resolution and bounce count fixed.
* `--paths` selects two indirect bounces. It captures one short 15-frame run per backend with GPU ray counters on the compute side, then runs one entire demo per backend without counters.
* `--profile` records GPU timestamps in a dedicated compute run. `--sample` is a single run without counters or timestamps. Exclude profiles from the comparison.
* `--compare <native-directory> <compute-directory>` audits two corresponding cases, checks that the case names match and compares all archived settings except the generated player name and ray API.
* `command-bench.exe --audit runs\<session>\<case>` checks the saved settings, game log and required artifacts without using the GPU. It does not authenticate the files.

For **Quake** use [Overdrive v1.1.11](https://github.com/mstewart248/Q2RTX-MOD/releases/tag/v1.1.11) installed in `..\od1111\Q2RTX-Overdrive`, including the Quake II media, Quake II demo pack, and the original Quake episode in `id1\id1\pak0.pak`. Use a path without spaces. The saved replay `..\odescape.dm2` is the pinned recording from Quake's demo1 in The Necropolis. The benchmark verifies the replay, executable, shader package and Quake pack hashes. No game files are bundled with the layer.

* `--quake-native` and `--quake-compute` time a single replay on the corresponding API. `--quake-timing` runs compute, native, native, compute and compares each pair.
* `--quake-frames` samples waits 40 and 130. `--quake-clean` disables console notifications for both captures. These are separate from timings.
* `--quake-clean --fold --aux` tests a mixed control. NVIDIA runs its ray pipeline and Command implements the extra standalone inline queries. The other process uses Command for all queries. This diagnostic performs extra work, including duplicate acceleration builds. It is excluded from performance measurements.
* `--quake-sync --fold --aux` runs the same mixed image comparison with isolated homes. It resumes both clients together near the start of a second. It checks that the generated player names also match. Both clients can use the GPU concurrently. `resume.txt` records the wall-clock interval around the two launches in Windows FILETIME ticks. This narrows differences due to time-based seeds without changing the clock, executables or effects. It does not verify the actual seed values. Never time these runs.
* `--quake-sequence --fold --aux` extends synchronized playback to 445 frames. Five untimed screenshots at waits 40, 130, 240, 360 and 440 sample effects across the replay. Use `--quake-sequence-fixed` to repeat with the diagnostic timestep. Both paths must record 890 top-level builds. Use the fixed 25 ms comparison for the most reproducible five-point check, and retain the variable-step run to expose differences in live effects. Both use timedemo mode, advancing one recorded message per frame. A successful launcher audit checks the inputs and execution. Compare the actual images separately.
* `--quake-paired --fold --aux` adds a [per-present barrier](capture_pair.h) to the 445-frame variable-step sequence. `--quake-live --fold --aux` uses the same barrier with real-time demo playback, synchronous client updates and full speed when unfocused. It captures at waits 8, 24, 42, 65 and 90. Use `--quake-live-long` at waits 8, 65, 130, 190 and 245. The launcher checks five readbacks of `timedemo` and `fixedtime`, requires 190 or 500 top-level builds and 103 or 258 presentations respectively, and compares the sequence hashes of actual return milliseconds. The test-only barrier targets a shared timestamp just after both clients present. Neither mode overrides the clock or changes an effect. Both live modes also compare the camera position and forward direction reported by the client at the five screenshots. Missing or differing views fail the comparison. Older `pr69q` runs have no camera record and only check launch and presentation synchronization. Matching present counts alone cannot guarantee identical game times. Both modes are for images only.
* Replace `--aux` with `--repeat` on a synchronized capture to use Command on both sides. This separate control checks the saved ray API as well as the generated player name. Use `--compare-repeat <repeat-directory> <compute-directory>` to recheck its logs. Never include this control in a comparison against NVIDIA.
* `--quake-fixed --fold --aux` adds a separate 25 ms client simulation step to both image captures. The launcher requests a console readback at each screenshot. This option is excluded from timing and should be reported separately from the normal client clock.
* `--quake-native --fold --scaled` and `--quake-compute --fold --scaled` check the 1280×720 output regression at 50% internal scale, with one screenshot during the replay. The audit rejects a reset to 100%. Exclude both from timing.
* `--record-quake` makes a new recording in an isolated directory. Recording duration depends on the machine. A new recording has a different hash and cannot silently replace the benchmark.

The separate vkQuake options test **shadows only**. `--shadows` checks stock inline-query availability and compares the compute layer's shadow-on and shadow-off counters at present 384. `--quake` runs three 969-frame `timedemo demo1` tests with shadows enabled and counters disabled. Neither option measures path tracing.

The harness takes the four existing PC turn locks under `command-build`. It checks executable and data hashes before starting, creates unique run directories and captures the vkQuake console from the game's usual SDL preference directory. A manual launch outside this environment retains the previous system driver selection. No persistent layer registration is required.

## Multiple GPUs and repeatability

The three Windows test programs use `COMMAND_TEST_ADAPTER=nvidia` (default), `intel` or `amd`. These names select the [test PC adapters](test_adapter.h) for the current process only. The check uses the PCI identifiers and device name. No layer or program is installed globally. Pass `-DEXPECT_PCI=8086:e20b` to the [CTS checker](check-cts.cmake) to require the Arc, `10de:1b82` for the GTX or `1002:164e` for Radeon. Each full session must stand on its own. Use Vulkan headers from the pinned Mesa checkout (`-DVULKAN_HEADERS="$MESA/include"`) so the generated feature table includes EXT invocation reorder on the Arc.

The four additional CPU tests `boxes-{build,trace}-{257,65536}` use Lavapipe to validate spatial ordering, including inactive boxes, padding, exact leaf bounds and IDs, instance masks and the eight procedural query results. Use [the lighting report](lighting.md) for hardware status, the translated Metal test and the input directions used by the diagnostic. Two long-axis checks verify monotonic ordering over 8,192 dispersed leaves for each geometry type. Four checks of exact zero distance and distant instance origins bring the local count to 151. The full 235-case GPU run has its own results.

To compare the same inline-query API on devices that advertise it, use `command-bench.exe --query-frames --fold --scaled`. This control passes queries through to the ICD. Both clients must select the query API and the same physical GPU. The second must translate all four modules. `reference.exe inline 128 4 output-folder` similarly uses the hardware driver's unmodified E10 inline shader. The GTX control remains `native` for the E11 pipeline. The two test executables are the only changes in cross84 compared to cross83.

## Driver behavior

1. [Layer entry points](layer.cpp) expose the query path only for development with `COMMAND_QUERY_ENABLE=1`. The harness sets this, the explicit layer name `VK_LAYER_COMMAND_compute`, the manifest directory and `COMMAND_QUERY_LOG` for its own children. `COMMAND_QUERY_PROOF=1` enables intrusive GPU atomics and periodic waits. Keep that off during timing.
2. The layer uses application-owned buffers for the KHR structures. Standard device builds go through the same C++ code as the Mesa experiment. The header contains the structure's own device address. AS descriptor writes and push descriptors become storage buffer views of that header. The matching pipeline barriers use compute shader reads and writes. The application gets the original primitive and instance IDs.
3. [Spatial ordering](spatial.cpp) applies to 128 through 1,048,576 triangles or AABBs per bottom-level structure. Both paths skip the preliminary unsorted tree. The fast-build kernel reduces root bounds in one or two dispatches and orders centroids by Morton code. If both short dimensions fit within one 10-bit cell on the long dimension, it sorts directly by the latter. For spans of at least 32 slots, fast-trace builds score 16 bins per axis against the primitive bounds. A split must fit both child capacities. When there is no feasible bin boundary, the split uses the median on the widest centroid axis. Fast-trace then chooses the minimum-area pairing within each group of four leaves. Both merge blocks in shared memory. Once the refit fits in one workgroup, lanes share bounds for the last eight levels. The builder rounds boxes containing triangles and instances outward while keeping the tree reduction tight. The sort updates boxes and links while preserving triangle and instance IDs. The [dispatch schedule](order_steps.h) and sorting kernel are also used in the native Mesa build with `COMMAND_MESA_ORDER=1` alongside `COMMAND_MESA_COMPUTE_AS=1`. Other builds retain the original ordering. Disable sorting for comparison with `COMMAND_QUERY_UNSORTED=1` outside the harness.
4. [The SPIR-V linker](lower.cpp) finds query operations by opcode. It converts direct and fixed-array acceleration structure descriptors, removes the native query capability, merges the precompiled helper functions and replaces supported query instructions. The extended helper set handles world and object rays, transforms, triangle vertices, procedural intersection generation and explicit termination. Single-dimensional arrays of independent ray queries support dynamic indexing. Direct acceleration addresses are supported only on the pure compute path. It never selects a game by executable, module hash or shader name. Only the benchmark harness knows the games and verifies their versions.
5. [The traversal shader](walker.cpp) reads each triangle in three aligned 16-byte loads and uses heap indices and a bit mask of deferred siblings. The layer uses 64-byte internal nodes and aligned 128-byte instance records. Exact identity instances reuse the current ray. The triangle test uses fused projection, explicit shared-edge ownership and depth interpolation from the same barycentrics returned to the caller. It preserves an exact origin-plane contact for axis-aligned triangles. Distant instances with large inverse translations use a relative origin for traversal and the public getters. Each child carries the union of its descendants’ instance visibility bits, or 255 for a valid bottom-level child. Empty children have mask zero. For internal nodes, the heap index identifies the slot independently of the selected child link. When backing up from an internal node, the next box follows directly from the heap index. Only a leaf’s immediate sibling needs a stored link. Before visiting or deferring an instance, the walker has already checked its exact mask at the parent. The traversal skips a child only when its visibility bits do not overlap the ray mask or the ray misses its bounds. It visits nearer boxes first and maintains state when the application processes a nonopaque triangle or procedural candidate. An accepted terminating ray can finish early. There is no resolution override, ray decimation or synthetic hit budget in this path.

## Private build

Use the [Linux test workspace](../README.md) with its Vulkan development headers, glslang, SPIRV-Tools development library, libpng and a C++17 compiler. Supply the pinned Mesa source directory containing `src/compiler/spirv/spirv.h`. For the test matrix, point `Q2_MODULES` at the official release's extracted `shader_vkpt` directory, `OVERDRIVE` at the unmodified `baseq2/shader_vkpt` folder in Overdrive, `VKOUT` at the native vkQuake build and `BASE` at the earlier Mesa build after the `native-lvp` test. Use a separate build folder outside Git.

```sh
inputs=$(printf '%s;' "$Q2_MODULES"/*.query.spv \
  "$OVERDRIVE"/{*.query,flow_ambient.comp,froxel_integrate.comp,froxel_reservoir.comp,froxel_scatter.comp,froxel_spatial.comp,god_rays.comp,god_rays_filter.comp,sky_exposure_bake.comp,sound_diffract.comp,sound_trace.comp}.spv \
  "$VKOUT"/{ray_debug,update_lightmap_8bit_rt,update_lightmap_10bit_rt}.comp.spv "$BASE/results/native-lvp/binding.spv")
cmake -S . -B "$BUILD/local" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSPIRV_INCLUDE="$MESA/src/compiler/spirv" -DINPUT_MODULES="$inputs" -DPROBE_BASE="$BASE"
cmake --build "$BUILD/local"
ctest --test-dir "$BUILD/local" --output-on-failure
cmake -DBASE="$BASE" -DLOCAL="$BUILD/local" -DVALIDATION=/usr/share/vulkan/explicit_layer.d -P validate-probe.cmake
cmake -S . -B "$BUILD/windows" -G Ninja -DCMAKE_SYSTEM_NAME=Windows \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DCMAKE_BUILD_TYPE=Release \
  -DPREPARED="$BUILD/local" -DVULKAN_HEADERS="$HEADERS"
cmake --build "$BUILD/windows"
cmake --install "$BUILD/windows" --prefix "$BUILD/dist"
```

The Windows build used MinGW-w64 GCC 14 and the Vulkan headers including `vk_layer.h` and `vk_video`. The Linux path permits CPU execution only with `COMMAND_QUERY_CPU_TEST=1` in addition to the explicit opt-in. The ordered probes check the exact parent union of two disjoint instance masks as well as hidden instances, unused slots, reordered leaves and internal bounds. Two additional [mask probes](mask_probe.cpp) send four rays from each of two origins with overlapping, disjoint and zero masks to check both build modes. Two further cases put the rays on a triangle edge where an unpadded box can round the far limit below the near limit. The probe puts Khronos validation below the layer so it checks the translated work. The game tests and shim tests from the parent directory are separate.

The optional Windows regression program embeds edge, address, attribute and query-array shaders. Generate `edge.inc` on the Linux host with the probe tests enabled. Supply `-DVULKAN_IMPORT=<absolute path to the Vulkan loader import library>` on the Windows configure command. Run `command-edge.exe build` and `command-edge.exe trace` in a fresh package directory. Run both modes with the `attributes-`, `address-`, `array-` and `shared-` prefixes to check ray getters, address conversion, independent query states and shared triangle edges. For example, `command-edge.exe shared-trace` exercises the fast-trace path. This isolated test selects the GTX 1070 Ti and consumes the same 257-triangle fixture in each mode. Check the process exit status, tree and mask checks, and the GPU counters in `edge-<mode>.log`. Expect eight rays and two commits. Array cases initialize a second query on each lane and expect sixteen rays and two commits. Each run refuses to overwrite its log.

### Optional Khronos regression inputs

Use the [pinned sources](playback.md#external-tests) in a directory outside the checkout. Configure the Linux compute build with `-DKHRONOS_CASES=/absolute/path/to/khronos`. Run `ctest --test-dir "$BUILD/local" -R 'glslang-|select-cts-cases' --output-on-failure`. The [test script](khronos.cmake) verifies the inputs, compiles three unmodified upstream shaders, validates each before and after translation in both modes and selects a compute case list for an independent CTS run. The case list test does not execute CTS.

### Run the official compute cases

Use the [pinned CTS build](official.md) at `..\cts1472` next to the layer directory on the PC. Keep the tagged source in `src` and the Ninja build in `out`. Copy the generated `ray-query-compute.txt` to `..\cts1472\selected.txt`. For pr74 copy `ordered.txt`, `all235.txt`, `next-47.txt` and `formats-and-position-120.txt` beside `command-cases.exe`. In an idle interactive session run these separately from the layer directory.

```bat
command-cases.exe native
command-cases.exe compute
command-cases.exe compute --167
command-cases.exe compute --235
```

A one-based index after the provider reruns one case. Preserve the original complete session. The stock run records unsupported cases as such. The Command run requires all selected tests to pass. Verify the full session on the development host with `cmake -DRUN=/absolute/path/to/cts/compute-<id> -P check-cts.cmake`. This offline verifier pins the exact case order, results, driver counters, device and process exit for the recorded CTS build. The verifier accepts the pinned 68, 167 or 235 runs. `--47` and `--120` are diagnostic subsets. See [the results](expanded.md) for scope.

## Optional stability and mixed controls

`COMMAND_FOLD_GROUPS=1` transforms supported large compute modules and bounds dynamic access to fixed-size workgroup arrays. `COMMAND_ONLY_FOLD=1` keeps vendor features and pipelines intact. `COMMAND_AUXILIARY=1` additionally enables a separate compute tree for inline queries in the pipeline control. Use the launcher so these settings reach only the child. The auxiliary diagnostic assumes separate compute-only AS descriptor bindings, direct updates, at most 4,095 live address mappings and the tested device-build subset. It does not handle shared ray/compute bindings, copies or indirect builds.

The Linux tests include a 576-invocation shared-memory reduction check and a separate native-plus-compute acceleration structure validation on the CPU. Rebuild the local target before the Windows one to update generated shader headers.

## Limits

Keep this prototype scoped to isolated tests. The driver must already provide KHR acceleration-structure capabilities and buffer device addresses. The layer handles a single Vulkan instance, multiple logical devices for the tested query paths, the tested direct compute dispatches, legacy barriers, direct descriptor updates and a subset of query SPIR-V. It has no generic synchronization2, indirect-build, AS copy/compaction, arbitrary shader or ray pipeline emulation contract. Multiple concurrent clients for diagnostics, auxiliary mirrors and profiling remain unverified. Position fetch is implemented for compute queries. Unsupported operations, shader layouts and handle uses outside this subset may fail. Neither passing the fixed tests nor reporting the extension under the explicit flag establishes Vulkan conformance. Do not install this globally. The Pi remains queued until handback.
