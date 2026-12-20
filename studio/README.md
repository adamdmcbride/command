# Command Engine Studio

**An AI-first game engine.** You say what you want; an AI (Claude, Codex or another agent) builds, plays, checks and fixes the game
through the studio's own tools. The engine exists for four things:

- **The best frame rate**: a steady 60 fps on every machine, with quality adjusting itself to hold it (the Raspberry Pi holds 30 today; 60 is the goal there too).
- **The best quality**: modern lighting (ray-traced shadows, global illumination, path tracing), effects and animation, the best each machine can run.
- **The newest technology**: built on the latest engine, graphics and AI work, kept current.
- **Making games easy to build**: one program, no editor needed; describe the game, and the AI does the building, testing and packaging.
- **Any device, any platform**: from a Raspberry Pi to a gaming PC, on Mac, Windows, Linux, phones and the web.

## World Builder

See the [Studio technology guide](../docs/STUDIO_TECHNOLOGIES.md) for the editor, Flight, Cesium, Terrain3D, Sky3D and the project API index.

Create an editable 256 m world in Studio. The Rust generator plans paths and building sites before drawing the first terrain. A native C++ scene watches the published folder, groups repeated meshes into spatial batches and lets you change individual placements. Use the same `ces` binary for all steps. Run these commands in a fresh parent directory with `ces` on your path.

```sh
ces new_game '{"project":"Cove","kind":"world"}'
cd Cove
ces make '{"what":"world","name":"main","words":"Japanese seaside island town","seed":7,"detail":"terrain"}'
ces make '{"what":"world","name":"main","words":"Japanese seaside island town","seed":7,"detail":"settlement"}'
ces make '{"what":"world","name":"main","words":"Japanese seaside island town","seed":7,"detail":"full","triangle_limit":6000000}'
ces play '{"steps":[{"until":"report().ready","most":3600},{"eval":"frame(1)"},{"wait":20},{"eval":"report()"}],"picture":"district"}'
ces stop
ces --path "$PWD"
```

You can start with full detail. A terrain preview skips models, settlement adds buildings and props, and full adds vegetation and rocks. Keep the prompt, seed and landmark budget fixed to compare stages. Local kits and project overrides supply the art. Check `missing_kits` for unavailable items. Generating a reduced preview over an existing full world is blocked. Use a different name for variants and call `open_world("variant")` in a Play step.

| Input | Action |
| --- | --- |
| Space | Cycle overview, district and close cameras |
| 1 through 4, H | Colour, instances, normals, depth. H hides controls |
| O | Object mode. Click to select and drag to orbit |
| Wheel, middle drag | Zoom, pan |
| T, then Tab | Cycle raise, lower, level and smooth |
| F in the editor | Fly around the current focus on the edited terrain. F or Esc restores the camera. During a match F recruits instead. |
| B, then Tab | Cycle meadow, sand, rock and snow |
| D | Grade and paint a road along a freehand path |
| Left drag, right drag in a brush mode | Draw one stroke on release, orbit |
| [ and ], minus and plus | Brush radius in metres, sculpt strength |
| P, G | Play the current map, toggle startup between Play and Editor |
| Tab or Shift+Tab, Shift+click | Choose a model and place a copy |
| Right click, R, Delete | Move, rotate 15 degrees, remove |
| Z, Esc, S | Undo one edit, leave the current tool or discard unsaved edits in object mode, save |

The preview line follows the ground. Draw a road at least a metre long. Its width is twice the brush radius. A road grades the earth and changes the surface. It can run underwater and does not build a bridge. Biome painting changes colour and material weights and leaves hand-placed models intact. Stroke data lives in the manifest. The map, battle and static export reuse the same underlying metre grid. The renderer adds fine rock detail.

### Play a skirmish

Press **P** even with unsaved edits. **G** followed by **S** makes the world open directly into a match. To generate a playable starting project from scratch, run the following in a fresh directory.

```sh
ces new_game '{"project":"Frontier","kind":"world"}'
cd Frontier
ces make '{"what":"world","name":"main","words":"green valley","seed":19,"detail":"full","skirmish":true}'
ces --path "$PWD"
```

The generator looks for two dry starting areas at least 64 metres apart with space for tanks and a connected route. If no route exists, open in Editor mode and reshape the terrain. The match uses CommandBattle at 30 simulation ticks per second. Scenery in the deployment corridor is hidden during play and restored on exit. Other props are decorative.

Blue starts with four tanks selected. Click one to select it or press **A** for all. Right-click dry ground to fight along the way, or right-click an enemy to focus fire. Capture the three gold depots by bringing a tank within 10 metres. Each uncontested depot pays two extra supplies per second until captured by the other team. **F** spends 30 supplies to deploy a tank near HQ if there is room. The cap is 20 tanks per side. Destroy the red HQ and defend yours. **Space** centres the view. **P** or **Esc** leaves the match and preserves the map. Start a new match with **P**.

