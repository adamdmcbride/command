# Upscale next: NIS, Catmull-Rom, edge and FSR 2 on the Pi 5 and the Iris 5100

The CPU and Vulkan checkerboard tests can run locally. See the [standalone test](../checkerboard/README.md).
The deployment jobs below are lab-specific. They depend on separate hardware, paths, drivers and captured frames.
They are optional and are never run by the Studio build.

| Measurement | Pi 5 | Iris 5100 |
| --- | --- | --- |
| NVIDIA Image Scaling (NIS), fragment and compute | yes, system V3DV and the v87 kit | yes, private HasVK |
| Catmull-Rom, Command's edge filter (fragment and compute) | yes, both drivers | already timed (free next to bilinear) |
| Godot FSR 2 at 0.67 vs bilinear vs native 720p | yes, v87 first, then the system driver | already timed |
| Checkerboard reconstruction prototype, columns pattern, both history filters, vs its own bilinear pass | yes, system and v87 | yes, system and HasVK |

## Start

From this Mac (the bundle is built on the M5, copied, and the job queued):

```
studio/upscale/next/deploy.sh pi --start      # waits on ~/claude-gpu.lock under command-fan-max
studio/upscale/next/deploy.sh iris --start    # systemd-run --user; waits on iris16/run.lock and the cooling lock
```

On the device itself, after a deploy: `~/claude-upnext/start-pi.sh` or `~/claude-upnext/start-iris.sh`.
Results are in `~/claude-upnext/runs/<time>/`: `results.txt` (every line; the last is
`UPNEXT_PI ...` or `UPNEXT_IRIS ...`), `samples.txt` (graph lines), and `pic-*.rgba` (1920x1080 RGBA).

Graph lines use the adaptive graph's format:
`sample upscale <impl> gpu=<ms> noise=<ms> machine=pi5|iris5100 driver=system|v87|hasvk ...`
- upchain impls: `bilinear catmull edge nis nis_gather` (fragment), and `bilinear_compute catmull_compute edge_compute
  nis_px_compute nis_compute nis_compute16 nis_compute_half` (compute). `gpu` is the upscale pass alone (PASS 1).
- Godot impls: `fsr2 fsr1 bilinear_godot`. `gpu` is the frame time minus native 720p in the same process.
- Checkerboard: `sample checkerboard columns_bilinear|columns_catmull|bilinear gpu=<ms> ...`, one 1920x1080 RGBA16F
  pass each (median of 5 x N back-to-back passes). The raw `vk_resolve` lines are kept in `results.txt` with the prefix `CB `.

## What each job does

**Pi** (`jobs/start-pi.sh` → `pi-upnext.sh` → `pi-bench.sh`):
- `start-pi.sh` checks that at most 2 upscale-next jobs are queued, builds `upchain_next` with g++, and checks `in720.rgba`
  (copied from `~/claude-upt/`). Then it runs `flock ~/claude-gpu.lock command-fan-max -- env -u DISPLAY -u WAYLAND_DISPLAY -u LD_PRELOAD timeout -k 10 1140 pi-upnext.sh`.
- `pi-upnext.sh` stops if Docker is on or the pwm-fan is not at max_state. It finds the live KDE session from
  `/run/command-kde/session.env` (kde02); if KDE is not running it fails and says why. It checks the SPIR-V checksums,
  and a fan watch logs `FAN_NOT_MAX` whenever the fan leaves maximum.
- It then runs three parts:
  1. Godot 4.8 Studio (`~/claude-pi/bin/godot`, Forward+, Vulkan) with `VK_DRIVER_FILES=/home/steamos/claude-vk14/v87/icd.json`.
     Modes are native720, bilinear, fsr2, fsr and native, at 120 frames each, in a window on the screen.
  2. In a konsole on the screen, first the checkerboard prototype (system driver, then v87, 60 passes per stamp), then
     upchain: 12 chains, each run once with the system driver and once with v87.
  3. Godot again with the system driver.
- Every process gets a throwaway HOME and is stopped at 82 C. If Godot logs the "fallback to the Mobile renderer"
  warning, the run is marked `renderer=mobile_fallback` and gives no graph lines.

**Iris** (`jobs/start-iris.sh` → `iris-upnext.sh` → `iris-bench.sh`):
- `start-iris.sh` builds `upchain_next` with c++ and starts `systemd-run --user --collect --unit=claude-upnext-iris`
  with `XDG_RUNTIME_DIR=/run/user/1000`.
- `iris-upnext.sh` needs a live KDE (kwin_wayland and plasmashell). Hyprland or no session fails with the reason. It finds
  the socket at run time from session.env, plasmashell's environment, kwin's `--socket`, or the only `wayland-N` socket.
- It takes `exec 9<~/command-hardware-test/iris16/run.lock; flock 9`, then `exec 8</run/command-cooling.request; flock -s 8`.
- It runs the checkerboard prototype (system driver, then HasVK, 150 passes per stamp), then 8 chains with HasVK (`~/.local/share/command-os/iris/mesa27-7fb148e3-native-v/hasvk.json`) in a konsole.
- A guard reads x86_pkg_temp every 0.5 s and stops the whole job at 95 C (`HOT_STOP`).
- On every exit the GPU clocks go back to 1100 max and 200 min (`sudo -n tee` on `gt_*_freq_mhz`), and the job logs `CLOCKS_RESTORED`.

