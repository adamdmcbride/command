# Command's upscaler versions (R-0695)

`../cmd_upscale.glsl` is one source; `-D` switches make the versions in
`docs/render-plan/one-frame/CMD_UPSCALE.md`.

- `check-m5.sh`: correctness on the M5 (MoltenVK). Every base kernel must equal
  the separate shader it replaces, pixel for pixel; HALF within 1 step; GATHER
  equal to the four-read sharpen. First run (2026-12-19): all 96 switch
  combinations compile and pass spirv-val; bilinear, Catmull-Rom, edge, SGSR 1
  and fused SGSR 1 max diff 0; HALF max 1; GATHER vs reads max 0; the sharpen
  moves at most 8 steps.
- `pi-cmd.sh` + `next.spec.in`: Pi 5 timing of 22 chains on the system V3DV
  and the v87 kit, in a konsole on the KDE screen, under the GPU lock and the
  fan rule (reuses claude-upnext's `pi-bench.sh` and `common.sh`).
