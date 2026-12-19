# h264gpu: H.264 decoding with Vulkan compute (Pi 5 lane, stage 1)

h264gpu is a standalone Linux test decoder for H.264. The Raspberry Pi 5 has
no H.264 hardware, so the plan (owner approval R-0679) is:

- **CPU:** entropy decoding: SPS/PPS/slice headers, CAVLC and CABAC,
  macroblock types, motion vectors, residual levels, POC and DPB management,
  and the loop filter's edge decisions (bS, alpha, beta, tc0).
- **GPU (Vulkan compute):** all reconstruction. That covers dequantisation,
  the 4x4/8x8 inverse transforms and DC Hadamards; intra 4x4/8x8/16x16 and
  chroma prediction, and I_PCM; quarter-pel luma and eighth-pel chroma inter
  prediction with explicit/implicit weighting, B-frames and direct modes; and
  the in-loop deblocking filter.

Stage 1 is this test decoder, validated on lavapipe. Running it on the Pi 5
GPU (Mesa V3DV) and integrating it as `VK_KHR_video_decode_h264` are later
stages.

**Nothing has run on V3D yet.** Every result below is from lavapipe (Mesa
25.0.7 llvmpipe) in the M5's Lima aarch64 guest.

The Vulkan backend (`src/h264vk/`) follows av1gpu's host-layer design, so it
can later move into a driver:

- no window system and no global state;
- the device, queue, family and `vkGetInstanceProcAddr` are passed in
  (`h264vk::DeviceCreateInfo`);
- SPIR-V comes from a caller-supplied loader;
- one command buffer per picture, with a ring of upload contexts, so several
  pictures can be in flight.

## Status (2026-12-19)

| What | Where | Result |
|---|---|---|
| Build: patched FFmpeg 7.1.6 h264 parser, C++ host, 3 compute shaders (glslang 15.2, spirv-val clean) | M5 Lima guest (aarch64) | done |
| x264 clips, 176x144 to 3840x2160 (table below) | M5 lavapipe | **18/18 bit-exact**, every frame, per plane |
| ITU-T H.264.1 conformance streams (AVCv1 + FRExt, 4:2:2 set excluded) | M5 lavapipe | see "Conformance" below |
| Progressive, PAFF (field pictures), MBAFF, monochrome 4:0:0 | M5 lavapipe | bit-exact |
| High 10 / 4:2:2 / 4:4:4 / lossless (transform bypass) | | not supported; refused with exit code 3 and an "UNSUPPORTED" message |
| V3D (Pi 5): runs, bit-exactness, fps, per-stage GPU ms | Pi | **not run**. The Pi GPU is held by the lane's conformance run. `scripts/pi-bringup.sh` is written but has not been run (see "Running on the Pi"). |

### x264 clips (lavapipe, `scripts/run-suite.sh G clips`)

Sources come from the stock FFmpeg build's `testsrc2` or `mandelbrot`
filters, with noise added (`scripts/make-clips.sh`). The encoder is x264
(stable branch, commit b35605ac). Each reference is the stock FFmpeg 7.1.6
software decoder with `-strict strict`; the per-frame MD5 is taken over Y+U+V
and over each plane.

| Clip | Size | Frames | Encoder settings | Result |
|---|---|---|---|---|
| i144_nodb | 176x144 | 4 | Baseline, all intra, deblocking off | bit-exact |
| i144 | 176x144 | 4 | Baseline, all intra | bit-exact |
| bl144 | 176x144 | 30 | Baseline, P frames | bit-exact |
| bl144_ci | 176x144 | 30 | Baseline, constrained intra | bit-exact |
| bl144_sl4 | 176x144 | 30 | Baseline, 4 slices | bit-exact |
| main144 | 176x144 | 30 | Main CABAC, 3 B-frames, B-pyramid, weightp 2 | bit-exact |
| main144_nodb | 176x144 | 30 | Main, 3 B-frames, deblocking off | bit-exact |
| main144_tdir | 176x144 | 30 | Main, temporal direct | bit-exact |
| high144 | 176x144 | 30 | High, 8x8 transform, B-pyramid, weightp 2 | bit-exact |
| high144_cavlc | 176x144 | 30 | High CAVLC, 8x8 transform | bit-exact |
| high144_no8x8 | 176x144 | 30 | High, no 8x8 transform | bit-exact |
| high144_sl3 | 176x144 | 30 | High, 3 slices | bit-exact |
| high144_ref4 | 176x144 | 30 | High, 4 refs, strict B-pyramid, weightp 1 | bit-exact |
| main480 | 854x480 | 30 | Main, 3 B-frames | bit-exact |
| high480_db | 854x480 | 30 | High, deblock -2:2 | bit-exact |
| high1080 | 1920x1080 | 30 | High, preset medium | bit-exact |
| high1080_sl8 | 1920x1080 | 30 | High, 8 slices | bit-exact |
| high2160 | 3840x2160 | 10 | High, preset fast | bit-exact |

