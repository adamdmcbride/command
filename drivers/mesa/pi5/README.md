# Pi 5 Mesa driver source (V3D / V3DV)

This folder holds Codex's Pi 5 graphics port: Vulkan 1.4, desktop OpenGL toward 4.6 and OpenGL
ES 3.2 on VideoCore VII (V3D 7.1.10.2). Before this folder it existed only as loose files on
the M3 and M5. Copied here on 2026-12-18 (R-0645; first written as R-0643) so a disk cleanup can't lose it. The text of
each file is unchanged.

Every patch here applies to **Command Mesa `5040b58efe5f8b3894ef58aafa6b9ea67698f25f`**
(27.0.0-devel). That tree already contains `../command/patches/0001`.

## base/: the tested combined driver

The combined driver from `port17`, Codex's combined build of Dec 17. The files came from
`~/Developer/command-build/coord-635e-1212-1026/fleet/monitor/os-recovery-061-062-20261214/graphics-1215/port17/`.

- `Pi5.patch`: one flat patch of 129 files. Use it instead of the series, not on top of it.
  - Pi results:
    - Built as `pairvk.so` `5f3ef4e1` (V3DV) and `pairgl.so` `d1e0c0b1` (GL 4.0 core, ES 3.2).
    - V3DV passed 10/10 regression tests (Codex, Dec 18).
    - In a full Vulkan CTS run, 201,277 of the 205,123 fraction-3 cases finished with 0 failures (Claude, Dec 18).
  - `Pi5.sha` is its hash; `content.sha` lists the expected hash of every file after applying it.
- `series/`: the 134 patches in the order given by `order.txt`, with `bundle.sha` and the
  generated `saved.h`.
- `BUILD.md`, `deliver2.cmd`, `chain` and `paths`: Codex's build record.
  - Links into `joint2/`, `vk2/` and other folders point at the original location, which isn't copied here.
- `Standards.md`, `Hardware.md`, `FOCUSED.md` and `combined.md`: Codex's status pages as of Dec 17.

## pending/: work after the combined build, as found

There are 713 patches whose contents aren't in `base/`, grouped by the lane or workspace they came
from. They include:

- Double-precision math (`verify-port17`)
- GL 4.x lanes (`*46`, `*41`, `*40`), Vulkan lanes (`vulkan14`, `pi02-*`)
- Speed work (`soc40`)
- Derivatives (`native18`)

They are kept exactly as found. Many are successive versions of the same change.

`MANIFEST.tsv` has one row per unique file:
- `sha256` and `modified`
- `copies`: how many copies were found
- `locations`: every copy, as `M3:` under `fleet/monitor/` and `M5:` under `~/Developer/command-build/command-os/work/`
- `on_base` and `on_base_pi5`: whether the patch applies cleanly to the base and to the base plus `Pi5.patch`
  - `yes`: it applies
  - `in`: already contained
  - `no`: it needs its lane's earlier patches or another base

The newest finished fixes from these lanes are now combined in `combined/Pi5-combined.patch`
(Dec 18). It was built and checked offline on the M5 but has not run on the Pi. See
`combined/README.md` for what is in it and what was left out.

## Checking

```sh
components/mesa/pi5/check.sh /path/to/parent.tar.zst /scratch/dir
```

The script uses a disposable copy of the base:
1. Resets it to `5040b58efe`.
2. Checks `Pi5.patch` strictly, applies it, and checks every file against `content.sha`.
3. Records how each pending patch applies, then checks that `Pi5.patch` reverses cleanly.

Result on 2026-12-18 (M3):

> VERDICT Pi5.patch applies strictly and matches content.sha; pending on base: 594 no 119 yes;
> on base+Pi5: 18 in 548 no 147 yes

The base archive is Codex's `gl27-1216.6Rx9HcBx/build4/parent.tar.zst` on the M5
(sha256 `9ad7efb3…`). It is too large to keep in git.

The full map of the work is `Command-Engine/docs/agents/PI_GRAPHICS_MAP_2026-12-18.md`.
