# Command Engine Studio

**An AI-first game engine.** You say what you want; an AI (Claude, Codex or another agent) builds, plays, checks and fixes the game
through the studio's own tools. The engine exists for four things:

- **The best frame rate**: a steady 60 fps on every machine, with quality adjusting itself to hold it (the Raspberry Pi holds 30 today; 60 is the goal there too).
- **The best quality**: modern lighting (ray-traced shadows, global illumination, path tracing), effects and animation, the best each machine can run.
- **The newest technology**: built on the latest engine, graphics and AI work, kept current.
- **Making games easy to build**: one program, no editor needed; describe the game, and the AI does the building, testing and packaging.
- **Any device, any platform**: from a Raspberry Pi to a gaming PC, on Mac, Windows, Linux, phones and the web.

## How it picks the best picture for each machine

**The adaptive graph** (`studio/binding/adaptive_graph.h`, `studio/binding/geometry_choice.h`) runs inside every game while it plays.

- *What it measures.* At start it records the GPU, driver, features, limits and formats. Every frame it reads the frame time, CPU main
  and render time, and GPU time, and it notes the slowest frame in each window. Machines without GPU timers fall back to frame time.
- *What it controls, live.* Thirteen kinds of work: draw distance, render size, shadows, shadow detail, mirrors and reflections,
  effects, indirect light, ambient occlusion, fog volume, grass and water waves. When the GPU runs short it first lowers what you can't
  see (shadow-caster detail, then half-size reflections, indirect light and occlusion, then a coarser fog grid). It restores them as
  soon as there is time to spare. Nothing visible in the current view is lowered for speed; only overheating can force that.
- *How the same picture is drawn faster.* It also races different ways of drawing the identical image against each other on this machine:
  - tiled vs split geometry
  - light clusters vs per-object light lists
  - a depth prepass vs combined depth
  - tonemapping as a subpass vs a separate pass
  - one shadow atlas vs separate cascades
  - specialised shader variants
  - screen copies by shader, Vulkan transfer or Metal blit
- *How it decides.* Each choice is timed A/B/B/A after a warm-up, nine samples a window. A choice wins only if it is faster by more
  than 0.1 ms, 5% and twice the measurement noise, with no worse slowest frame. Spikes cancel a trial, and settled choices are
  re-tested every minute. The target is a steady 60 fps (30 on a Raspberry Pi), even on 120 Hz screens, so the spare time goes to quality.
- *Upscaling.* It chooses between off, FSR 1, FSR 2 and MetalFX (MetalFX is still being qualified).

**Measured** on an M5 Max at 3456×2234 with no frame cap, on an effects-heavy scene: 154 fps with the graph, against 131 fps on
Mesa alone and 152 fps on hand-written native Metal. At a 60 fps cap, live matches held a 99th-percentile frame of 16.8 ms.

## Open source first, native drivers where they win

The aim is that everything draws through Vulkan on open-source **Mesa** drivers. Today that is V3DV on the Raspberry Pi 5 and
KosmicKrisp (over Metal) on Mac builds made with the Mesa kit. Dozen (over DirectX 12) on Windows is a trial: the released Windows
build still uses the graphics card's own Vulkan driver. On top of that, our Mesa changes let one frame mix work:

- The same frame and command buffer can run selected jobs directly on the native API: Metal 4 or DirectX 12 shadow draws, and Metal
  compute for reflection and fog history, reflection tracing, fog and the final copy. The graph times the Mesa and native versions
  of each job on the machine and keeps whichever is faster. If the native path refuses, it falls back to Mesa automatically.
  Images match byte for byte either way.
- Presentation goes straight to the Metal drawable. On a 583-frame test, driver submissions fell from 3,624 to 1,875 and
  semaphore waits from 1,764 to 15.
- The same graph also works inside Mesa itself for any Vulkan program, not only ours (`studio/engine/mesa_graph.cpp`).
  vkQuake ran at 817 fps on it, against 374 on MoltenVK.

**What is not done yet**

- So far the native jobs win only a few: in most timed runs Mesa's own path was as fast, and the graph kept it. Whole frames are
  not yet reliably faster than native Metal (one battle scene is 3% behind).
- On Windows, Dozen draws identical images on NVIDIA, Intel and AMD cards, but the direct Vulkan path was faster on all three in the 4K lighting test, so the
  release does not use it.
- More choices are coming:
  - path tracing, ReSTIR lighting and the SGSR upscaler as live graph choices (today the traced sun is chosen at load time)
  - continuous render scale
  - batching Vulkan submissions into single Metal commits
  - a GPU-picking service

## Install Studio

