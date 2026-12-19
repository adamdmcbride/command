# vp9gpu: VP9 decoding with CPU entropy decoding and Vulkan compute reconstruction

Sub-lane of the Pi 5 Vulkan Video lane (owner request R-0679). Entropy
decoding stays on the CPU and all reconstruction runs in Vulkan compute
shaders, so the decoder can later run on the Raspberry Pi 5's V3D GPU (Mesa
v3dv) and match the reference bit for bit.

**Nothing has run on V3D yet.** Every result below is from Mesa lavapipe
(CPU Vulkan) in the M5's Lima aarch64 guest. `scripts/pi-bringup.sh` is
written and staged on the Pi (built there on the CPU) but has not been run.

## Status (lavapipe, M5 guest)

| Set | Clips | Result |
|---|---|---|
| Official libvpx VP9 test vectors (every `vp9*` entry of libvpx 1.17.0 `test/test_vectors.cc`, with their `.md5`) | 314 | 314 bit-exact, every frame |
| Synthetic clips made with libvpx `vpxenc` (see below) | 16 | 16 bit-exact, every frame |

The official vectors cover profiles 0–3 (8/10/12-bit; 4:2:0, 4:2:2, 4:4:0,
4:4:4), every size from 2x2 to 66x66 and 196–226, odd sizes, all quantizers,
sharpness, deltaq, lf_deltas, bilinear/sharp/smooth filters, tiles 1x2 to
4x4 and 1x8, frame-parallel mode, intra-only frames
(`vp90-2-16-intra-only`), show-existing frames (`vp90-2-10-*`,
`vp90-2-17-*`), resizing with scaled references (`vp90-2-05-resize`,
`vp90-2-14-resize-*`, `vp90-2-18-resize`, `vp90-2-21-resize_inter_*`,
`vp90-2-13-largescaling`), segmentation, skip, big superframes, droppable
frames and SVC (`vp90-2-22-svc_*`).

Synthetic clips (`scripts/make-clips.sh`, sources from `scripts/make-source.py`):

| Clip | Size | Format | Features |
|---|---|---|---|
| c64 | 64x64 | 8-bit 4:2:0 | altref (hidden frames, superframes) |
| c176 | 176x144 | 8-bit 4:2:0 | 2 keyframes, altref |
| c176_tm | 176x144 | 8-bit 4:2:0 | cpu-used 0, high quality, ARNR |
| c176_lossless | 176x144 | 8-bit 4:2:0 | lossless (WHT) |
| c176_10 / c176_12 | 176x144 | 10 / 12-bit 4:2:0 (profile 2) | altref |
| c176_10_lossless | 176x144 | 10-bit 4:2:0 | lossless (WHT) |
| c176_444 / c176_444_10 | 176x144 | 8 / 10-bit 4:4:4 (profiles 1 / 3) | altref |
| c480 / c480_10 | 854x480 | 8 / 10-bit | 2 tile columns, cropped width |
| c480_rt | 854x480 | 8-bit | realtime CBR, error resilient |
| c1080 / c1080_10 | 1920x1080 | 8 / 10-bit | 4 tile columns, 2 tile rows (8-bit) |
| c2160 / c2160_10 | 3840x2160 | 8 / 10-bit | 8 tile columns (the 256-px minimum width), 4 tile rows (8-bit) |

FFmpeg was not used: the guest has no FFmpeg, and its libvpx-vp9 encoder is
the same libvpx encoder as `vpxenc`. The reference for synthetic clips is
`vpxdec --md5 --rawvideo` from a separate, unpatched libvpx 1.17.0 build.

## How it works

```
 IVF/WebM ──> libvpx (patched): headers, probabilities, bool decoder, modes,
              MVs, coefficients ──hooks──> capture.cpp: GPU records
                                              │
 Vulkan compute, one command buffer per coded frame:
   inter.comp   8-tap / bilinear prediction (all filters, compound, scaled
                references), one workgroup per prediction block
   tx.comp      inverse DCT/ADST 4–32 and WHT, added to the prediction (inter)
                or stored as residual (intra)
   intra.comp   all 10 intra modes + residual, superblock wavefront
                (step = row + col), one chain per superblock and plane
   lf.comp      loop filter 4/8/16, superblock wavefront (step = col + 2 row),
                vertical then horizontal edges per superblock as libvpx
```

