# Command Engine Studio: what it adds

The current source uses `bf7a302aab` and the reviewed [platform recipes](../studio/engine/pin-1219/README.md). The release history below describes earlier builds. See [Studio](../studio/README.md) for World Builder, Flight and BSP support.


This list covers what Command Engine Studio adds beyond stock Godot 4.x, Blender and three.js.
Each line points to where it can be checked.

- Studio pointers are paths in this repository, for example `studio/src/tools/list.rs`.
- Engine pointers are paths or commits in our Godot engine at `13c17c4d7`. It is upstream Godot 4.8-stable (`6b1d9928daa`) plus our renderer work in `f2a9a2e70` and the merge `13c17c4d7`. The public repository carries it as `godot-engine/`, and `tools/command-godot/GodotRevision` pins it.
- Tags used below: **off by default**, **opt-in**, **experimental**, **branch-only**, **Mac-only** and **Windows-only**. A line with no tag is on and in use.

## What makes it different

- **AI-first.** There is one program, `ces`, and no editor. An AI agent makes, plays, checks, fixes and packages games through MCP tools or the same tools on the command line (`studio/src/tools/list.rs`, `studio/README.md`).
- **The engine tests its own games.** Runs repeat exactly. The engine can replay a run up to the first frame where a condition is true, watch values change, save tests and report what looks wrong in words (`studio/src/tools/list.rs`, `studio/binding/command_driver.cpp`).
- **An adaptive graph chooses the picture on each machine.** It measures every frame, lowers what can't be seen when the GPU runs short and races equivalent ways of drawing the same picture against each other (`studio/binding/adaptive_graph.h`).
- **Ray and path tracing in our Godot engine.** It adds traced sun shadows, AO, reflections, GI, sound and lightmap baking, plus a path tracer (`f2a9a2e70`, `13c17c4d7`).
- **Open-source drivers first.** The aim is that everything draws through Vulkan on Mesa: V3DV on the Pi 5, KosmicKrisp on Mac builds made with the Mesa kit, and Dozen (over DirectX 12) on Windows as a trial. The released Windows build still uses the graphics card's own Vulkan driver. Selected jobs can run on native Metal or DirectX 12 in the same frame when that is faster (`studio/engine/mesa_graph.cpp`, `studio/engine/*.patch`, `studio/engine/MAC_MESA.md`, `studio/engine/WINDOWS_DOZEN.md`).
- **Physics with the same bits on any number of threads.** The same physics runs bit-identical in the app and in a browser (`studio/src/physics/`, `studio/web/README.md`).
- **Local AI makes art.** It makes 3D models, pictures, sounds and whole worlds from words or a picture, offline on Apple Silicon (`studio/src/tools/make.rs`, `studio/inference/`).
- **One project, many targets.** One project exports to Mac, iPhone, iPad, Apple TV, Windows, Linux, Raspberry Pi 5 and a single web page file (`studio/src/tools/list.rs` build kinds, `studio/README.md` Build All).

## Changes to Godot (our engine)

Renderer and runtime:

- **"One" renderer mode.** Forward+'s clustered renderer runs on every RenderingDevice machine. It is "full", or "lean" within Vulkan 1.0 limits, and lean draws the 3D picture in one render pass. Select it with `--rendering-method one` (`servers/rendering/renderer_rd/one_mode.h`).
- **Lean lit path for tile GPUs.** One sun, a hard shadow and two local lights. It turns on automatically on V3D/VideoCore (`one_mode.h`).
- **Half-precision lighting maths.** **Off by default** (`one_mode.h`, `GODOT_ONE_FP16`).
- **Metal 4 command model.** Used where macOS 26 and the GPU support it. `GODOT_MTL_API=3` forces Metal 3. **Mac-only** (`drivers/metal/rendering_device_driver_metal4.cpp`, `rendering_context_driver_metal.cpp`).
- **Graphics recovery.** When the GPU fails, the game restarts one step simpler: no ray tracing, then Mobile, then Compatibility. **Off by default** (`servers/rendering/graphics_recovery.h`, `application/run/graphics_recovery`).
- **Layered presentation.** The 3D scene layer and the native-size UI layer are scaled and blended by the display hardware, with no full-size upscale pass. Only the Linux KMS backend is done (`servers/rendering/PRESENT_LAYERS.md`).
- **KMS kiosk display server.** Draws with no window system on DRM/KMS planes. **Linux-only, opt-in** with `--display-driver kms` (`platform/linuxbsd/kms/`).
- **`RenderingServer.prepare_features`.** Builds motion-vector and FSR 2 shaders in the background (`9f6a61f6421`).
- **`CompositorEffect` POST_UPSCALE callback.** For lens effects that must come after 3D upscaling (`854be67c854`, `57002198576`).
- **Directional shadow savings.** A cascade with nothing in view draws no casters (`df4b5de6e16`). Shadow maps are not sampled where they cannot show (`214e4ca4fa5`).
- **Lights without shadows are kept out of geometry pairing** (`f48ab3a093f`).
- **Auto exposure is kept when the 3D scale changes** (`5271deb17db`).
- **Texture streaming fixes.** Whole pictures load their sharp copy (`631f18e9c81`).
- **`rendering/meshes/keep_loaded_surface_data`.** Loaded meshes keep their bytes, so reading them doesn't wait for the GPU. **Off by default** (`tools/command-godot/GodotSource`).
- **Weighted blended order-independent transparency.** `BaseMaterial3D.BLEND_MODE_OIT` (`doc/classes/BaseMaterial3D.xml`, `shaders/forward_clustered/oit_resolve.glsl`).
- **Low-to-full-resolution depth reconstruction with temporal history** (`servers/rendering/renderer_rd/effects/depth_reconstruct.h`).
- **Glyph hulls.** Text meshes fit tighter than their padded atlas rectangles (`scene/3d/glyph_hull.h`).
- **Bindless texture tables for the renderer** (`servers/rendering/renderer_rd/bindless_block.h`).
- **Pipeline cache size setting** (`rendering/rendering_device/pipeline_cache/max_size_mb`). The kit's pipeline-cache patch is in `studio/engine/pipeline_cache.patch`.

New nodes, modules and drivers:

- **`RTProceduralInstance3D`.** Ray-traced procedural geometry from an `intersection()` shader, with an editor gizmo (`scene/3d/rt_procedural_instance_3d.h`, `doc/classes/RTProceduralInstance3D.xml`).
- **`MetalRayTracing` module.** Metal ray features SPIR-V can't reach: intersection functions, curves, motion blur, multi-level instancing and kernels inside the frame. **Mac-only** (`modules/metal_raytracing/`, `83ba0dff953`).
- **`TracedSound` module.** Every `AudioStreamPlayer3D` is heard through the world: muffled behind walls, coming round corners, late from far off, with the room's echo (`modules/traced_sound/traced_sound.h`, `d5d0adf8fc9`).
- **NVIDIA Streamline (DLSS, Reflex) driver.** **Windows-only.** Compiled only when NVIDIA's headers, which aren't in the repository, are present (`drivers/streamline/`, `SConstruct`).
- **NVIDIA Nsight Aftermath crash dumps.** **Windows-only, off by default** (`use_aftermath`) (`drivers/aftermath/`).
- **Vulkan ray-tracing validation tracker** (`drivers/vulkan/rt_validation_tracker.h`).
- **D3D12 PIX markers** (`drivers/d3d12/d3d12_pix_markers.h`).
- **Engine gates for the traced passes.** Each feature is drawn off, on and against a reference (`misc/rt_gate/`, `misc/traced_sound_gate/`, `2b7911b96ca`).

Kit-time patches applied when the studio builds the engine (`studio/engine/`):