Expected time (once the lock is held):
- **Pi:** about 12–16 min. Godot v87 takes 2–5 min (shader compiling with an empty cache); the chain part stops starting
  chains after 10 min; Godot on the system driver takes 2–4 min. Hard cap 19 min.
- **Iris:** about 4–8 min. It stops starting chains after 16.5 min.
- The checkerboard step adds about 1 min on each device (two drivers, a cooling wait of up to 20–30 s each, and the CPU
  reference resolve that `vk_resolve` checks against). It runs inside the same 19-minute cap.

## The NIS port

- Source: github.com/NVIDIAGameWorks/NVIDIAImageScaling, commit `35e13ba316c98eeecf16f37eae70ce88019911f6`
  ("NVIDIA Image Scaling v1.0.3", 2022-08-22). Licence: MIT (`shaders/nis/LICENSE.txt`).
- Vendored unchanged in `shaders/nis/` (SHA256):
  - NIS_Scaler.h `2d3bd5b45d6a0c4169fe36dfe349e7ff5a099dff6fb6876f8a3286489f74d3bf`
  - NIS_Config.h `f33c5dd82bb63f3c1cc7cefd86690053de0bd3fe0e730463a5e63e90e7778754`
  - NIS_Main.glsl `4fcd5d351ada2974110718e6b6adf294cdaf30356da4035761f3b8af56fba69a`
  - licence.txt `62207f1c0fae72800ea7d28ee108e7dbeb852dde20b00c70fc7b0d235e19e46d`
- Compute (`nis_upchain.comp`):
  - It is the official NVScaler with push constants instead of a UBO, and combined samplers. `build-next.sh` changes
    only the 5 `NVTEX_*` macro lines.
  - Variants: `nis_cs` (official 32x24 block, 21776 B shared), `nis_cs16` (32x16, 16208 B; fits the Pi's 16 KiB),
    `nis_cs_half` (official fp16 path, 13168 B; needs shaderFloat16).
  - A chain the device cannot run prints `SKIP <chain> needs ...` and the job goes on.
- Fragment (`nis_frag.glsl`):
  - The same maths per output pixel without shared memory: a 6x6 luma window, the 4 edge maps, the directional filters
    and LTI, from the same coefficient tables.
  - It also builds as an 8x8 compute pass (`nis_px_compute`). `nis_gather` reads the window with textureGather.
  - It copies one upstream detail: at the top and left edges the official shader reads source rows and columns -3 and -2
    from the far edge (unsigned wrap in its first 2x2 load).
- Constants: `nis_params.cpp` calls the SDK's own `NVScalerUpdateConfig` (sharpness 0.5, 1280x720 → 1920x1080). It
  writes the 28 push words and the fp16 coefficient tables (`nis_coef_*.rgba16f`).

Catmull-Rom and edge (`shaders/command_spatial.glsl`) come from Command's
`godot/foundation/upscale_shaders_v1.gd` (game commit e46031da8), with the same push interface as `spatial.glsl`.
The runner, `spatial.glsl`, `post.glsl` and `fullscreen.vert` originate in the temporal branch
(commit 70431511168e41bbd3108f7d2150f4560bf3ccd9). `upchain.h` contains the shared implementation.
Copy it alongside `upchain_next.cpp` for standalone builds. The classic `../bench/upchain.cpp`
also needs this header at its relative path. The extended entry point enables `groups=`, `needs=`,
`per N`, fp16 features and the caps line.

The classic and extended benchmarks share `../spatial.glsl`, `../post.glsl` and `../fullscreen.vert`.
For a standalone shader build, copy all three files into the parent of `next/` and run
`./next/build-next.sh bundle-out`. The deployment script stages all three files automatically.

## Checkerboard prototype

Both benchmarks use the headers and shaders in `checkerboard/` (see `checkerboard/SOURCE`).
Here `CB_TIME_PATTERN=1` times columns and time lines name the pattern. The classic entry point
in `../checkerboard/` always times checkerboard and keeps its original output format.
`build-next.sh` compiles its three shaders into `bin/cb/`. The start scripts build `bin/vk_resolve` (C++20) on the
device; if that build fails, the job carries on without this step and logs `CB_NOT_BUILT`.

## Checked on the M5 (`check/check-m5.sh`)

- `nisref.cpp` runs the official, unmodified `NIS_Main.glsl` with the VK sample's bindings, sampler and dispatch on
  the sample's 1080.png scaled to 720p. That output is the reference.
- Against the reference:
  - `nis_cs` and `nis_cs16` are bit-exact (max 0). `nis_cs_half` matches the official half build exactly (max 0).
  - `nis` (fragment) and `nis_px_compute` differ by at most 1 step (PSNR 105). `nis_gather` also differs by at most 1 step (PSNR 98).
  - Fragment and compute agree within 1 step for bilinear, catmull and edge.
- Every chain in `next.spec.in` runs on MoltenVK. The Godot script runs in Command Engine Studio 4.8 on the M5, with the
  window showing the scene.
- `deploy.sh pi --bundle-only` was rehearsed: `pi-bench.sh` ran on the M5 with a stand-in thermal zone (`THERMAL_ZONE`)
  and gave the expected `sample upscale` and `sample checkerboard` lines; `iris-bench.sh` was rehearsed the same way,
with MoltenVK standing in for HasVK. In both, `vk_resolve` printed `VK_RESOLVE PASS`. Nothing was run on the Pi or the Iris.
