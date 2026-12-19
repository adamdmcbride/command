# GTX 1070 Ti game tests on Windows

On 2026-12-16 the physical NVIDIA GeForce GTX 1070 Ti (10de:1b82, Windows driver 582.78) ran both games. The Windows build is a per-process Vulkan layer in the Command OS Mesa project. It uses the NVIDIA ICD. The [Linux Mesa NVK work](../native-results.md) has separate compiler and command-recording evidence.

## Running the installed copy

On Family-PC use the logged-in user's ordinary, non-elevated desktop. The tested 960×540 launcher is in `%USERPROFILE%\command-build\rt1216-post`. The earlier `%USERPROFILE%\command-build\rt1216` launcher is still available. The new options below require the `rt1216-post` copy. The launcher selects the NVIDIA manifest, enables the layer in the child process and checks release hashes. The two games use separate play directories. Normal launches outside this folder keep the system driver selection. No reboot or system installation is required.

| Command in that folder | Effect |
| --- | --- |
| `command-rt.exe` | Start vkQuake in a 1280×720 window with ray-traced shadows |
| `command-rt.exe --q2` | Start Quake II RTX at 1280×720 output with 50% per-axis internal resolution and the pipeline backend |
| `command-rt.exe --q2-540` | Start Quake II RTX at 1280×720 with 960×540 internal rendering and the corrected post-processing profile. Saves to a separate home. |
| `command-rt.exe --verify-540` | Check the full 631-frame 75% timedemo on the intended GPU with the new profile |
| `command-rt.exe --audit-540 runs\237409437-6420` | Recheck the full 75% evidence offline |
| `command-rt.exe --verify` | Run vkQuake on and off at 640×480, then a short scaled Q2RTX timedemo. Require successful exits, device identity, captures, dispatch logs and counter checks. Save a new directory under `runs`. |
| `command-rt.exe --audit runs\234725390-24400` | Recheck the recorded test without launching a game or using the GPU |

On a shared PC install directly under `command-build` so the launcher takes the existing device turn. Verification takes all four turns in order. The launcher exits on contention. A failed run leaves the data for inspection. To disable this path launch the game normally without the launcher. The audit checks results, not authenticity or pixel-level equivalence.

## What ran

The [Khronos guide](https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html) describes the separate pipeline and inline query interfaces. This PC exposed the pipeline and acceleration structures but lacked `VK_KHR_ray_query`.