### Conformance (lavapipe, `scripts/run-suite.sh G conf`)

The streams are the official ITU-T H.264.1 conformance bitstreams, downloaded
from https://www.itu.int/wftp3/av-arch/jvt-site/draft_conformance/ (AVCv1/
and FRExt/; the Hi422 4:2:2 set was not fetched). Their sha256 values are in
`conformance-SHA256SUMS.txt`. The reference for each stream is the stock
FFmpeg software decoder with `-strict strict`; FFmpeg's own FATE suite checks
the same streams against the JM decoder.

CONFORMANCE_TABLE

## Design

### CPU side: FFmpeg's h264 decoder with hooks

`patches/0001-h264gpu-hooks.patch` (against FFmpeg 7.1.6, LGPL-2.1-or-later)
adds `libavcodec/h264gpu_hook.h`. When `ff_h264gpu_hooks` is set:

- parsing stores raw coefficient levels: the PPS dequantisation tables become
  64, so FFmpeg's `(level * 64 + 32) >> 6` returns the level. The real tables
  go to the GPU, which computes `int16((level * dq + 32) >> 6)` as FFmpeg would;
- `ff_h264_hl_decode_mb()` hands each macroblock to the hook instead of
  writing pixels. The hook receives flags, QPs, cbp, prediction modes
  (already remapped for availability), the samples-available masks, per-4x4
  refs and MVs, coefficients and PCM samples;
- the loop filter still decides every edge on the CPU, but each pixel-filter
  call (12 kinds: luma/chroma, normal/intra, vertical/horizontal, MBAFF) goes
  to the hook as an edge record (position, kind, alpha, beta, tc0);
- `ff_h264_field_end()` tells the hook that a picture (frame or field) is
  complete.

With the hook unset, FFmpeg behaves as upstream. The decoder runs
single-threaded with error concealment off and `strict_std_compliance =
strict`, which takes the output delay from the SPS rather than the
low-delay heuristic that drops late frames.

Decoded pictures live in one GPU storage buffer (`Backend::EnsurePool`).
FFmpeg's `get_buffer2` hands out "CPU" frames, backed by untouched anonymous
memory, whose buffer opaque names the pool slot. FFmpeg only computes
addresses in them: reference lists name slots, and edge records turn back
into positions. Gap frames share buffers by reference in FFmpeg 7.1, so no
pixels are copied.

### GPU side: three compute shaders

