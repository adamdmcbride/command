# Others' work in the studio

| What | Where | Version | Licence |
| --- | --- | --- | --- |
| [uv](https://github.com/astral-sh/uv) | Mac media environment installer | 0.12.5 | MIT or Apache-2.0 |
| [MLX Swift](https://github.com/ml-explore/mlx-swift) and [Swift Numerics](https://github.com/apple/swift-numerics) | Mac Hunyuan3D media worker and MLX 0.31 Metal kernels | 0.31.4 and 1.1.1 | MIT and Apache-2.0 with Runtime Library Exception, bundled notices |
| [MLX](https://github.com/ml-explore/mlx) | Optional local C++ image-to-3D maker, Metal library and shaders | 0.32.5 | MIT |
| [libpng](https://libpng.org) | Image input and output in that maker | 1.6.59 | libpng |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) | Triangle reduction in that maker | 1.1 | MIT |
| [Hunyuan3D-Swift](https://github.com/ZimengXiong/Hunyuan3D-Swift) | Mac media worker with the [serve patch](../tools/asset_studio/hy3d/serve.patch) and numerical reference for the C++ shape and RGB Paint port | 292331f4d26ddb80b9dcea6bcb5629ff82f12b82 with local experiments | MIT, `inference/LICENSE-Hy3D` |
| trellis2mlx | Numerical reference for DINOv3, flow, dual grids and texture | 449bfbc011401fe03d684a01f0b1068bfe8f6ceb | MIT, `inference/LICENSE-trellmlx` |
| [ComfyUI](https://github.com/Comfy-Org/ComfyUI) | Reference for the Pixal3D projection and NAF math | 9d1abc0aca81b7fc0fe8a7e8817560910e83ffac | GPL-3.0 |
| Hunyuan3D, TRELLIS, TRELLIS.2, DINOv3 and Pixal3D | Optional local checkpoint data, never included with a game | [Exact inputs](inference/checkpoints.sha256) | Separate upstream model terms, including Tencent Hunyuan and Meta DINOv3 |
| [RustCrypto SHA-2](https://crates.io/crates/sha2/0.10.9) | Mac Studio tools, checks downloaded and local landmark weights | 0.10.9, dependencies in `Cargo.lock` | MIT or Apache-2.0 |
| [llama.cpp](https://github.com/ggml-org/llama.cpp) | Optional local C++ inference via `llama-completion`, installed separately | Host installation | MIT |
| [Qwen3-0.6B-GGUF](https://huggingface.co/Qwen/Qwen3-0.6B-GGUF/tree/23749fefcc72300e3a2ad315e1317431b06b590a) | Optional `Qwen3-0.6B-Q8_0.gguf` from `ces local get world`, outside game packs | Revision `23749fefcc72300e3a2ad315e1317431b06b590a`, SHA-256 `9465e63a22add5354d9bb4b99e90117043c7124007664907259bd16d043bb031` | Apache-2.0 |
| [manifold-rust](https://github.com/larsbrubaker/manifold-rust), Lars Brubaker's Rust port of [Manifold](https://github.com/elalish/manifold), by Emmett Lalish and the Manifold authors | `manifold/` | 0.19.8, commit ef509740417235bec45e73d2305cf806bce00607 (Manifold 3.5.4) | Apache-2.0: `manifold/LICENSE` |
| [dashu](https://github.com/cmpute/dashu): dashu-int, dashu-ratio, dashu-base; and num-modular (Apache-2.0) | crates.io (`Cargo.lock`) | 0.5.1 | MIT or Apache-2.0 |
| [Box3D](https://github.com/erincatto/box3d), by Erin Catto | `box3d/` | 0.1, commit c49bcc63b0a4adabab43042cdcafd6cf9d5cedf3 | MIT: `box3d/LICENSE` |
| [godot_voxel](https://github.com/Zylann/godot_voxel), by Marc Gilleron (Zylann) | in the engine, by `engine/kit.sh` | commit 44ef4bf1e9914fed7c02b5577c494ff11342d2d2 | MIT |
| [Recoil](https://github.com/beyond-all-reason/RecoilEngine), by the Spring and Recoil authors | Command's battle simulation (`../sim/core`) is ported from it; built in by `battle/` | `../sim/README.md` says what | GPL v2 or later |
| [Angelo](https://github.com/call-me-sensei-app/angelo)'s retopology, by Hyperbond Studio | `retopology/` | 2.3.0, commit 5df0ba6 | GPL v2 or later |
| [xatlas](https://github.com/jpcy/xatlas), by Jonathan Young | `xatlas/`, as it is | commit f700c77 | MIT: `xatlas/LICENSE` |
| [Snapdragon Game Super Resolution](https://github.com/SnapdragonStudios/snapdragon-gsr) 2 (and SGSR 1, through the game's `spatial_upscaler_v1.gd`), by Qualcomm Innovation Center | `upscale/sgsr2/`, ported by `upscale/port_sgsr2.py` (Command's inputs, push constants, fused post output) | commit d926f074bcb9d714e179f1ce0fcb9ee2eeb5074e | BSD-3-Clause: `upscale/sgsr2/LICENSE` |
| Minimal AgX tone curve fit, by Benjamin Wrensch | `upscale/post.glsl` | 2023 | MIT |
| num-traits, rustc-hash, serde_json and what they need | crates.io (`Cargo.lock`) | | MIT or Apache-2.0 |

What was changed in `manifold/`: only the files a boolean needs are here, without their tests' files. `manifold.rs` is cut down to that, with
`is_clean` added; `lib.rs` lists only what is here; `manifold_meshgl_export.rs` has its own `safe_normalize`. To update it, copy the same files
from the new version and do that again; `tests/models.rs` says whether it still works.

Nothing was changed in `retopology/`: it is Angelo's `source/blender/geometry/intern/retopology/retopo_*`.

Nothing was changed in `box3d/`: it is Box3D's `src/`, `include/` and `LICENSE`. `build.rs` builds it; `src/physics/box3d.c` is all that calls it, and
uses a few of its inner parts (touches, saves), so a new version may need changes there. `tests/physics.rs` and `tests/web/run.sh` say whether it works.

Sounds behind walls (`CommandVoices.set_walls`) use the engine's `modules/traced_sound`, written anew, with its table of wall materials and its
method learnt from [Steam Audio](https://github.com/ValveSoftware/steam-audio), copyright Valve Corporation (Apache-2.0). Without ray tracing in the
card it uses [Embree](https://github.com/RenderKit/embree) by Intel (Apache-2.0), the copy that comes with Godot; the engine's COPYRIGHT.txt has it.

godot_voxel, by Marc Gilleron (Zylann): MIT. https://github.com/Zylann/godot_voxel. Built into the engine as it is (engine/kit.sh).

Cloth, rope and jelly (src/physics/soft.rs), written anew after papers by Miles Macklin and others ("XPBD", "Small Steps in Physics Simulation"), and
learnt from [PositionBasedDynamics](https://github.com/InteractiveComputerGraphics/PositionBasedDynamics) by Jan Bender (MIT),
[Jolt Physics](https://github.com/jrouwe/JoltPhysics)' soft bodies by Jorrit Rouwe (MIT) and
[ppf-contact-solver](https://github.com/st-tech/ppf-contact-solver) by Ryoichi Ando and ZOZO (Apache-2.0).

Playing a step again when others did something else (parts/CommandOnline.gd), learnt from [GGPO](https://github.com/pond3r/ggpo) by Tony Cannon (MIT) and
[GGRS](https://github.com/gschup/ggrs) by Georg Friedrich Schuppe (MIT or Apache-2.0). Written anew.

Water that flows (src/physics/water.rs), written anew after Bates, Horritt and Fewtrell's "A simple inertial formulation of the shallow water equations"
and learnt from Nikita Lisitsa's [Simulating water over terrain](https://lisyarus.github.io/blog/posts/simulating-water-over-terrain.html). Looked at and
not used: [Salva](https://github.com/dimforge/salva) (Apache-2.0; particles: for a cup, and only with a surface drawn over them) and
[DynamicWaterDemo](https://github.com/CaptainProton42/DynamicWaterDemo) (MIT; on the graphics card, so not the same on every machine).

SoLoud's way of choosing voices (binding/command_voices.cpp), by Jari Komppa: zlib licence. https://github.com/jarikomppa/soloud. Written anew.

## Not shipped, but used if they are on the Mac (the `make` tool)

Z-Image Turbo (Apache 2.0) by mflux (MIT), Hunyuan3D 2 (Tencent's community licence: not for use in the EU, UK or South Korea) by
Hunyuan3D-Swift, AudioLDM (CC BY-NC-SA 4.0: not for what is sold) or Stable Audio Open (Stability's community licence). The studio only
runs them; read their licences before selling what they made.