For automation use `stroke("road", PackedVector2Array([Vector2(-20,0),Vector2(20,5)]), 3)`, `skirmish()`, `orders(report().battle.enemy)`, `recruit()` and `leave_match()`. The winner field is -1 during play, 0 for blue, 1 for red or 2 for a draw.

Save keeps the previous manifest in `worlds/main/.versions`. A saved edit protects that world from regeneration. To recover a revision, close the editor, keep a copy of the current manifest and restore the chosen backup as `world.json` before reopening. Use `ces build '{"world":"main","kind":"glb"}'` for a static export. Keep the project folder for future editing.

For comparisons, reuse the same camera number and picture size for every revision. `report()` counts base model triangles once per mesh and once per placement. It reports terrain separately under `ground`. The optional generation limit applies to the placed model count in triangles. Use a live Play profile for GPU time. Models and batches alone cannot tell you frame time or draw calls.

The workflow draws on [Newzil's MIT-licensed 3DWorldBuilding.skill](https://github.com/Newzil-git/3DWorldBuilding.skill) for progressive previews, asset reuse and matched views. Studio uses its own generator, editor and renderer. No Blender installation is needed.

After building Studio, run `COMMAND_TEST_STUDIO="$PWD/dist/ces" cargo test --release --test world_builder -- --ignored` from `studio/` for a headless edit, save, reopen and export check.

## How it picks the best picture for each machine

**The adaptive graph** (`binding/adaptive_graph.h`, `binding/geometry_choice.h`) runs inside every game while it plays.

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
- The same graph also works inside Mesa itself for any Vulkan program, not only ours (`engine/mesa_graph.cpp`).
  vkQuake ran at 817 fps on it, against 374 on MoltenVK.

**What is not done yet**

- So far the native jobs win only a few: in most timed runs Mesa's own path was as fast, and the graph kept it. Whole frames are
  not yet reliably faster than native Metal (one battle scene is 3% behind).
- On Windows, Dozen draws identical images on NVIDIA, Intel and AMD cards, but its speed on real PCs is not measured yet, so the
  release does not use it.
- More choices are coming:
  - path tracing, ReSTIR lighting and the SGSR upscaler as live graph choices (today the traced sun is chosen at load time)
  - continuous render scale
  - batching Vulkan submissions into single Metal commits
  - a GPU-picking service

See [desktop packages](release/README.md) for installation, platform limits and build instructions.
The Windows updater checks stable GitHub releases. The release has no log upload endpoint.

## For developers

One program, `ces`: a game engine that an AI drives. Plan: `docs/COMMAND_ENGINE_STUDIO_PLAN.md`.

- `src/` (Rust): `tools/` (an MCP server, `ces mcp`, and the same tools on the command line, `ces play '{"steps":[...]}'`),
  `physics/` (Box3D, in `box3d/`, behind our own calls: every shape, joints, walkers, rays, sweeps, saves; threaded, the same bits with any number of threads) and `models/`
  (shapes, cutting, bevels, smoothing), `anim/` (people and other bodies that walk), `land/` (hills made by rules), `paths/` (ways, crowds) and `minds/` (game AI).
- The [gameplay add-on interface](GAMEPLAY_ADDONS.md) lets installed adapters launch games and verify recordings. The bundled Beyond All Reason / Recoil adapter supports replay verification. BAR Play is disabled.
- `battle/`: builds Command's battle simulation (`../sim/core`, the same code Command runs) into `ces`, as `CommandBattle`.
- `graphics/`: `world/` (crowds, ground, plants, icons, fog) and `effects/` (explosions, weapons, fire, shields). C++, built into `ces`.
- `script/`: games as a scene and rules in JavaScript (QuickJS-ng), the same in the app and in a browser; saving and loading.
- `web/`: those games as web pages.
- `binding/` (C++): those as the classes games use, `CommandPhysics`, `CommandModel`, `CommandLand` and the rest; `CommandDriver`, which runs inside a game for
  the tools; reading pictures, sounds and models.
- `engine/`: puts all of that into our Godot, without its editor.
- `template/`: what `new_game` makes, with the instructions agents read. `examples/`: games made with it.

`./build.sh` makes the program, with an engine made by `engine/kit.sh` (see `engine/README.md`). `cargo test` runs the Rust tests. For local play and Mac export,
use the reviewed Studio app directly with `COMMAND_ENGINE` unset. Separate tools builds require
[compile-time approval for an external app](engine/MAC_MESA.md#separate-tools-build). A loose player is ineligible.

A game that `ces` runs (`play`, `check`, `model`, an import) is shut in by macOS's own sandbox (`src/tools/shut_in.sb`), as its code may be anyone's. It can write in
its own folder only (not its notes to agents, nor links), and Metal's cache of shaders; read that, the system and no one's files; start no programs; talk to this Mac only.
Not shut in: a game that `build` made, as any app; what a game uses up of the machine's time and memory; other servers on this Mac, which it can reach; what it shows or says (what a person playing says
is asked by `ces` itself, in a window of the system's). `ces`'s own reading and writing goes through no link in a game (`src/tools/own.rs`).
If `ces` itself runs in a sandbox, that one holds its games in place of this. Only open trusted projects on Windows and Linux, where game code runs with your permissions.

The Studio desktop targets are Apple Silicon, Windows x64 and Linux x86-64 and ARM64. Apple mobile and TV targets require separate export kits. Physics does not sit behind Godot's body nodes (those use Jolt:
`physics/3d/physics_engine="Jolt Physics"`).

Known fault in our Godot build (9ff4d4b22, also the 5e9eb3201 build): on Metal with Forward+, a scene of one sun, a floor and a
box gets no sun shadow. Stock Godot, the Mobile renderer and Vulkan draw it. New games turn the ray-traced sun off
(`rendering/lights_and_shadows/directional_shadow/ray_traced=false`) until that is fixed.

Licence: the GNU GPL, version 3 or any later one (`LICENSE`), with others' work as `THIRD_PARTY.md` lists. Code that is GPL "v2 or later" (Command's
`sim/`, Recoil's) may come in; code that is version 2 alone may not, as some of what is already here (Apache-2.0) does not go with it.
No game's content is here: art, models, unit lists and rules of one game belong to that game.

### Build All

For an existing game, run `ces build '{"project":"/absolute/project","kind":"all"}'` or use the same
arguments in the MCP build tool. Studio exports with the available kits, lists missing kits and returns
per-target errors. Run the selected Studio app. Keep the native Mac kit out of COMMAND_KITS.
For `kind=all`, Studio checks the Mac plans and stages Linux and Windows inputs privately before project preparation.
An invalid kit stops export. A missing optional kit stays unavailable. Errors after preparation can leave partial output.
Foreign Mac payloads require pinned profile siblings and do not run on the host during export.
Keep each launcher, its .profiles file and siblings together. Studio resolves a verified sibling before
the game enters its single-program sandbox. A standalone exported launcher carries its own digest pins.

For source builds, run `./build.sh all --dry-run` to see the local targets, missing prerequisites and proposed profiles.
Run `./build.sh all --output target/release-01 --project /absolute/project` to build the available kits and export
the project with the approved Studio app selected for each target. The host export has its own `app` row.
Stage an imported host kit without `--project`. It cannot supply the export worker. The output must be fresh.
Project exports use the existing project build directory and can replace prior exports. Inspect `report.json` for
individual results. A successful partial build leaves unavailable platforms listed. Physical checks remain separate.

| Kit | Baseline and optional variants | Input |
| --- | --- | --- |
| mac | arm64, M3, M5 | KIT |
| mac-intel | x86_64, x86-64-v3 | KIT-intel from a separate ARCH=x86_64 kit.sh mac run |
| windows | x86_64, x86-64-v3 | KIT-windows or approved prebuilt runtimes |
| pi | arm64, Cortex-A76 | KIT-portable-pi and KIT-pi, or approved prebuilt runtimes |
| linux, linux-arm | x86_64 with v3, arm64 with Pi 5 A76 | approved prebuilt runtimes |
| ios, tvos and their simulators | arm64 | existing per-SDK kits |
| page | wasm32 | bun and Rust web target, JavaScript rules |

KIT is the usual base path from build.sh. Prepare independent baseline engine kits in dedicated checkouts.
For Pi use `engine/pi-wrappers.sh DIR PYTHON generic` for the portable kit and the default wrapper for A76.
Use a baseline cross-linker for the selector, e.g. CES_PI_LINKER pointing at the generic clang wrapper.
CES_LINUX_LINKER and CES_LINUX_ARM_LINKER serve the generic Linux targets. Windows cross-builds use LLVM MinGW.
The mac and mac-intel exports check each library with lipo and use separate output folders.
Only a native app runs the launch smoke check. Cross-architecture exports mark that check unverified.
Intel macOS needs an x86_64 kit. Linux needs supplied dynamic glibc executables with matching loader paths.
An ELF header alone cannot distinguish a Pi build from a generic ARM64 build. Keep the two manifests distinct.
The build profiles tune Studio Rust and presentation C++ over the supplied engine. Battle CMake retains
its strict simulation settings. Build All does not rebuild Godot, install SDKs, sign for distribution or select a GPU.
The Pi export retains its V3DV check. Use the same data pack for the CPU variants within each kit.

### Pi asset cooking

For Pi Vulkan exports with `build` (kind `pi` or the Pi part of `all`) or `pi_check`,
`frame_queue` requests 2–3 queued frames and `swapchain` requests 2–4 images.
Omit either to preserve its project setting. The surface may limit the actual image count.
These options require the Pi graphics profile and are incompatible with GLES.

The Pi build and pi_check accept an asset preset via `target` (pi5 by default, steam-deck, mac,
windows or web). It changes asset settings only. The Pi 5 default caps the long edge at 2048
and requests ETC2 for pictures at least 256 pixels on both sides after resizing. Narrow UI art
stays lossless. Set `max_texture` to 0 for the 7680 device limit. Set `texture_format` to
`etc2_astc`, `s3tc_bptc` or `none` instead of the legacy `textures` option. Check S3TC support
on the intended device before using a desktop preset. Legacy `textures: keep` uses the device
limit unless a cap is supplied. Original images remain intact. The next
normal import restores the derived cache. Board overrides include `chunk_size` (64 or larger),
`chunk_range` (0 disables distance culling) and `impostor_px` (1 or larger).
The Pi profile accepts a 3D scale from 2/3 through 1 for a 1080p output. HUD sizing stays independent.

An optional `prebake_script` under `[studio]` in project.godot runs inside Studio's project sandbox.
It needs a GPU and project content. Studio passes `--out` with a fresh directory and ships the
result beside the executable in `prebaked/`. A failed script or empty output stops the export.
Use Studio 4.8 stable with its Mesa/Vulkan kit for both import and baking.

Use `--inputs runtimes.json` to replace complete desktop target groups with trusted builds. Add `--inputs-only`
for staging and testing the launchers without any Studio source builds. A minimal input looks like this.

```json
{"windows":{"portable":{"path":"/absolute/base.exe","sha256":"<64 hex digits>","abi":"6935"},
            "avx2":{"path":"/absolute/v3.exe","sha256":"<64 hex digits>","abi":"6935"}}}
```

The ABI label and compiler profile are attestations from the builder. Check them against production records
before supplying the manifest. Build All verifies file format, architecture, digest and matching ABI labels.
The baseline launcher verifies pins again before execution with shasum, sha256sum or Windows certutil.
It checks the full x86-64-v3 feature list including FMA and BMI, Apple chip family, or Pi 5 model and all A76 cores.
Unknown CPUs and missing or altered optional binaries use portable. No compatible verified runtime means launch fails.
Use `COMMAND_SHOW_RUNTIME=1` for a trace and `--command-portable` as the first launcher argument or
`COMMAND_PORTABLE=1` to force baseline. Pass `--main-pack` to override the adjacent pack.

On macOS, ship only one default pack for Command Engine Studio. If both `studio.pck` and
`Command Engine Studio.pck` are present, the launcher requires `--main-pack FILE` first,
optionally preceded by one of `--headless`, `--windowed` or `--path PROJECT`. Use a path
that starts with a directory or file name, or prefix a name starting with a dash with `./`.
If the game itself needs a `--main-pack` argument, put the `--` or `++` separator
immediately after the pack file so the launcher can distinguish it from an option value.

Run `cargo test --offline --locked --manifest-path engine/host/Cargo.toml --target-dir target/host`
to check the Rust planner and launcher. On Unix, set `CES_SELECTOR_CASES` to an absolute path
to run additional selector cases from JSON. The native host test suite covers the standard desktop matrix.
The first invocation of `./build.sh all` compiles the Rust tool. A dry run may update Cargo's cache
and leaves the requested output alone. Page templates alone do not count as a successful kit build.
Repeated options, ambiguous input names and invalid declared variants fail before staging.
The Rust host uses the existing Studio runtime selector for each project export.

For an authorized private Mac smoke, unset `COMMAND_ENGINE` and run
`CES_TEST_MAC_APP=1 cargo test --release --offline --locked --test mac_exports -- --exact --ignored installed_studio_exports_portable`
from `studio/`. Confirm the result lists exactly one pass.
The [Studio selector](../docs/STUDIO_RUNTIME_SELECTION.md) requires a reviewed local receipt.
This test also needs `mac_package.files` covering the signed app, launcher, portable and M5 players,
profile list and graphics payload. It invokes Studio directly, builds a temporary project with
`kind=app`, checks signatures and graphics files, then starts the exported portable player headlessly.
It leaves the cross-target Build All matrix and GPU qualification to separate checks.