| Shader | Workgroup | Work |
|---|---|---|
| `inter.comp` | 64 threads per macroblock | I_PCM, and inter MBs: luma 6-tap MC from a register window (each thread makes one output word: 4 pixels of a 4x4 block, from 6 rows x 3 words), chroma bilinear, explicit/implicit weights, residual (`resid.glsl`) |
| `intra.comp` | 64 threads per macroblock | Intra 4x4/8x8/16x16 and chroma prediction (incl. FFmpeg's MBAFF + constrained-intra "ALZHEIMER" chroma modes), DC Hadamards, residual |
| `deblock.comp` | 16 threads per macroblock | Replays the macroblock's edge records in the CPU's order with FFmpeg's sample filters |

Dependencies inside a picture:

1. **Inter and PCM** macroblocks only read reference pictures, so they run in
   a single dispatch.
2. **Intra** macroblocks need their left, top, top-left and top-right
   neighbours, so they run in wavefronts `t = mb_x + 2 * mb_y`, one dispatch
   per non-empty wave. In MBAFF frames the waves cover macroblock pairs:
   `t = 2 * (mb_x + 2 * pair_row) + bottom`.
3. **Deblocking** follows the same wavefronts. It runs after all
   reconstruction, so intra prediction always sees unfiltered samples.
   Deblocking wave t changes only macroblocks of waves t-2..t, and no intra
   macroblock from wave t+4 onward reads them (t+8 in MBAFF sub-waves). The
   default schedule therefore issues deblock wave t together with intra wave
   t+4, with one barrier after the pair. `--no-merge` keeps the stages
   separate, for timing.

Field pictures (PAFF) address every other row of the frame. MBAFF field
macroblocks do the same inside their pair. Intra neighbours are read in the
macroblock's own sampling grid, as FFmpeg does. Field references use FFmpeg's
`(16 + ref) ^ (mb_y & 1)` indices into a 48-entry table. In 4:0:0 streams the
chroma planes are written as 128, as FFmpeg's yuv420p output has them.

### Measured wavefront cost (lavapipe, `--timing`)

Taken 2026-12-19 11:43 with the M5 host at load 7 from other lanes, without
`--md5`; for each stream, the second of two runs. GPU ms per picture come
from Vulkan timestamps. With merging, "intra lead" covers the first 4 (MBAFF:
8) intra waves and "intra+deblock" the merged rest.

| Stream | Pictures | Dispatches / barriers per picture (merged; separate) | GPU ms/picture merged: inter, intra lead, intra+deblock | Separate: inter, intra, deblock | fps merged / separate |
|---|---|---|---|---|---|
| i144 (176x144, all intra) | 4 | 54 / 31; 54 / 54 | 0.02, 0.54, 1.86 | 0.02, 3.76, 1.17 | 366 / 187 |
| main480 (854x480, B-frames) | 30 | 215 / 112; 215 / 215 | 2.06, 0.08, 11.40 | 2.20, 6.73, 5.88 | 64 / 60 |
| high1080 (1920x1080) | 30 | 298 / 251; 298 / 298 | 25.6, 0.68, 22.6 | 22.2, 2.82, 14.6 | 19 / 23 |
| high2160 (3840x2160) | 10 | 941 / 509; 941 / 941 | 73.6, 0.32, 68.5 | 73.7, 30.4, 37.9 | 6.6 / 6.6 |
| CAMA3_Sand_E (MBAFF, 720x576) | 50 | 133 / 80; 133 / 133 | 1.22, 0.13, 3.13 | 1.07, 2.41, 2.89 | 196 / 142 |

The CPU side (FFmpeg parsing plus recording, without GPU waits) measures
about 3 ms per 480p picture, 6-8 ms per 1080p picture and 20 ms per 2160p
picture on the M5 guest; the Pi's Cortex-A76 will be slower. The wavefront
dispatch count is about `mb_width + 2 * mb_height` per stage: 256 waves at
1080p and 510 at 2160p.

Lavapipe runs on the M5's CPU, so these numbers say little about V3D. The
other lanes' builds also load the M5 heavily, and single runs vary by 2x;
the table uses A/B runs taken back to back. The dispatch and barrier counts
are what will matter on V3D, where every dispatch is a CSD job.

Optimisations tried:

- **Register-window luma MC:** kept. On lavapipe, inter time per 1080p
  picture went from 18.5 to 11-13 ms.
- **Shared-memory 9x9 reference windows:** rejected. They were slower on
  lavapipe (19 to 30 ms), and V3D has no dedicated shared memory (Mesa
  lowers it to TMU memory accesses).
- **Merged intra/deblock waves:** kept. Barriers per picture fell from 298 to
  250 (1080p, mostly P/B) and from 54 to 31 (176x144 I-frames).

## Building and testing (M5 guest)

```sh
# once, in the guest: tools and sources (official upstream, sha256 recorded)
bash scripts/fetch-tools.sh $G
bash scripts/build-deps.sh $G        # patched FFmpeg, stock ffmpeg CLI, x264
# from this Mac: sync, build shaders (spirv-val) and the decoder (-j4)
scripts/build-m5.sh
# in the guest: clips + references, conformance streams + references
bash scripts/make-clips.sh $G
bash scripts/fetch-conformance.sh $G
bash scripts/run-suite.sh $G all     # -> t/results-all.tsv, t/conf/pass.txt
# from this Mac: a few streams, with timing
scripts/m5-check.sh --timing high1080 CAMA3_Sand_E
```

`$G` is `/mnt/command-os/work/claude-vkvideo/h264gpu`. The guest uses
av1gpu's lavapipe unpack (`../av1gpu/lvp`, read-only) and a throwaway HOME
(`$G/home`).

Decoder options:

```
h264gpu --spv DIR [--md5] [-o out.yuv] [--frames N] [--timing]
        [--frames-in-flight N] [--no-merge] clip.h264
h264gpu --md5-yuv W H file|-     per-frame MD5 of raw yuv420p
h264gpu --md5-y4m file|-         per-frame MD5 of yuv4mpeg
```

- `--md5` prints `frame N <Y+U+V> <Y> <U> <V>` for the cropped picture.
- Exit code 3 means an unsupported stream.
- `H264VK_IGNORE_STORAGE_LIMIT=1` (test-only) allows buffers above the
  device's `maxStorageBufferRange`. That is 128 MiB on lavapipe; the 2160p
  clip fits without it.

## Running on the Pi (written, not run)

- `scripts/pi-stage.sh` (from this Mac) copies the sources, the clips with
  their references and the lavapipe-passing ITU streams to
  `~/claude-vkvideo/h264gpu` on `pi5-command`. It then runs
  `scripts/pi-build.sh` there: CPU only, nice 19, no GPU, nothing installed.
- `scripts/pi-bringup.sh` is the first V3D run. Start it through
  `scripts/pi-locked-show.sh`, which takes the shared GPU lock, sets the fan
  to maximum and shows the run on the Pi's screen. Its steps are: one
  intra picture with one picture in flight, then intra clips, inter clips,
  the large clips with `--timing`, and finally the ITU streams. It stops at
  the first mismatch, crash, timeout or GPU reset.
- `scripts/pi-check.sh` runs a list of streams with the lane's private
  Vulkan kit (`kit-v31s`, see `pi-env.sh`).

## Sources, licences and prior art

### Used

| What | Source | Version / commit | Licence | sha256 |
|---|---|---|---|---|
| FFmpeg (h264 parser: vendored by patch; stock CLI for references and clip sources) | https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz (+ .asc) | 7.1.6 | LGPL-2.1-or-later (built without GPL parts) | d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f (.asc 70059e1c3c48ccc11ab245c8d57c3d76b2ceb714ab797b0d4037346a1f15c1cd) |
| x264 (test clips only) | https://code.videolan.org/videolan/x264.git | stable, b35605ace3ddf7c1a5d67a2eb553f034aef41d55 | GPL-2.0-or-later (tool, not linked) | git commit |
| glslang-tools (Debian trixie) | deb.debian.org (`apt-get download`, unpacked only) | 15.1.0+1.4.309.0-1 arm64 | BSD-3/Apache-2.0 | 211d229e8c28f79b6d3949193299fe28dab63d37237b6fff13425466ace5adf6 |
| spirv-tools (Debian trixie) | deb.debian.org | 2025.1~rc1-1 arm64 | Apache-2.0 | 43a80e52a5b07920fd567cf97bddd0a68c50dab5296a7531385f5ec880c16345 |
| Vulkan-Headers | https://github.com/KhronosGroup/Vulkan-Headers (copy of av1gpu's download) | v1.4.363 | Apache-2.0 | cbaf687d3c59b9666fe080e7f8396b6b4f4d344a768ee6b337c59852f4526b68 |
| ITU-T H.264.1 conformance bitstreams | https://www.itu.int/wftp3/av-arch/jvt-site/draft_conformance/ | as served on 2026-12-19 | ITU-T test material | `conformance-SHA256SUMS.txt` |
| av1gpu host-layer design, `vk_setup`, `md5` | `../av1gpu` (this lane) | | BSD-2-Clause | |

Licensing:

- The shaders port FFmpeg's arithmetic (h264idct, h264pred, h264qpel,
  h264dsp templates), so they are marked LGPL-2.1-or-later, and so is the
  patch.