Choose a [Studio release](https://github.com/adamdmcbride/command/releases)
for Windows x64, Apple Silicon, Debian x86-64 or Debian ARM64 including Raspberry Pi 5.
Windows Setup includes the updater. See the [desktop guide](studio/release/README.md)
for installation, graphics requirements and optional AI tools.

**Full feature list:** [`docs/STUDIO_FEATURES.md`](docs/STUDIO_FEATURES.md).

## What is in this repository

Everything needed to build the studio, with no private inputs:

| Folder | What it is | Licence |
|---|---|---|
| `studio/` | Command Engine Studio: `ces` (AI tools and MCP server, physics, models, animation, land, paths, game AI, scripting), the C++ binding and graphics, the studio window, the engine kit scripts, the Windows release tools. Details: [`studio/README.md`](studio/README.md). | GPL-3.0-or-later |
| `godot-engine/` | Our Godot engine source at commit `bf7a302aab` (upstream Godot 4.8-stable with our ray tracing, path tracing, ReSTIR, Metal 4, MetalFX, Mesa-layer hand-off and other changes; the history of changes is in `tools/command-godot/GodotSource`). The studio builds it without the editor. | MIT (Godot's own) |
| `sim/` | Command's native battle simulation, built into `ces` as `CommandBattle`. Its movement rules are ported from Recoil's GPL source. | GPL-2.0-or-later |
| `dispatcher/` | The native work dispatcher the graphics use. | GPL-3.0-or-later, as the studio |
| `drivers/` | The graphics drivers and libraries we built (Mesa for the Pi 5 and Intel Haswell, ray queries, OpenGL 4.6 and Vulkan 1.4 on V3D, OpenCL, kernel V3D memory, Gamescope, haswell-graphics), shared with Command OS. Details: [`drivers/README.md`](drivers/README.md). | MIT / GPL-2.0 / BSD-2 per upstream |
| `tools/command-godot/` | The engine pin (`GodotRevision`) and its lineage (`GodotSource`). | |
| `scripts/`, `docs/`, `godot/foundation/` | Build scripts, documentation, shader limits and the shared asset graph for the Mac graphics kit. | |

Game art and game data are not included. Scenarios in `sim/scenarios` name data folders (`data.nosync`) that you supply yourself.

## Building from source

### Apple Silicon

Start in an empty folder with a path that contains no spaces. Use a Git
clone so the build can reconstruct and check the pinned Godot tree. A
shallow clone works. The source ZIP lacks the Git objects.

Install Xcode with its macOS SDK, Git, Python 3.11 or newer, SCons 4,
CMake, Rust with Cargo and rustup, Bun and LLVM with the WebAssembly
backend. Make sure `python3`, `scons`, `cmake`, `rustc`, `cargo` and
`bun` are on PATH. The example uses Homebrew LLVM for WebAssembly and
Xcode for native compilation. Set `CLANG` to your LLVM clang if you use
another installation.

```sh
git clone --depth 1 https://github.com/adamdmcbride/command.git
cd command
rustup target add wasm32-unknown-unknown
export CLANG="$(brew --prefix llvm)/bin/clang"
export SDKROOT="$(xcrun --sdk macosx --show-sdk-path)"
rustc --edition=2021 tools/command-godot/build-mac.rs -o ../build-mac
../build-mac ../command-work
```

Use a new directory for `command-work`. The helper checks the committed
sources, fetches the locked crates and pinned public godot-cpp bindings,
and recreates the Godot checkout from this repository. The kit builder
fetches Zylann's public godot_voxel module. It extracts a link command
before the Studio libraries exist, so that intermediate link can report
missing Studio symbols. The final link must succeed and print the engine
version. The executable is `studio/dist/ces`. It includes the native
simulation, C++ bindings, Rust tools and web exporter.

After the executable passes its version check, the helper removes intermediate
`.o` and `.a` files in the new checkout's `studio-godot/bin/obj/`. The linked kit,
source, build logs and Studio executable remain available. Set
`KEEP_GODOT_OBJECTS=1` before running the helper to keep SCons objects for
incremental Godot builds. Failed builds retain their intermediates for diagnosis.

To rebuild after Studio-only edits, keep the same `CLANG` and run from
the repository root with the generated dependencies:

```sh
work="$(cd ../command-work && pwd)"
export GODOT_CPP="$work/studio-cpp"
export GODOT_API="$GODOT_CPP/gdextension/extension_api-4-8.json"
export KIT="$work/studio-godot/bin/kit"
studio/build.sh mac
```

### Check the build

Run these from the repository root. The starter path must be new.

```sh
cargo test --manifest-path studio/Cargo.toml --release --locked --offline --lib --test anim
OUT="$(mktemp -d)" studio/upscale/checkerboard/run.sh cpu
studio/dist/ces new_game '{"project":"../public-starter","kind":"3d"}'
studio/dist/ces check '{"project":"../public-starter"}'
```

The internal `studio/gate.sh` also compares components to the separate
Command game repository and checks a Quake II example with an external
map. Neither is a build input. Optional AI models, game assets and
installer signing credentials are separate from the engine source.

### Other targets

Use the platform toolchains and kit names in the [engine guide](studio/engine/README.md).
Run `kit.sh` from a dedicated Godot checkout and `studio/build.sh` from
this repository with the same target. For example, use `linux` for
x86-64 and `pi` for ARM64. Windows uses LLVM-MinGW on a Mac.
See the [pin guide](studio/engine/pin-1219/README.md) for the eight
target trees and [Windows packaging](docs/STUDIO_WINDOWS_RELEASE.md)
for installer steps.

## Changes since the 0.3.1 Windows installer

The source includes World Builder, Flight, adaptive rendering, BSP lighting,
SGSR, a visible screen-mipmap check, Vulkan pipeline recovery and the
updated traced-lighting fork. Full-resolution reflections remain the default.
See [the Studio guide](studio/README.md) for examples and platform requirements.
The game export targets and the platforms that can run Studio differ.
Check [Releases](https://github.com/adamdmcbride/command/releases) for installers.
