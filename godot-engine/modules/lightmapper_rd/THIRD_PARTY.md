# Traced baking: what was taken and what was passed over (RT-BAKE, 2026-12-09)

| Project | Licence | Version looked at | Verdict |
|---|---|---|---|
| Godot's lightmapper_rd (this module) | MIT | this fork | Kept; its ray tracing can now be done by ray queries |
| [Open Image Denoise](https://github.com/RenderKit/oidn) | Apache-2.0 | 2.5.1, official macOS arm64 build (GitHub's own sha256 checked) | Measured, not built in |
| Apple's MetalFX and MPSGraph denoisers | closed, part of macOS | - | Passed over: Macs only, and made for frames rather than lightmaps |

No code is copied.

## The denoisers, measured by misc/rt_bake_gate (room, M5 Max, error of 8 x 8 texel blocks against 4096 rays)

| Rays | Not denoised | Godot's own (JNLM) | Open Image Denoise |
|---|---|---|---|
| 32 | 3.4% | 51.8% | 2.1%, 0.47 s |
| 128 | 1.7% | 51.8% | 1.3%, 0.37 s |
| 512 | 0.9% | 51.9% | 0.8%, 0.39 s |

Godot's is the error it makes at the charts' edges and on dark faces: on screen, faint bright lines where walls meet
floors. Open Image Denoise is the better one. Godot can already call it as a separate program (editor setting
`filesystem/tools/oidn/oidn_denoise_path`), so it needs no code in the
engine, and stays out of its kit. `misc/scripts/install_oidn.py FOLDER` fetches the official release for whoever bakes:
a 51.4 MB download (checked against GitHub's sha256), 52 MB on the disk.