- The host C++ (`src/`) is BSD-2-Clause.
- Integrating this into Mesa (MIT) needs either the shaders re-derived from
  the H.264 specification alone or an LGPL component. Decide before stage 3.

### Surveyed

| Project | URL | Commit | Licence | Notes |
|---|---|---|---|---|
| cu264 | https://github.com/cabra-lat/cu264 | 361d563f2888f0a10d799e7d36045c069169f1cc | GPL-2.0-or-later | CUDA H.264 reconstruction with CPU parsing; intra wavefront `x + 2y` on persistent kernels (needs inter-workgroup forward progress, which V3D does not promise). Confirmed the wavefront shape; no code used. |
| bc250-vaapi | https://github.com/MTSistemi/bc250-vaapi | 6a26f84d5a456a58f7c9927bdcf350ffc5c8e486 | GPL-3.0 | Vulkan compute H.264/HEVC *encoders*; its decoders run on the CPU. Not used. |
| Soy264 | https://github.com/SoylentGraham/Soy264 | 8b1749b9bef4cf2ccf742620bdc32a4451980764 | none stated | OpenCL experiment (2013), incomplete. Not used (no licence). |
| FFmpeg Vulkan compute decoders (FFV1, ProRes, APV) | https://github.com/FFmpeg/FFmpeg (libavcodec/vulkan_*.c, libavcodec/vulkan/) | ba1c5ca5783518dd70ac9a4d39456f7be247f253 | LGPL-2.1-or-later | Structure (entropy, barrier, transforms); there is no H.264 compute path. |
| FFmpeg h264 (parser, h264dsp/qpel/pred) | same | 7.1.6 release | LGPL-2.1-or-later | **Used**: the bit-exact reference and the CPU entropy decoder. |
| Mesa gallium vl shader MPEG-2 decoder | https://gitlab.freedesktop.org/mesa/mesa (removed in 214a431cafa5227571111841cdd864112ca1f97c; last tree b16910031bbef5a5f44b26fb7c75c7fb4b97acb4) | | MIT | Old shader-based IDCT/MC design; for reference only. |
| openh264 | https://github.com/cisco/openh264 | v2.7.0, d6f1960cdd746f6dc2702d90a4162d483b932782 | BSD-2-Clause | Possible MIT-compatible parser base: CABAC, B-frames and weighted prediction, but no interlace. Not used; FFmpeg covers PAFF/MBAFF. |
| JM reference decoder | ITU-T/JVT | | ITU | Not needed: FFmpeg passes the same conformance streams. |