- **CPU side.** libvpx 1.17.0 with a small patch
  (`patches/0001-gpu-reconstruction-hooks.patch`, 4 hooks and one control).
  `decode_block()` still reads modes and decodes tokens in upstream order; the
  hook (`src/vp9vk/capture.cpp`) mirrors libvpx's reconstruction loops and
  emits records instead of pixels: prediction geometry exactly as
  `dec_build_inter_predictors()` computes it (including
  `clamp_mv_to_umv_border_sb`, `vp9_scale_mv` and the scale functions for
  scaled references), transform blocks with their dequantised coefficients,
  intra blocks with their edge availability, and per-8x8 loop-filter cells.
  The loop-filter cells come from replaying libvpx's
  `filter_selectively_vert_row2` / `filter_selectively_horiz` /
  `vp9_filter_block_plane_non420` loops over the adjusted masks, so libvpx's
  dual-filter level sharing and 4x4-internal rules are kept exactly.
- **No border-extension pass.** libvpx extends reference borders (emulated
  edge in `extend_and_predict`, or reads from the extended border) only for
  samples outside the reference's visible (crop) area. The inter shader clamps
  every reference fetch to the reference's crop size, which gives the same
  sample in every case, so frame slots are stored without borders.
- **Intra edges.** The intra shader clamps edge fetches to the decoded area
  (`y_width`/`uv_width`, 8-aligned), which reproduces every branch of libvpx's
  `build_intra_predictors()` (fast path, right/bottom extension, 4x4
  above-right). Above-right never crosses the block (`have_right`), so a
  superblock depends only on its left, above and above-left neighbours.
- **Transforms without int64.** V3D has no 64-bit integers
  (`shaderInt64` is not supported by v3dv). `scripts/gen_txfm.py` converts
  libvpx's high-bitdepth 1-D transforms (`vpx_dsp/inv_txfm.c`) to GLSL. For
  10/12-bit, every product `x * cospi` is kept exactly as
  `hi * 2^14 + lo` (`hi = (x >> 14) * c`, `lo = (x & 16383) * c`), sums add
  the parts, and `dct_const_round_shift` is `hi + ((lo + 8192) >> 14)`, which
  equals the 64-bit result. 8-bit uses plain 32-bit ints, as libvpx's 8-bit
  path does for valid streams.
- **Frames** are storage buffers of `uint8_t` (8-bit) or `uint16_t`
  (10/12-bit), one per libvpx frame buffer index, sized to whole
  superblocks. The device needs `storageBuffer8BitAccess` and
  `storageBuffer16BitAccess` (both supported by v3dv).
- **Output.** One frame per packet, the last shown frame, as libvpx outputs
  (SVC superframes carry several shown spatial layers).

## Bugs found while bringing it up

- 4:4:0 loop filter: the horizontal pass used the vertical line count
  (`64 >> ss_y`) for columns, so half the columns were not filtered.
- SVC: every shown frame of a superframe was output; libvpx outputs only the
  last one per packet.
- (Tooling) vpxenc waits for a "Continue? (y)" answer on configuration
  warnings; clips are made with stdin from /dev/null.

## Timing mode

`vp9gpu --timing` prints coded/shown frames, total time and fps, per coded
frame CPU parse ms (libvpx + record building), record/upload ms and GPU wait
ms, and per-stage GPU ms from timestamps (inter, transform, intra, loop
filter). Lavapipe numbers measure the CPU emulation, not V3D; they are only
for spotting regressions. Example (lavapipe, 4 threads, M5 guest):

| Clip | parse ms/frame | GPU inter / tx / intra / LF ms |
|---|---|---|
| c1080 | 15.2 | 149.9 / 81.7 / 27.3 / 31.9 |
| c2160 | 67.9 | 323.4 / 24.5 / 43.4 / 30.9 |

## Sources and licences (R-0673)

| What | Source | Version | Licence | Checksums |
|---|---|---|---|---|
| libvpx (CPU parser, patched; also the unpatched reference decoder/encoder) | https://chromium.googlesource.com/webm/libvpx | v1.17.0, commit `6df3ec34557879fff673706f4a1d9fbd0f3a6f0e` | BSD-3-Clause + patent grant | LICENSE sha256 `8267348d5af1262c11d1a08de2f5afc77457755f1ac658627dd9acf71011d615`, PATENTS sha256 `cc3273e0694ea5896145e0677699b53471b03ea43021ddc50e7923fbb9f5023c` |
| libvpx VP9 test vectors + .md5 (314 + 314 files, 26 MB) | https://storage.googleapis.com/downloads.webmproject.org/test_data/libvpx/ | as listed by libvpx 1.17.0 `test/test_vectors.cc` | WebM Project test data published for libvpx's test suite; used here for testing only, not redistributed | each file checked against libvpx `test/test-data.sha1` by `scripts/fetch-vectors.sh` |
| Vulkan-Headers (build only) | https://github.com/KhronosGroup/Vulkan-Headers | v1.4.363 (tarball reused from av1gpu) | Apache-2.0 | tarball sha256 `cbaf687d3c59b9666fe080e7f8396b6b4f4d344a768ee6b337c59852f4526b68` |
| libwebm mkvparser + libvpx `webmdec.cc` (WebM input) | inside the libvpx tree above | same | BSD-3-Clause | same |
| glslang / spirv-val | LunarG Vulkan SDK 1.4.363.1 already on the M5 | glslangValidator 16.6.0 | BSD/Apache-2.0 | not downloaded by this lane |

