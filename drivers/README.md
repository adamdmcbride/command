# Graphics drivers and libraries

These sources are included in the public checkout. Building Studio from the
[project instructions](../README.md) does not require re-exporting them.

Maintainers with the original source repositories can reproduce a reviewed
snapshot from the project root with
`python3 -IB scripts/export_command_drivers.py OUT --replay drivers/MANIFEST.json`.
Use a new directory and supply `--os`, `--engine` and `--haswell` for the original
Git checkouts containing the recorded commits. Replay checks the source mapping,
file counts and exclusions. Compare file bytes and modes against the tracked
tree separately. This README is maintained outside the export.

The graphics drivers and libraries built for Command Engine Studio. They are shared with Command OS, our Linux for the Raspberry Pi 5 and older Intel Macs: kept in Command OS (and, for the Mac and Windows Mesa forks, in Command Engine) and copied here by `scripts/export_command_drivers.py` (in the Command Engine repository). `MANIFEST.json` names the branch and commit every folder came from, and lists what was left out.

Most of this is our patches on upstream projects, each to be applied to the base its own README names. `haswell-graphics` is our own library.

| Folder | What it is | Upstream base | Licence |
|---|---|---|---|
| `mesa/pi5-command` | Command Mesa for the Pi 5's V3DV: Vulkan 1.4, push descriptors, pipeline-cache fixes, render-only WSI (patches 0001–0008, tools, shaders) | Mesa main `2054aebe68a` (27.0.0-devel) | MIT |
| `mesa/pi5/` | The Pi 5 driver lanes: `base` and `combined` series, `vk14` (Vulkan 1.4), `perf`, `standards` (texture formats, KWin and swapchain patches), `gl46` (OpenGL 4.6 on V3D), `vkvideo`, `opencl` (rusticl), `hw`, `khronos` (OpenVX), `fp16` (half-float pairs), `pi-driver-m5` (binner wait, depth/stencil framebuffer fetch) | Mesa `5040b58efe5` + `combined/next`; see each README | MIT |
| `mesa/mac-windows-forks` | Our Mesa forks for Mac and Windows as git bundles: KosmicKrisp `command-layer` (native Metal hand-off, the driver the Mac kit ships) and `command-layer-rt` (ray tracing, Metal objects), and `under-1` (Dozen fixes: own shader signing, 16-bit and buffer fixes; glvk, Vulkan on OpenGL). The README says how to restore and build them | Mesa main `c986c2d8a62` | MIT |
| `mesa/pi5-v3dv-experiments` | V3DV experiments and tools (merge-request trials, descriptor stages, depth tile fetch, benchmarks) | Mesa; see README | MIT / GPL-3.0 tools |
| `mesa/shared-nir`, `mesa/shared`, `mesa/videocore-vii`, `mesa/experiments`, `mesa/pi5-default` | Shared NIR/SPIR-V and core patches, VideoCore VII half-float extract, Iris ray-query trials, the Pi's default-Mesa installer | Mesa | MIT |
| `mesa/intel/` | Intel Haswell (Iris 5100) lanes: `gl` (crocus, rusticl), `vulkan` (HasVK), `perf`, `shared`, `experiments/iris16` (hardware trial patches) | Mesa; see each README | MIT |
| `intel/macbookpro11-upscale` | Intel MacBook upscaling: HasVK global-load merge, i915 panel-fitter filter (kernel), a benchmark | Mesa, Linux | MIT / GPL-2.0 |
| `mesa/ray-query` | Ray queries for V3DV, NVK and Lavapipe, and a Vulkan compute layer | Mesa `4e819fca` | MIT |
| `mesa/pi5-vk14-early`, `mesa/cachefix`, `mesa/deckard-27` | Earlier Vulkan 1.4 and cache-fix series; native DRM driver choice on Mesa 27 | Mesa `4e819fca` | MIT |
| `kernel/v3d-gpuvm` | V3D GPU virtual memory: Linux kernel and Mesa sides | Linux 7.4-rc6, Mesa | GPL-2.0 (kernel), MIT (Mesa) |
| `kernel/pi5` | Pi 5 kernel: V3D backports, syncobj timeline, and `board/r26`, the Command OS board kernel patch and its exact config | Linux 7.4-rc6 `292ac9b693fa` | GPL-2.0 |
| `kernel/valve-pi5` | Display and platform patches for the Pi 5 on Valve's kernel (vc4/HVS, clocks, async, HEVC, RP1) and board files | Valve's kernel; see README | GPL-2.0 |
| `pi5/egpu`, `pi5/display-memory` | External GPUs on the Pi 5 (NVK WSI, TTM, a selector) and display memory | Linux, Mesa | GPL-2.0 / MIT |
| `gamescope` | Gamescope patches; `gamescope/pi5`: keep scan-out on the seat, Wayland buffers, linear-modifier fallback | Gamescope 3.16.30-4 `ad2763da` | BSD-2 |
| `kwin/display-scaler` | KWin patches: zero-copy presentation, plane scaling, swapchain trims | KWin; see README | GPL-2.0 |
| `compat/pi5` | FEX and Xwayland GLX compatibility patches | FEX, Xwayland | MIT / X11 |
| `pi5/pi-gpu` | GPU selection on the Pi | ours | GPL-3.0 |
| `present/direct-present` | Direct presentation policy (which frames skip the compositor) | ours | GPL-3.0 |
| `haswell-graphics` | C++17 SPIR-V shader compatibility for Haswell GPUs | ours | BSD-2 |

The Mesa layer the engine itself uses (the in-driver graph, direct Metal presentation, Metal 4 and DirectX 12 shadow draws, KosmicKrisp and Dozen kits) is in `studio/engine/` (`mesa_graph.cpp`, `mesa-graph.patch`, `shadow-*.patch`, `present*.patch`, `windows_dozen*`, `mesa_kit.py`).

Patches keep their upstream's licence, so they can go back upstream. Our own tools here are GPL-3.0-or-later, like the studio, unless a file says otherwise.

Left out on purpose: run receipts and results (screenshots, host logs), old patch versions, agents' notes, probe kits not meant for handover, ssh and network files, signing material, Apple and Valve binaries. Tests that run games (for example Quake II RTX) use a copy you install yourself; no game files are included.

**By platform:** Raspberry Pi 5 (Linux arm64): `mesa/pi5*`, `kernel/*`, `pi5/*`, `gamescope`, `kwin`, `compat`. Intel Macs on Linux (x86_64): `mesa/intel`, `intel/`, `haswell-graphics`; NVIDIA, AMD and software rendering on Linux: `mesa/ray-query`. macOS arm64: `mesa/mac-windows-forks` (KosmicKrisp) and `studio/engine/`. Windows x86_64: `mesa/mac-windows-forks` (`under-1`, Dozen) and `studio/engine/windows_dozen*`. Intel Macs on macOS: the Metal presentation and timing parts of `haswell-graphics`. There is nothing yet for Windows on ARM.
