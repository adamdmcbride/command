# Mesa V3DV Vulkan 1.4 (side by side)

Base: Valve tree 4e819fca (Mesa 27.0.0-devel). MR 42889 is already in the base.
Patches in `patches/` apply on top. Build with `build.sh` (prefix
/opt/command-os/mesa-vk14), CTS with `build-cts.sh`, run on the Pi with `cts.py`.
Select per run: `VK_DRIVER_FILES=<json> VK_ICD_FILENAMES=<json>`.
Move the Godot pipeline cache aside when switching drivers.

Content: push descriptor (MR 42842), pipeline-cache blob validation (fixes the
double free), 1.4 advertisement, dynamic_rendering_local_read (colour only;
depth/stencil read property false), global priority (MEDIUM only),
float_controls2, pipeline_protected_access, 1.4 limits, dynamic descriptor
array indexing (per-element NIR expansion), variablePointers.

Results: `cts-results.txt` (base vs vk14, no new failures). Battle A/B (median ms,
hash 953c8fa5237be6e9 in all runs): base 102.27, 98.72; vk14 101.98, 107.22
(timed runs, after one warm-up each); within run-to-run noise (an earlier
session had vk14 about 6% faster).
Gaps: depth/stencil local read; no validation layer on the Pi to run.
