# Speed branch merged into the combined driver (R-0646 follow-up)

`Pi5-speed.patch` is `../Pi5-combined.patch` plus Codex's whole GL/ES speed
branch (soc40 lead c4b9cf15): the 39 patches listed in `../scripts/merge.sh`
(finite40, stablegs40, coord40, input/relink, ratio40 `lit`). It applies to clean
Mesa 5040b58efe with `git apply --whitespace=error-all`.

## How it was merged

The speed branch was written on Codex's build4 tree (78 series + uniform +
group), not on the combined driver, so 5 of its 39 patches would not stack
(`../speed-trial.txt`). Instead of stacking, `../scripts/merge.sh` does a
three-way merge per file: base = build4 tree, speed = build4 + all 39 patches,
ours = clean + Pi5-combined. Of the 10 files the branch touches, 7 merged on
their own (`merge-report.txt`). The other 3 were resolved by hand:

| File | Resolution |
|---|---|
| `v3d/patches/dispatch.cpp` | Speed renamed the shader-prepare entry to `command_prepare_variant(..., use_variant, slot)` with `v3d_prepare_shader5` as a wrapper. Kept that, and kept the combined driver's `v3d_opt_short_inputs` call at its start. |
| `v3d/v3d_program.c` | Call `command_prepare_variant` (speed) and then `command_lower_buffer_indices` (combined). |
| `compiler/nir/nir_lower_io_indirect_loads.c` | Kept the combined driver's version. Its forward GS/TCS rewrite of the same function replaces the speed branch's `compact` change to this file. |
| `v3d/v3dx_draw.c` | Merged cleanly as text but did not compile: the speed hunk tests `num_draws == 1` inside `v3d_draw_prepared`, which in the combined driver only ever sees one draw. Replaced with `shader_bias == 0`, so the small-vertex-ID path stays off when the shader adds a base vertex. |

`resolved.sha` lists the 10 resulting files, and `speed.sha` lists the libraries.

## Checks run on the M5 (no GPU)

* Build: GL `d993ae70`, Vulkan `ef92b30f` (unchanged from Pi5-combined). The
  same 9 compiler warnings as Pi5-combined, none new.
* GL 4.0 core, ES 3.2, same limits and extensions as Pi5-combined.
* `../scripts/tests.sh`: T1, T2, T3a, T3b and T4 pass. T3c is the known
  separate-stage crash, identical to Codex's forward build.
* Pi results: see `../README.md`.
