# What the dispatcher took from others

No code of others is in `dispatcher/`. Ideas only, read from the projects' own pages and sources (December 2026).

| Project | Licence | Taken | Passed over, why |
| --- | --- | --- | --- |
| NRI (NVIDIA) | MIT | One interface for every upscaler, whoever made it | As our drawing layer: Godot's RenderingDevice is that already |
| FidelityFX FSR 1 (AMD) | MIT | RCAS's idea, sharpening limited by the pixels around, written anew in `godot/foundation/own_temporal_v1.gd` | |
| FidelityFX FSR 2 (AMD), SGSR 2 (Qualcomm) | MIT, BSD-3 | Tried in our upscaler and measured: FSR 2's locks on thin things | Locks: 1 to 2 points worse on units that move; SGSR 2 does what ours does |
| Streamline (NVIDIA) | its own | Ask per card what is supported; say which picture is which; on an error, fall back | Its DLLs: terms to accept, Windows only |
| FidelityFX SDK (AMD) | MIT files, own for DLLs | Already used: the shadow denoiser, through a port to Godot | Its signed DLLs (FSR 4): Windows, AMD cards |
| Cauldron (AMD) | MIT | Nothing | A sample program's framework |
| OptiScaler | GPL-3.0 | Read only, nothing copied: the list of pictures every upscaler wants is the same; handing over between interfaces cost it up to about a tenth of a frame | Its code, for the licence |
| The Forge | Apache-2.0 | A second card's result is always copied, and the copy counted | The whole framework |
| Diligent Engine | Apache-2.0 | Nothing new | A second drawing layer |
| bgfx | BSD-2 | What not to do: it scores renderers by a fixed list per platform; we measure | A second drawing layer |
| wgpu | Apache-2.0 / MIT | Features asked for by name, refused by name (`needs=`, `has=`) | No ray tracing as we use it |
| Godot's drivers | MIT | Everything of ours is drawn through them | |
| Taskflow, enkiTS | MIT, zlib | Jobs ordered by what they wait for | Their thread pools: Godot's WorkerThreadPool is there |
| Granite, Unreal's RDG | MIT, own (read only) | Passes declare what they need, so that what does not may overlap | Their graphs: Godot has one |