* [vkQuake 1.38.0](https://github.com/Novum/vkQuake/releases/tag/1.38.0) requested inline queries. The layer offers the query feature only to the selected vkQuake profile on this card. It maps two recognized lightmap compute modules to ray-generation shaders. The adapter preserves the upstream light tests and coordinate math, reconstructs tile light masks locally and replaces the occlusion query with a terminating opaque ray. The miss stage clears the payload. The layer supplies shader groups, shader binding tables, descriptor visibility, push constants, stage barriers and trace dispatches. The game creates its own acceleration structures through the NVIDIA driver. There are no changes to the game executable.
* The verification shaders count rays and blocked rays on the GPU with atomics. A host barrier and device wait make the counters readable every 32 presents. The `demo1` run reached 432,480 rays, 259,609 blocked and 63 shadow dispatches at present 384. At the same present with `r_rtshadows 0` all three were zero. Both exited successfully. A first run recorded 426,636 and 258,263. These counts vary with demo timing. The audit also rejected a copy with zeroed enabled counters. A separate 720p run with the regular shader reached 49 shadow dispatches by present 352. Diagnostic waits make these unsuitable for measuring frame rate.
* [Quake II RTX 1.8.1](https://github.com/NVIDIA/Q2RTX/releases/tag/v1.8.1) selected `VK_KHR_ray_tracing_pipeline` on the same physical GPU. The default `--q2` path observes native calls with the original shaders. The `--q2-540` profile changes only selected compute stages after ray tracing. Each complete `q2demo1` timedemo issued 3,155 trace dispatches. The 50% and 100% baselines used the earlier verification DLL. The five full 75% runs used the same revised DLL.

| Q2RTX internal size | Output | Timed frames | Time | Game-reported mean | First trace grid |
| --- | --- | ---: | ---: | ---: | --- |
| 1280×720 | 1280×720 | 631 | 28.84 s | 21.88 FPS | 640×720×2 |
| 640×360 | 1280×720 | 631 | 8.47 s | 74.48 FPS | 320×360×2 |
| 960×540 original | 1280×720 | incomplete | — | device lost | 480×540×2 |
| 960×540 revised | 1280×720 | 631 | 17.84 s | 35.36 FPS | 480×540×2 |
| 960×540 revised, capture after demo | 1280×720 | 631 | 17.35 s | 36.36 FPS | 480×540×2 |
| 960×540 revised, repeat | 1280×720 | 631 | 17.36 s | 36.34 FPS | 480×540×2 |
| 960×540 revised, repeat | 1280×720 | 631 | 17.39 s | 36.28 FPS | 480×540×2 |
| 960×540 revised, repeat | 1280×720 | 631 | 17.45 s | 36.17 FPS | 480×540×2 |

For full runs the isolated game directory contained the release's shareware data. Run `q2rtx.exe` in that directory with the launcher environment, a fresh homedir and the following options. Change `viewsize` to 100 for native resolution. The wait extends past the end of playback so count only the engine's 631 timed frames. Total presents also include the UI. The standard 50% `--verify` check captured 183 timed frames at 74.97 FPS in the earlier build and 72.76 FPS during the repeat with the revised DLL. `--verify-540` captures a screenshot after 120 waits and continues playback through the end. The separate uninterrupted 75% check used `viewsize 75` and captured after 661 waits.

```text
+set basedir <absolute-game-dir> +set homedir <fresh-output-dir> +set vid_geometry 1280x720 +set vid_fullscreen 0 +set vid_vsync 0 +set s_enable 0 +set sli 0 +set ray_tracing_api pipeline +set viewsize 50 +set developer 1 +set logfile 2 +set timedemo 1 +demo q2demo1 +wait 661 +screenshot +wait 3 +quit
```

An earlier diagnostic DLL recorded `VK_ERROR_DEVICE_LOST` in the 75% run after at least 160 presents. Windows logged NVIDIA events 13 and 153 with `SKEDCHECK19_CTA_REGISTER_CONSUMPTION` at 12:13:40 local time. The unmodified 75% path remains unreliable. Use the explicit post-processing profile for that resolution. The hardware tests establish a workaround for this demo. They cannot isolate a particular driver fault or prove sustained stability. The means cover this demo only. There is no frame-time percentile, sustained 60 FPS qualification or pixel parity result.

## 960×540 profile

On the pinned game and target card the opt-in layer recognizes twelve post-processing modules by signature. It reduces workgroup size and expands the matching dispatch counts to retain pixel coverage. It also aligns temporal upsampling tile loads with nearest-sample rounding, bounds temporal edge reads and iterates all histogram bins. The original ray shaders, game resolution, sample grid and effect settings stay in place. See [run history and limitations](../native-results.md). For gameplay run this command in an ordinary Windows desktop session.

```bat
"%USERPROFILE%\command-build\rt1216-post\command-rt.exe" --q2-540
```

Each full verification requires the 1070 Ti device, all twelve modules, a 480×540×2 first trace grid, at least 631 post dispatches, exactly 3,155 traces and 631 timed frames, a screenshot, clean exit and no layer errors. Check Windows System events independently. A GPU error invalidates the run.

## Build

Use the [pinned upstream sources](https://github.com/Novum/vkQuake/tree/34ae0e8f848ee82df0e688cf78f760fb53c32e67) and [Q2RTX 1.8.1](https://github.com/NVIDIA/Q2RTX/tree/2ab526ae3840a42f0e92a888d0384c8603d0d6ff) with LF endings. Build privately. Shader generation consumes upstream GPL source and the generated variants retain its license. Keep generated code, binaries, game data and captures outside Git. The shader generator checks the input files at CMake configuration time. All eighteen generated SPIR-V variants passed `spirv-val`.

```sh
cmake -S . -B /tmp/rt-shaders -G Ninja -DSHADERS_ONLY=ON -DVKQUAKE_SHADERS=/path/to/vkQuake/Shaders \
  -DQ2_SHADERS=/path/to/Q2RTX/src/refresh/vkpt/shader
cmake --build /tmp/rt-shaders
```

Copy only the eighteen generated headers to a private modules directory for the native x64 MSVC build. In an x64 Developer Command Prompt, with Vulkan headers including `vk_layer.h` and `vk_video` available, use the following commands. Alternatively omit `PREBUILT_MODULES` and supply `VKQUAKE_SHADERS` and `Q2_SHADERS` with glslangValidator and spirv-val on PATH.

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVULKAN_HEADERS=C:/path/to/include -DPREBUILT_MODULES=C:/path/to/modules
cmake --build build
cmake --install build --prefix "%USERPROFILE%\command-build\rt-post-build"
```

Place the official release trees alongside the launcher as `vkq\vkQuake.exe` and `q2\q2rtx.exe`. Put the original Quake 1.06 shareware `pak0.pak` at the launcher root. The pinned executable and pack SHA-256 values are in [launcher.cpp](launcher.cpp). The Windows archives used here were `vkQuake-1.38.0_windows_x64.zip` (SHA-256 `816d983d15ea61ceba1e2fdb0d9c42740beacd36022c353a88c10f23d23cb903`) and `q2rtx-1.8.1-windows.exe` (`9256910a85ae1352cd41842ef9c0d00f0dd915f251a01de8e30e56b6a0605018`).

## Paired CPU replay

Use the [full Linux test build](../README.md) with the reference ICD and libpng. From this source directory build a test-only layer for the CPU. The comparison runs two 15-frame demos on the same private Vulkan driver. The second enables the post-processing changes. This checks visual drift and module selection separately from Windows stability.

```sh
cmake -S . -B "$HOME/post" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLVP_REPLAY=ON \
  -DVKQUAKE_SHADERS="$HOME/vkquake/Shaders" -DQ2_SHADERS="$HOME/q2/src/refresh/vkpt/shader"
cmake --build "$HOME/post"
cmake -DROOT="$HOME/rt-build" -DPOST="$HOME/post" -DQ2RTX="$HOME/q2" -P replay.cmake
```

## Scope

This is a single-device Windows profile for these releases. Unknown query shaders are rejected in translation mode. Do not enable it globally, advertise general Vulkan ray query support, or use it with arbitrary games. Other games, DXR, general SPIR-V translation, Linux NVK execution, the 8-bit lightmap at runtime and the Pi hardware remain unverified. The Windows runs selected the 10-bit lightmap. The game demos establish execution and the control establishes occlusion work. They provide no evidence of visual equivalence to a reference RTX GPU.