- **`apple.patch`.** Apple TV support (Godot's iOS built with the tvOS SDK) and fewer textures per shader on the Simulator's GPU.
- **`allocator.patch`, `overwrite.patch`, `rows.patch`, `guard.patch` and `marker.patch`.** Raspberry Pi 5 kit fixes. The full-screen overwrite is **off by default** (`studio/engine/README.md`).
- **`same-worker.patch`, `streaming-prepass.patch`, `texture-placeholder.patch` and `transparent.patch`.** Loader, streaming and Lean transparency fixes for every kit.
- **`present.patch`, `screen-copy.patch`, `shadow-raster.patch` and `effect-provider.patch`.** Hooks for the adaptive graph's presentation, screen copy and native-job choices.
- **`audio_shutdown.patch` and `binding-lifetime.patch`.** Clean audio shutdown and the godot-cpp binding lifetime.

## Systems added on top

These are classes games use, registered in `studio/binding/`, `studio/graphics/world/native/` and `studio/graphics/effects/native/`.

Physics and simulation:

- **`CommandPhysics`.** Box3D behind our own calls: every shape, joints, walkers, rays, sweeps, saves, boats, waves and flowing floods. It is threaded and gives the same bits on any thread count (`studio/src/physics/`, `water.rs`, `save.rs`).
- **`CommandSoft`.** Cloth, rope and jelly on `CommandPhysics` (`studio/binding/command_soft.h`).
- **`CommandCar`.** A car on four springs with tyres that grip and slide, plus handbrake and slip (`studio/binding/command_car.h`).
- **`CommandRubble`.** Models cut into pieces that fall, lie about and fade (`studio/binding/command_rubble.h`).
- **`CommandEarth`.** Diggable land with caves, on Zylann's godot_voxel (`studio/binding/command_earth.h`, `studio/THIRD_PARTY.md`).
- **`CommandBattle`.** Battles of thousands of units: movement, weapons, building, economy and sight, the same on every machine. Built from Command's `sim/core` (`studio/binding/command_battle.h`, `studio/battle/`).
- **`CommandAgain`.** Makes the studio's classes replayable, so a run can be played again step by step (`studio/binding/command_again.h`, `studio/src/physics/again.rs`).

Characters, AI and gameplay:

- **`CommandCharacters`.** People and other bodies that walk: code-made people, your own bones or a loaded model's. It has text-defined states, IK, retargeting, motion matching from recordings and `fit_person` auto-rigging (`studio/src/anim/README.md`, `studio/binding/command_fit.cpp`).
- **`CommandPaths`.** Hierarchical pathfinding over a ground, and crowds walking along the paths (`studio/src/paths/README.md`).
- **`CommandMinds`.** Game AI as plans written in text. It has senses and answers "why did it do that?" (`studio/src/minds/README.md`).
- **`CommandPowers`.** Abilities, cooldowns, stats and buffs that add up right (`studio/src/powers/mod.rs`).
- **`CommandTalk`.** Conversations written in Ink, via blade-ink-rs (`studio/binding/command_talk.h`, `studio/src/talk/THIRD_PARTY.md`).
- **`CommandGame`.** Runs a game written in JavaScript (QuickJS-ng) 60 times a second (`studio/binding/command_game.cpp`, `studio/src/script.rs`).

Building things and worlds:

- **`CommandModel`.** Models written as code: primitives, lathe, pipe, booleans, bevel, smooth, twist, blend, slice, dye and paint. `tidy` retopologizes the result (`studio/binding/command_model.cpp`, `studio/src/models/`).
- **`CommandGarage`.** Repaints models and edits their parts, with versions and undo (`studio/binding/command_garage.h`, `command_paint.cpp`).
- **`CommandFinish`.** The last touch for code-made models: varied parts, worn edges, dark corners, one material and one draw (`studio/binding/command_finish.h`).
- **`CommandSurface`.** 18 procedural, tileable surfaces (wood, brick, rust and more) that bake to ETC2 for Pi (`studio/src/surface/`, `docs/STUDIO_BEST_OF_OTHERS.md` item 2).
- **`CommandLand`.** Land made by rules, as a height grid with painted kinds (`studio/src/land/mod.rs`, `studio/binding/command_land.cpp`).
- **`CommandMap`.** Opens a world made from a sentence (land, sea, sky, houses and trees) and watches it stream in as it is generated (`studio/binding/command_map.h`).
- **`CommandPlaces`.** Worlds too big to hold at once, streamed by region (`studio/binding/command_places.h`).
- **`CommandDetail`.** Virtualized geometry in the style of Nanite: each cluster of a million-triangle model is drawn only as fine as can be seen, streamed from `.detail` files, with occlusion culling (`studio/binding/command_detail.h`, `detail_hide.h`).

Graphics for worlds and units (`studio/graphics/world/README.md`):

- **`CommandGround`.** Five blended ground kinds, GPU grass and waved water at any land size.
- **`CommandCrowd`.** Thousands of jointed or skinned copies in few draws, with outlines and ground rings.
- **`CommandMotion`.** Baked animation that crowds play back on the GPU.
- **`CommandIcons`.** Far-off units turn into icons.
- **`CommandFog`.** Fog of war: unseen, seen before, visible, detected, with blips and ghosts.
- **`CommandModelMaterial`.** One material for any model: team colour, glow, wear, damage and "being built".
- **`CommandPlantMaterial`.** Wind for any tree or grass mesh.
- **`CommandWorld`.** Sets the world's metre so every effect and pattern scales.

Effects (`studio/graphics/effects/README.md`, no art files; one draw per kind):

- **`CommandBlasts`.** Explosions, muzzles, impacts, debris, burns and smoke, with a text format for new effects.
- **`CommandShots`.** Bolts, plasma, missiles, beams and lightning, with their own lights.
- **`CommandTrails`.** Smoke and glow trails.
- **`CommandShields`.** Shields with hits and strength.
- **`CommandScars`.** Scorch marks on the ground.
- **`CommandFlames`.** Jets and rockets.
- **`CommandHaze`.** Heat haze.
- **`CommandLights`.** Up to 64 real lights by importance.
- **`CommandOrbs`.** Glowing orbs.
- **`CommandWeather`.** Drizzle, rain, storm, snow, blizzard and wind, with lightning strikes, wet ground and lying snow.

Sound, camera and frame:

- **`CommandSound`.** Sounds made by code, with a one-line description of what was heard for an AI that can't listen (`studio/src/sound/mod.rs`, `heard.rs`).
- **`CommandVoices`.** Any number of sounds at once, playing the ones that matter most (`studio/binding/command_voices.h`).
- **`CommandCamera`.** Follows, avoids walls, blends and shakes (`studio/binding/command_camera.h`).
- **`CommandDrawing`.** Chooses which implementation draws each job on this machine and reports why, using the same core as Command (`studio/binding/command_drawing.cpp`, `docs/DISPATCHER.md`).
- **`CommandDriver`.** Runs inside a game for the tools. The game only advances when asked, so runs repeat (`studio/binding/command_driver.cpp`).
- **Steady frame meter.** Every 3D game's frame rate is kept steady, with a breakdown of where frame time goes (`studio/binding/command_steady.cpp`).

GDScript parts (`studio/parts/`, only those a game names are included):

- **Screens and input.** `CommandMenu` (title, pause, settings and end screens), `CommandHud`, `CommandControls` (rebindable keys and gamepad), `CommandTouch`, `CommandSafe` (safe area) and `CommandAccess` (languages, screen readers, colour-blind palettes).
- **Cameras and looks.** `CommandCamera2D`, `CommandStrategyCamera`, `CommandPhoto` (photo mode), `CommandSky` (sky and sun at any hour) and `CommandStyle` (an art style over the whole picture).
- **Content.** `CommandCraft` (hand-made-looking things from code), `CommandScenery` (worlds laid out by rule) and `CommandPerson` (a person mesh).
- **Play.** `CommandOnline` (lockstep play over a network), `CommandReplay` and `CommandOpponent` (a computer player for any `CommandBattle`).

Other:

- **Gameplay add-ons.** Installed adapters launch games and verify recordings. The bundled Beyond All Reason / Recoil adapter verifies replays; BAR Play is disabled (`studio/GAMEPLAY_ADDONS.md`, `studio/addons/bar-recoil/`).
- **Templates and examples.** `new_game` makes a 2D, 3D or JavaScript game that already runs, with instructions for agents (`studio/template/`). There are 23 example games (`studio/examples/`).

## AI-first tools (MCP)

`ces mcp` is an MCP server. The same tools run as `ces <tool> '{json}'`. `new_game` writes `.mcp.json` and `.codex/config.toml` so Claude Code and
Codex find it (`studio/src/tools/list.rs`).

- **`new_game`.** Makes a small game that already runs (2D, 3D island, or JavaScript that also runs in a browser).
- **`check`.** Finds mistakes in every script, scene and shader, then runs the saved play tests.
- **`lookup`.** Looks up the engine's classes and Godot's, built from the engine's own class list.
- **`play`.** Runs steps and returns a picture, problems and output.
  - `again` replays from the start after a fix.
  - `when`/`before` stops at the first frame a condition is true.
  - `watch` follows values or signals frame by frame.
  - `save_test` saves the run as a test.
  - `live` shows the adaptive graph.
- **`state`.** The running game's nodes and variables. In 3D it also flags things that float, are buried or flicker (`studio/binding/command_audit.cpp`). On-screen text problems are reported in words (`studio/binding/command_screen.cpp`).
- **`model`.** Shows a model from four sides with its size and triangles, and applies `CommandGarage` edits with undo (`studio/binding/command_show.cpp`).
- **`make`.** Local AI makes a model, picture, sound or world (see Beyond Blender). **Mac-only, Apple Silicon.**
- **`build`.** Exports `app`, `mac`, `mac-intel`, `ios`, `tvos`, `windows`, `linux`, `linux-arm`, `pi`, `page`, or a world as `glb`, `gltf` or 3D `tiles`. `all` reports each target.
- **`pi_check`.** Builds for a Raspberry Pi 5, runs it there and reports frame time and the largest fragment shaders against a budget.
- **`gameplay`.** Lists add-ons, launches a player or verifies a replay.
- **`stop`.** Stops the running game.

Play steps also include `explore`, a Go-Explore-style bot that finds where a player gets stuck or falls out (`studio/binding/command_explore.cpp`).
Two games can run at once for online tests (`docs/STUDIO_BEST_OF_OTHERS.md`).

Safety and the studio window:

- **Games run sandboxed.** A game that `ces` runs is shut in by macOS's sandbox: it writes only its own folder, starts no programs and talks to this Mac only. **Mac-only**; games aren't sandboxed on Windows yet (`studio/src/tools/shut_in.sb`, `docs/STUDIO_WINDOWS_RELEASE.md`).
- **The player's words can't be faked.** What a person playing says is asked in a system window that no game can fake (`studio/src/tools/person.rs`).
- **`ces ask`.** Hands a person's wish to the AI signed in on this machine (Claude, Codex) from the studio window. **Not on Windows yet** (`studio/src/tools/ask.rs`).
- **Tool usage logs.** Tool name, time and success are logged for the installed studio, never arguments or game content (`studio/src/tools/usage.rs`).

## Graphics: adaptive graph, ray and path tracing, upscaling

Adaptive graph (`studio/binding/adaptive_graph.h`, `geometry_choice.h`, `studio/README.md`):

- **What it measures.** At start it records the GPU, driver, features, limits and formats. Every frame it reads frame, CPU main, render and GPU time, and the slowest frame in each window.
- **What it controls live.** 13 kinds of work: draw distance, render size, shadows, shadow detail, reflections, effects, indirect light, AO, fog volume, grass and water waves.
  - When the GPU runs short, it first lowers what can't be seen and restores it when there is time to spare.
  - Nothing visible in the current view is lowered for speed.
- **Same picture, faster.** It races equivalent ways of drawing the identical image:
  - tiled vs split geometry
  - light clusters vs per-object lists
  - depth prepass vs combined depth
  - tonemap subpass vs separate pass
  - one shadow atlas vs separate cascades
  - specialised shader variants
  - screen copies by shader, Vulkan transfer or Metal blit
- **How it decides.** A/B/B/A timing after warm-up. A choice wins only above 0.1 ms, 5% and twice the noise, with no worse slowest frame. Choices are re-tested every minute.
- **Target.** A steady 60 fps (30 on Raspberry Pi), even on 120 Hz screens.
- **Measured.** 154 fps against 131 on Mesa alone and 152 on hand-written Metal, on an M5 Max Mac at 3456×2234, uncapped, in one effects-heavy scene (`studio/README.md`).
- **Inspection.** `CommandDrawing.graph()` or `ces play` with `profile` steps read the graph's decisions (`docs/render-plan/ONE_GRAPHICS_CHECKS.md`).

Ray tracing in our Godot engine (settings and defaults from `GLOBAL_DEF` at `13c17c4d7`):

- **Traced sun shadow.** Soft, temporally accumulated, follows skinned and blend-shape meshes, and uses an AMD shadow denoiser (`effects/rt_sun_shadow.h`, `1914b713acf`, `fe727c578d6`).
  - On in the engine. New studio games turn it off until a Metal Forward+ shadow fault is fixed (`studio/README.md`).
- **Traced ambient occlusion.** On by default (`rendering/environment/ssao/ray_traced`).
- **Traced reflections in place of half-size SSR.** On by default. Textured off-screen hits are **off by default** (`3d95797a207`).
- **Traced local-light shadows.** A fixed per-pixel ray budget, with ReSTIR DI. **Off by default** (`748f536d251`, `effects/restir.h`).
- **Global illumination, three ways, all off by default.**
  - screen-space radiance cascades, with no RT hardware needed (`effects/radiance_cascades.h`)
  - ReSTIR GI (`shaders/effects/restir_gi.glsl`)
  - a world-space radiance cache on a hash grid (`effects/world_cache.h`)
- **XeGTAO.** **Off by default** (`effects/xegtao.h`).
- **Traced sky occlusion.** **Off by default** (`ce24a5addd7`).
- **Traced smoke and volume shadows, light through thin and clear casters, glass refraction, water reflection, refraction and caustics, and translucency.** All **off by default** (`0dc833dcb89`, `6ed8597512f`, `d04efc1899e`).
- **Path tracer.** `Environment.pathtracing_enabled`, **off by default**.
  - accumulation, bounce limits, decals, transparency peeling, volumetric fog shadows and debug heat maps (`render_forward_clustered_pt.cpp`)
  - on Apple GPUs under Vulkan it runs as compute with ray queries, 3.4 times as fast (`5befe80ec7e`)
- **Lightmaps baked by ray query.** About 9 times as fast, and can be baked from a script. On by default (`0cb019b95e1`).
- **Faster acceleration structures.** TLAS refit, stable slots and keep-unchanged; Metal 3 batched builds; BLAS compaction; and a separate shadow renderer per light (`eed47383a20`, `rendering/raytracing/*`).
- **Traced stand-ins for far trees.** Impostors with heights (`81b2ce14cdd`, `misc/rt_gate/impostor_v1.gd`).

Upscaling and frame generation:

- **What the graph picks.** Off, FSR 1, FSR 2 or MetalFX. MetalFX is still being qualified (`studio/README.md`).
- **MetalFX in the rasterized frame.** Jitter fixed, plus a MetalFX denoising upscaler (**off by default**) and optional RCAS sharpening. **Mac-only** (`af157489b86`, `684405446aa`).
- **MetalFX handed from the Vulkan driver to Metal inside one command buffer.** Where MetalFX refuses, FSR 2 draws in the same frame. **Mac-only** (`3dae1616184`, `960a1ec998b`).
- **Frame generation ("FrameBetween").** Built from FidelityFX 1.1.4, with HUD, transparency and shadow fixes. **Off by default** (`5cf08aea404`, `rendering/frame_between/enabled`).
- **DLSS and DLSS Ray Reconstruction presets through Streamline.** **Windows-only, build-only** (`effects/dlss.h`, `rendering/streamline/*`).

## Drivers and the Mesa layer

The engine draws through Vulkan on open-source Mesa (`studio/README.md`, `studio/engine/`):

- **The adaptive graph inside Mesa.** Works for any Vulkan program, not only ours. vkQuake ran at 817 fps on it against 374 on MoltenVK (`studio/engine/mesa_graph.cpp`, `mesa-graph.patch`).
- **Native jobs in the same frame and command buffer.**
  - Metal 4 or DirectX 12 shadow draws.
  - Metal compute for reflection and fog history, reflection tracing, fog and the final copy.
  - The graph keeps whichever is faster, falls back to Mesa if native refuses, and images match byte for byte (`shadow-metal.patch`, `shadow-d3d12.patch`).
- **Direct presentation to the Metal drawable.** On a 583-frame test, submissions fell from 3,624 to 1,875 and semaphore waits from 1,764 to 15. **Mac-only** (`present-metal.patch`, `mesa-submit.patch`).
- **Mac kit.** Packages the KosmicKrisp driver, its loader and the graph with the app (`studio/engine/mesa_kit.py`, `studio/engine/MAC_MESA.md`).
- **Windows Dozen route (Vulkan on D3D12).** **Experimental, private trial, not in the release package.** Released Windows builds use the GPU's own Vulkan driver (`studio/engine/WINDOWS_DOZEN.md`, `docs/STUDIO_WINDOWS_RELEASE.md`).
- **Raspberry Pi 5.** V3DV is required. The launcher checks the device, and Mesa's shader statistics feed `pi_check` (`studio/engine/README.md`, `studio/src/tools/pi.rs`).

Drivers shared with Command OS (`drivers/README.md`, `drivers/MANIFEST.json` in the public repository):

- **Command Mesa for Pi 5 V3DV.** Vulkan 1.4, push descriptors, pipeline-cache fixes and render-only WSI (`mesa/pi5-command`).
- **Ray queries for V3DV, NVK and Lavapipe, plus a Vulkan compute layer** (`mesa/ray-query`).
- **V3D GPU virtual memory.** Kernel and Mesa sides (`kernel/v3d-gpuvm`).
- **Pi 5 external GPUs and display memory** (`pi5/egpu`, `pi5/display-memory`).
- **Native DRM driver choice on Mesa 27** (`mesa/deckard-27`).
- **Gamescope patches** (`gamescope`).
- **`haswell-graphics`.** Our own C++17 SPIR-V shader compatibility library for Haswell GPUs.
- **Pi 5 driver lanes.** OpenGL 4.6 on V3D, Vulkan video, OpenCL (rusticl), OpenVX, performance and standards. **Branch-only** (`claude/pi5-*` in `MANIFEST.json`).
- **Intel Haswell lanes.** crocus/rusticl GL, HasVK Vulkan and performance. **Branch-only** (`claude/intel-*` in `MANIFEST.json`).

## Beyond Blender

- **Models written as code, viewed with `ces model`.** An AI can edit and re-check them in seconds (`studio/binding/command_model.cpp`, `docs/COMMAND_ENGINE_STUDIO_PLAN.md`).
- **Automatic retopology in one call.** `CommandModel.tidy(faces)`, from Angelo's retopology code, which is not in stock Blender (`studio/retopology/`, `studio/THIRD_PARTY.md`).
- **Automatic rigging.** `CommandCharacters.fit_person` fits a skeleton to any mesh with Pinocchio (`studio/pinocchio/`, `studio/binding/command_fit.cpp`).
- **Automatic UV unwrap and bake.** xatlas unwraps. Colour, roughness, metal, glow and small shapes are baked onto a simpler model (`studio/xatlas/`, `studio/binding/command_bake.cpp`).
- **Smooth blended shapes.** Smooth minimum plus surface nets (`studio/src/models/blend.rs`). Booleans use the Manifold library (`studio/manifold/`).
- **Local image-to-3D on Apple Silicon.** Hunyuan3D 2mini and 2.0 Turbo (six-view paint), TRELLIS.2 and Pixal3D (colour, metallic and roughness), ported to C++ on MLX. **Mac-only, opt-in** (weights installed separately) (`studio/inference/`, `docs/art-sources/NATIVE_3D.md`).
- **AI models come out game-ready.** Upright, centred, sized in metres, facing −z and smoothly lit (`studio/src/tools/stood.rs`).
- **Pictures and sounds from words.** Z-Image via MFLUX makes pictures and AudioLDM makes sounds. **Mac-only, opt-in** (`studio/src/tools/make.rs`).
- **Worlds from one sentence.** Terrain, roads, settlements and trees are generated in Rust and stream live into a running game.
  - Optional AI landmarks from a local Qwen3 model via llama.cpp (16 building types).
  - Export as GLB, glTF or 3D Tiles.
  - `studio/src/tools/world.rs`, `landmark.rs`, `world_export.rs`, `docs/art-sources/WORLD_STUDIO_FEATURES.md`.
- **Repaint and part editing by command.** Keeps the light and dark of existing textures (`studio/binding/command_paint.cpp`).

## Beyond three.js

- **One-file web export.** `ces build` `kind: page` makes a single web page file (about 1.2 MB) holding the game, the engine's own physics and modelling as WebAssembly, and three.js (`studio/web/README.md`).
- **Bit-identical to the app.** The page and the app are compared hash by hash on every step, in Chrome's engine and Safari's. The checks cover physics, models, people, paths, lands, minds, surfaces and sounds (`studio/web/README.md`, `studio/tests/web/`).
- **Game rules in JavaScript (QuickJS-ng).** The same files run in the app and the browser (`studio/src/script.rs`, `studio/script/`).
- **Crowds of people in a few draws.** Bones are kept in a texture, off-view people are skipped, LOD is applied and only visible shadows are drawn (`studio/web/crowd.js`).
- **Colour matched to the app.** Godot's film curve and Burley diffuse in three.js. Pixels are mostly within 2 levels of the app's (`studio/web/look.js`, `studio/web/README.md`).
- **Simpler explosions and hits in the page** (`studio/web/bursts.js`).

## Platforms, packaging and updates

- **Where the studio runs.** On macOS on Apple Silicon. Its games also run on iPhone, iPad, Apple TV, Windows, Linux, Raspberry Pi 5 and in browsers (`studio/README.md`).
- **Build All.** Exports every available kit, lists missing ones and reports per-target results. Mac builds are arm64 with M3/M5 variants, and Intel builds are x86_64 with an x86-64-v3 variant (`studio/README.md`, `studio/engine/host/`).
- **CPU-tuned runtimes with verified pins.** The launcher checks SHA-256 pins and CPU features (x86-64-v3, Apple chip family, Pi 5 A76) before running a tuned build, and otherwise falls back to portable (`studio/README.md`).
- **Raspberry Pi 5 export.** Asset presets (pi5, steam-deck, mac, windows, web), ETC2 textures, frame-queue and swapchain control, a lite shader tier and a shipped Mesa shader cache (`studio/src/tools/list.rs`, `studio/engine/README.md`).
- **Apple TV export,** which stock Godot lacks (`studio/engine/apple.patch`, `studio/engine/README.md`).
- **Fast exports.** A game is its kit's program plus its own files, so `ces build` takes seconds and needs no compiler (`studio/engine/README.md`).
- **Windows release, v0.3.0. Windows-only.** `studio/release/launcher/`, `docs/STUDIO_WINDOWS_RELEASE.md`.
  - **One program does it all.** Installer, launcher, updater and log sender.
  - **Per-user install** with no administrator rights.
  - **Shortcuts and uninstall.** Start menu and desktop shortcuts, an Apps list entry, and an uninstall that removes only what it made.
- **Updates from GitHub Releases.** Checked against SHA-256, staged beside the running copy and applied on restart. The previous version is kept (`docs/STUDIO_WINDOWS_RELEASE.md`).
- **Consented logs.** Performance, crashes and feature use are sent only after a yes on first run. A switch turns them off, and Send report saves a scrubbed zip. Prompts, game text and files are never sent (`studio/app/release.gd`, `studio/src/tools/usage.rs`).
- **Release tools on Mac.** `studio-package` refuses to package from a checkout behind main or a kit not built from the pinned engine. `studio-logs` pulls logs and reports on them (`studio/release/launcher/`).
- **Log receiver.** A free-tier Cloudflare Worker and R2 bucket. **Not deployed** (`studio/release/receiver/`).

## Experimental / not done yet

- **Native jobs rarely win yet.** In most runs Mesa's own path was as fast, and whole frames are not yet reliably faster than native Metal (`studio/README.md`).
- **Windows performance unmeasured.** The DirectX 12 native path draws identical images on NVIDIA, Intel and AMD, but its speed on real PCs isn't measured (`studio/README.md`).
- **More graph choices planned.** Path tracing, ReSTIR lighting and the SGSR upscaler as live choices, plus continuous render scale, batched Metal commits and GPU picking. Today the traced sun is chosen at load time (`studio/README.md`).
- **Raspberry Pi 5 holds 30 fps today.** 60 is the goal (`studio/README.md`).
- **Metal Forward+ sun-shadow fault.** A minimal scene gets no sun shadow, so new games turn the traced sun off (`studio/README.md`).
- **Off-by-default renderer features.** Frame generation (a few health bars still break in Command), radiance cascades, ReSTIR GI, world cache, traced volume and water effects, and MetalFX denoise (`docs/STUDIO_BEST_OF_OTHERS.md`, `GLOBAL_DEF` defaults).
- **Not on Windows yet.** AI sign-in (`ask`), local AI `make`, game sandboxing, building other platforms from Windows and a native Windows build of the studio, which is cross-built on a Mac. The release isn't code-signed (`docs/STUDIO_WINDOWS_RELEASE.md`).
- **Physics behind Godot's body nodes.** Those still use Jolt (`studio/README.md`).
- **Gameplay add-ons.** BAR Play is refused, and add-on runners are Unix-only (`studio/GAMEPLAY_ADDONS.md`, `docs/STUDIO_WINDOWS_RELEASE.md`).
- **Mimalloc allocator.** Built on a branch but left out of the pinned engine (`3a05f0ed366`, merge message of `13c17c4d7`).
- **Supervised GPU selection for Dozen.** Disabled until reviewed (`studio/engine/WINDOWS_DOZEN.md`).
- **Not built yet.** Cloth and hair for characters, and Box3D's tire joint for cars (`docs/STUDIO_BEST_OF_OTHERS.md`).

## Sources checked

- Our Godot engine at `13c17c4d7`.
  - `git log --first-parent 6b1d9928daa..13c17c4d7`, the 94 commits merged in `13c17c4d7`, and the added files of `f2a9a2e70`.
  - `GLOBAL_DEF` defaults, `SConstruct`, and the headers named above.
  - `tools/command-godot/GodotSource` and `GodotRevision`.
- Studio engine kit: `studio/engine/README.md`, `MAC_MESA.md`, `WINDOWS_DOZEN.md` and `*.patch`.
- Studio: `studio/README.md`, `GAMEPLAY_ADDONS.md`, `THIRD_PARTY.md`, `src/tools/list.rs` and the other tools, `src/*`, `binding/*` (registered classes), `graphics/world/README.md`, `graphics/effects/README.md`, `parts/`, `web/README.md`, `inference/`, `retopology/`, `pinocchio/`, `xatlas/`, `manifold/`, `template/` and `examples/`.
- Release: `studio/release/launcher/`, `studio/release/receiver/` and `docs/STUDIO_WINDOWS_RELEASE.md`.
- Drivers: `drivers/README.md` and `drivers/MANIFEST.json` from the public repository.
- Docs: `docs/COMMAND_ENGINE_STUDIO_PLAN.md`, `docs/STUDIO_EVERYTHING.md`, `docs/STUDIO_BEST_OF_OTHERS.md`, `docs/render-plan/ONE_GRAPHICS_CHECKS.md`, `docs/render-plan/TECHNIQUE_TABLE.md`, `docs/DISPATCHER.md`, `docs/art-sources/WORLD_STUDIO_FEATURES.md` and `docs/art-sources/NATIVE_3D.md`.