Papers (from the survey; titles not re-checked here):

- Pieters et al., IEEE TCSVT 2011, DOI 10.1109/TCSVT.2011.2105553: GPU
  H.264 reconstruction, including deblocking-filter independency;
- Pieters et al. 2009;
- Meenderinck et al. 2009: the 2D-wave parallelisation of H.264 decoding;
- Cheung et al. 2009: video coding on GPUs.

Patent caution: US12355968 (Microsoft) describes GPU wavefront
intra/loop-filter scheduling. It is noted here for the owner, not assessed.

## Bugs found while bringing it up

- Chroma deblocking added 1 to tc0 a second time. FFmpeg's caller already
  passes `tc0 + 1` for chroma and the filter skips when `tc <= 0`. The fix
  made all x264 clips bit-exact.
- 298 of 300 frames output: FFmpeg's low-delay heuristic ("Increasing reorder
  buffer") drops late frames when `has_b_frames` is not known up front. Both
  h264gpu and the references now use `-strict strict` (output delay from the
  SPS). This changes no pixels.
- The FFmpeg build needed `git apply` (the guest has no `patch`) and forward
  declarations in `h264_slice.c`.
- The clip generator needed `-filter_complex` sources, because the stock
  ffmpeg is built without libavdevice and so has no `-f lavfi`.
