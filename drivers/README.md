# Graphics drivers and libraries

The graphics drivers and libraries built for Command Engine Studio. They are shared with Command OS, our Linux for the Raspberry Pi 5 and older Intel Macs: one source, kept in Command OS and copied here by `scripts/export_command_drivers.py` (in the Command Engine repository). `MANIFEST.json` names the branch and commit every folder came from, and lists what was left out.

Most of this is our patches on upstream projects, each to be applied to the base its own README names. `haswell-graphics` is our own library.

| Folder | What it is | Upstream base | Licence |
|---|---|---|---|
| `mesa/pi5-command` | Command Mesa for the Pi 5's V3DV: Vulkan 1.4, push descriptors, pipeline-cache fixes, render-only WSI (patches 0001–0008, tools, shaders) | Mesa main `2054aebe68a` (27.0.0-devel) | MIT |
| `mesa/pi5/` | The Pi 5 driver lanes: `base` and `combined` series, `vk14` (Vulkan 1.4), `perf`, `standards` (texture formats, KWin and swapchain patches), `gl46` (OpenGL 4.6 on V3D), `vkvideo`, `opencl` (rusticl), `hw`, `khronos` (OpenVX) | Mesa `5040b58efe5` + `combined/next` | MIT |
| `mesa/intel/` | Intel Haswell (Iris 5100) lanes: `gl` (crocus, rusticl), `vulkan` (HasVK), `perf`, `shared` | Mesa; see each README | MIT |
| `mesa/ray-query` | Ray queries for V3DV, NVK and Lavapipe, and a Vulkan compute layer | Mesa `4e819fca` | MIT |
| `mesa/pi5-vk14-early`, `mesa/cachefix`, `mesa/deckard-27` | Earlier Vulkan 1.4 and cache-fix series; native DRM driver choice on Mesa 27 | Mesa `4e819fca` | MIT |
| `kernel/v3d-gpuvm` | V3D GPU virtual memory: Linux kernel and Mesa sides | Linux 7.4-rc6, Mesa | GPL-2.0 (kernel), MIT (Mesa) |
| `pi5/egpu`, `pi5/display-memory` | External GPUs on the Pi 5 (NVK WSI, TTM, a selector) and display memory | Linux, Mesa | GPL-2.0 / MIT |
| `gamescope` | Gamescope patches | Gamescope 3.16.30-4 `ad2763da` | BSD-2 |
| `haswell-graphics` | C++17 SPIR-V shader compatibility for Haswell GPUs | ours | BSD-2 |

The Mesa layer the engine itself uses (the in-driver graph, direct Metal presentation, Metal 4 and DirectX 12 shadow draws, KosmicKrisp and Dozen kits) is in `studio/engine/` (`mesa_graph.cpp`, `mesa-graph.patch`, `shadow-*.patch`, `present*.patch`, `windows_dozen*`, `mesa_kit.py`).

Patches keep their upstream's licence, so they can go back upstream. Our own tools here are GPL-3.0-or-later, like the studio, unless a file says otherwise.

Left out on purpose: run receipts and results (screenshots, host logs), old patch versions, agents' notes, probe kits not meant for handover, ssh and network files, signing material, Apple and Valve binaries. Tests that run games (for example Quake II RTX) use a copy you install yourself; no game files are included.