Copied from av1gpu (this repository's own code): `src/app/ivf.*`,
`src/app/md5.*`, `src/app/vk_setup.*` (vk_setup now enables 8/16-bit
storage), and the Pi lock/run script pattern.

### Prior art looked at

- **No open-source compute-shader VP9 decoder was found** (GitHub,
  freedesktop GitLab, Chromium/libvpx, OpenCL/CUDA searches).
- Vulkan Video VP9 (`VK_KHR_video_decode_vp9`, FFmpeg `vulkan_vp9.c`, Mesa
  radv/anv) drives fixed-function decoders, not shaders: not usable on V3D.
- Intel `intel-hybrid-driver` (https://github.com/intel/intel-hybrid-driver,
  MIT) is the closest design: CPU entropy decoding plus GEN media kernels
  through cmrt. The kernels are GEN assembly, so only the split was reused.
- AOMedia `av1-xbox-one` (our av1gpu): its host layer has a VP9 allocator
  name, hinting at an unreleased Xbox VP9 GPU decoder; its AV1 HLSL shaders
  use AV1 rounding and transforms, so none were reusable. Its lesson about
  64-wide lockstep assumptions was kept in mind: every shader here uses
  explicit barriers and makes no subgroup-size assumption.
- FFmpeg `libavcodec/vp9*.c` and libvpx C code are the bit-exact
  references. The shaders are new GLSL written from libvpx's C
  (`vpx_dsp/inv_txfm.c` (generated), `intrapred.c`, `loopfilter.c`,
  `vpx_convolve.c`, `vp9/common/vp9_reconintra.c`, `vp9_loopfilter.c`).

## Files

- `fetch.sh` — pinned libvpx checkout, licence checks, applies `patches/series`.
- `patches/0001-gpu-reconstruction-hooks.patch` — libvpx hooks
  (`vp9/decoder/vp9_gpu_hooks.h`, `VP9D_SET_GPU_HOOKS`; loop filter and
  multithreaded tile decoding are skipped when hooks are set).
- `src/vp9vk/capture.cpp` — block/LF capture; `decoder.cpp` — Vulkan backend.
- `src/app/vp9gpu_main.cpp` — test app (IVF and WebM input).
- `shaders/` — GLSL; `txfm_gen.glsl` is generated by `scripts/gen_txfm.py`.

## Commands

From this Mac:

```
scripts/build-m5.sh          # sync, shaders on the M5 host, libvpx + vp9gpu in the guest
scripts/pi-stage.sh          # copy everything to the Pi and build there (CPU only)
```

In the M5 guest (`cd ~/Developer/command-build/command-os && builder/guest ...`):

```
bash $G/src/vp9gpu/scripts/make-clips.sh small|large   # synthetic clips (vpxenc)
bash $G/src/vp9gpu/scripts/ref-md5.sh                  # clips/*.ivf.md5 with vpxdec
bash $G/src/vp9gpu/scripts/m5-check.sh $G/clips/*.ivf $G/vectors/*.webm [-- --timing]
```

On the M5 host: `scripts/fetch-vectors.sh <libvpx> <out>` downloads and
sha1-checks the official vectors.

Test app:

```
vp9gpu [--md5] [--timing] [--frames N] [--shaders DIR] [--check FILE.md5] [--out FILE.yuv] INPUT
```

Pi (only when the coordinator says the GPU is free):

```
bash ~/claude-vkvideo/vp9gpu/src/vp9gpu/scripts/pi-locked-show.sh 3600 \
  ~/claude-vkvideo/vp9gpu/src/vp9gpu/scripts/pi-bringup.sh ~/claude-vkvideo/vp9gpu/runs/<name>
```
