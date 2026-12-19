# av1gpu: AV1 decoding with Vulkan compute (Pi 5 lane, stage 1)

av1gpu is a standalone Linux test decoder for AV1. It is built from AOMedia's
**av1-xbox-one**, with that project's D3D12 host layer ported to Vulkan.
Entropy decoding (bitstream parsing and coefficients) runs on the CPU. All
reconstruction runs in 83 compute shaders:

- inverse transforms
- intra and inter prediction, including warp, OBMC, compound and scaled references
- deblocking, CDEF and loop restoration
- superres
- film grain

The owner approved this work as R-0679. Stage 1 is this test decoder.
Integrating it into Mesa V3DV as `VK_KHR_video_decode_av1` is a later stage.

The Vulkan backend (`src/av1vk/`) can later run inside a driver:

- no window system and no global state;
- the device, queue, queue family and `vkGetInstanceProcAddr` are passed in
  (`av1vk::DeviceCreateInfo`);
- SPIR-V comes from a caller-supplied loader;
- every frame records into its own command list, so several frames can be in flight.

## Status (2026-12-19)

| What | Where | Result |
|---|---|---|
| Build: CPU decoder, Vulkan backend, 83 shaders as SPIR-V (glslang 16.2, spirv-val clean, binding layout checked) | M5 Lima guest (aarch64), shaders on the Pi | done |
| Bit-exact vs dav1d, every frame (lavapipe, Mesa 25.0.7) | M5 guest | **all clips tested: see the table below** |
| 4K clips | M5 lavapipe | bit-exact. The 4K frame pool is 330 MB, above lavapipe's reported `maxStorageBufferRange` of 128 MiB (V3D: 1 GiB). av1gpu refuses such buffers unless the test-only `AV1VK_IGNORE_STORAGE_LIMIT=1` is set; lavapipe handles the larger range in practice. |
| V3D (Pi 5, kit-v31s): runs, bit-exactness, fps, per-stage GPU ms | Pi | **not run yet**. The GPU lock was reserved (R-0687 conformance run) when the decoder became bit-exact. Binaries, SPIR-V, clips and references are staged on the Pi. `scripts/pi-bringup.sh` is the first run (see "Running on the Pi"). |

### Bit-exactness on lavapipe (M5 guest, `scripts/m5-frames.sh`)

Each frame's MD5 over the Y, U and V planes is compared with dav1d. For the
six Big Buck Bunny clips, the references were made with dav1d 1.5.3 on the
Pi; all other references come from dav1d 1.5.1 (Debian).

| Clip | Encoder | Size | Bits | Tools | Frames | Result |
|---|---|---|---|---|---|---|
| t64 | libaom | 64×64 | 8 | | 3 | bit-exact |
| t144 | libaom | 176×144 | 8 | | 8 | bit-exact |
| t144s | SVT-AV1 | 176×144 | 8 | | 8 | bit-exact |
| t144p10 | SVT-AV1 | 176×144 | 10 | | 8 | bit-exact |
| t480 | SVT-AV1 | 854×480 | 8 | loop restoration | 10 | bit-exact |
| t480a | libaom | 854×480 | 8 | local warp | 10 | bit-exact |
| fg1, fg10 | libaom | 854×480 | 8 | film grain test vectors 1, 10 | 6 + 6 | bit-exact |
| fg1p10 | libaom | 176×144 | 10 | film grain test vector 1, filter intra | 6 | bit-exact |
| sr | libaom | 854×480 | 8 | superres (also on key frames) | 6 | bit-exact (every in-loop filter combination) |
| srp10 | libaom | 176×144 | 10 | superres | 6 | bit-exact |
| sb128 | libaom | 854×480 | 8 | 128×128 superblocks, 2×2 tiles | 8 | bit-exact |
| sb128p10 | libaom | 1920×1080 | 10 | 128×128 superblocks, 4 tile columns | 8 | bit-exact |
| av1-1080 | SVT-AV1 CRF | 1920×1080 | 8 | | 120 | bit-exact |
| av1hi-1080 | SVT-AV1 high bitrate | 1920×1080 | 8 | | 120 | bit-exact |
| av1m10-1080 | SVT-AV1 | 1920×1080 | 10 | | 120 | bit-exact |
| av1-2160, av1hi-2160, av1m10-2160 | SVT-AV1 | 3840×2160 | 8/8/10 | 128×128 superblocks | 120 each | bit-exact (with `AV1VK_IGNORE_STORAGE_LIMIT=1`) |

`av1gpu_idct_test` runs every inverse-transform shader directly (153 size and
type cases) and compares it with libaom's C transforms. It passes at normal
and large coefficient amplitudes.

### Speed and per-stage GPU time

None measured on V3D yet: the Pi runs are pending. `av1gpu --timing` prints:

- `RESULT`: wall time and fps;
- `CPU`: decode-call ms per frame, decode-thread CPU ms per frame (the
  entropy/parse part), command recording ms, output ms;
- `GPU`: submits, dispatches and barriers per submit;
- `STAGES`: GPU ms per frame from Vulkan timestamps around each stage. The
  stages are pred-blocks, idct, intra+recon, inter, loopfilter, cdef, lr,
  superres, ext-borders, film-grain, copy-plane and copy-out.

For scale only (not a Pi number): on the M5's lavapipe (CPU rasteriser, M5 Max
cores), the 1080p clips decode 120 frames in 3–4 s and the 4K clips in 10–13 s,
including process start.

## Source and licence record

| Item | Source | Version / checksum | Licence |
|---|---|---|---|
| av1-xbox-one (decoder + D3D12 layer + HLSL) | https://aomedia.googlesource.com/av1-xbox-one | commit `b5c61563b48625c261a8d627cfa928896fd10b13` (2021-09-01). `fetch.sh` verifies the commit and the sha256 of LICENSE.txt `1ce09d2ab0fc31c1c2e8ba319e69c107e55a577ef58f238f002343d36acfb363`, libav1/LICENSE `4764a286d8b2faeaf42f4418e7d7a28d58fc8fd4d00a3d0a7f44b0a4099de7f2` and libav1/PATENTS `f094e0f3b851a25fd80f177c07065214007adf128538c1178c257233b582844f` | BSD-2-Clause + Alliance for Open Media Patent License 1.0 |
| Vulkan-Headers | https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.4.363.tar.gz | 3416157 bytes, sha256 `cbaf687d3c59b9666fe080e7f8396b6b4f4d344a768ee6b337c59852f4526b68` | Apache-2.0 / MIT |
| Big Buck Bunny test clips | © Blender Foundation, encoded with SVT-AV1 by this lane | | CC BY 3.0 |

Debian trixie packages, fetched with `apt-get download` from deb.debian.org
and extracted with `dpkg-deb -x` into private folders on the M5 guest
(nothing installed). They are used only for testing on the M5:

| Package | Bytes | sha256 | Licence | Use |
|---|---|---|---|---|
| mesa-vulkan-drivers_25.0.7-2+deb13u1_arm64.deb | 11373712 | b73e1b64f26d55c981339533f3eb64397fda4a8e86dd5593ed15e1c48711141d | MIT | lavapipe |
| libvulkan1_1.4.309.0-1_arm64.deb | 126808 | f5f576d8b9e5703702a9f3254c8c5d130bef17da9db4aecd46ba86cec7a08930 | Apache-2.0 | loader |
| libllvm19_1:19.1.7-3+b1_arm64.deb | 23285344 | 8a48e1a49f7fcc3be74e697767d72902f4b03041401d1529bcfad1849df39148 | Apache-2.0 with LLVM exception | lavapipe JIT |
| libz3-4_4.13.3-1_arm64.deb | 7506868 | 29a7b924a5a38c9ac4e2a64aa11586a9c54f26b579b18e4f75adf8f7c1106e45 | MIT | LLVM dependency |
| libicu76_76.1-4_arm64.deb | 9523672 | 62eb15577c881b7d02aa861e3eb860902335630cc8174daf525b48c2fa39298f | Unicode / ICU | LLVM dependency |
| libdrm2_2.4.124-2, libdrm-amdgpu1_2.4.124-2 | 38304, 21828 | b535506630bb6a9a616bc07caf3b29915f980d8c3437852fb96ea64fb1a8a3f8, e36c72774cc215818b48ee2174c7ad1d9a2bf89a09cdee7a7a128d288d8eef43 | MIT | Mesa dependency |
| libx11-xcb1_2:1.8.12-1 | 247336 | 1eafaa4295e129d6a81e742ab8da43194daa6b916199923c8cef8ad358985894 | MIT/X11 | Mesa dependency (unused headless) |
| libxcb-dri3-0_1.17.0-2+b1 | 107068 | 247bf758dd78d6c285fdd47942ddacf4a3189fd50de4f0891c9bd9aea12da3a1 | MIT/X11 | same |
| libxcb-present0_1.17.0-2+b1 | 105784 | 73521d715554a2230901d1d480465d6358b3083a5ce8801639595ffde6f31441 | MIT/X11 | same |
| libxcb-randr0_1.17.0-2+b1 | 116736 | dbeb78d1d032959fe65548758ab12bfc6bb5919ec2984c3d871496b52aef929a | MIT/X11 | same |
| libxcb-shm0_1.17.0-2+b1 | 105480 | e9e871dc5d2f9265eb5d3028f0d0545cb6f8b748a68997b4c43f5a9416c7ead7 | MIT/X11 | same |
| libxcb-sync1_1.17.0-2+b1 | 108792 | eb428ac77daac9e5eea8a4e9ba48d1d78cc8ca400e415c8e4628cc729c6f4749 | MIT/X11 | same |
| libxcb-xfixes0_1.17.0-2+b1 | 109644 | 19cdb8502827bc010993e69eaba09c670024976f7edd35b2b504bd646b141b0a | MIT/X11 | same |
| libxshmfence1_1.3.3-1 | 11104 | 34b494c83cebcf138d1f87c2cbdd5ee8efe9da2befbd69c2a025b0e214c64d2d | MIT/X11 | same |
| dav1d_1.5.1-1, libdav1d7_1.5.1-1 | 33548, 252128 | 5eaf87b98fc9adcc207082d86b784bd6bc35d46ed36301673a02f2da3fe00ca0, bcb430fa4c5f05bc3fa4dd9f18b7b0498ec9701c23e83bf57a29996216c3a245 | BSD-2-Clause | references on the M5 |
| aom-tools_3.12.1-1+deb13u1, libaom3_3.12.1-1+deb13u1 | 113532, 1670644 | 58eff57400172ded1575c26d35dc96f54590e47d4718d3728134e52617d22b9b, 552e2bd21772a39713a0c63e814039f558b355d048f0d0bfc4009658253cc1e9 | BSD-2-Clause + AOM patent licence | test clip encoder |
| libyuv0_0.0.1904.20250204-1, libwebm1_1.0.0.31-1+b2 | 136900, 177216 | 46d8d7bf6e333b460aaeac9cec0a410ed8f1988a47cb481c191ddc689c02215a, 949900fb4cab53b68720c32c914935b1ecdc81ee02f93faaf8b6614139523517 | BSD-3-Clause | aomenc dependencies |

The upstream tree is not vendored. `fetch.sh` clones it at the pinned commit,
checks the licence hashes, copies `libav1/` and applies `patches/series`.

## What was changed, and why

New code is C++17 (owner rule R-0663). Vendored libaom C files keep their
changes minimal:

- **0001-posix-build.patch** (3 C/config files): `HAVE_PTHREAD_H`/`HAVE_UNISTD_H`;
  a forward-slash include in `decodeframe.c`; an unused `<xmmintrin.h>`
  include removed from `daalaboolreader.h`.
- **0002-vulkan-host-layer.patch**: the `dx/` host layer (about 5.3k lines of
  C++) moves from D3D12 to the `av1vk` backend. Root signatures, PSOs, root
  views and constants, UAV barriers, `CopyBufferRegion`, and fences/events
  map to descriptor-set layouts, compute pipelines, per-dispatch descriptor
  sets, an inline-constant ring, compute→compute barriers, `vkCmdCopyBuffer`
  and fences. Also included:
  - per-stage timestamp markers and decoder statistics (`av1gpu_stats.h`);
  - fixes for two upstream bugs:
    - CDEF→superres read a stale source size from `back_buffer1`, which broke
      every superres frame with CDEF;
    - `THREAD_RETURN` cast;
  - debug switches: `AV1GPU_SKIP=lf,cdef,lr,fg` turns stages off for
    comparisons with dav1d `--inloopfilters`/`--filmgrain 0`;
    `AV1GPU_DUMP=dir` writes residual buffers.
- **0003-shaders-glslang.patch**: the HLSL compiles with glslang for Vulkan
  (`--hlsl-iomap`, register shifts matching each root signature, see
  `scripts/build-shaders.sh` and `shaders/shader_map.txt`), with these changes:
  1. **No wave64 lockstep.** Upstream assumes a 64-thread group runs as one
     lockstep GCN wave. It exchanges data through groupshared memory without
     execution barriers, returns early before barriers, puts barriers in
     divergent control flow, and runs wavefront loops whose row spacing is
     kept only by lockstep. V3D (and lavapipe) give no such guarantee. Every
     `GroupMemoryBarrier()` became `GroupMemoryBarrierWithGroupSync()`.
     Threads past the work count stay alive with `wi_active` guards, and
     block lookups use a clamped index. The divergent barriers were
     restructured:
     - 2×2 dual-write exchange in four inter shaders;
     - warp compound split around its barrier;
     - CFL reduction with fixed steps;
     - filter-intra, deblocking (horizontal) and film-grain AR wavefronts
       rewritten as uniform loops, with a barrier per step;
     - loop-restoration barriers added between its groupshared phases;
     - intra_filter residual add after a barrier (8-bit: by one row, since
       every row repeated it).
  2. **Layout.** glslang uses std430 rules for StructuredBuffer elements:
     `WarpedMotionParams` in `MB_MODE_INFO` is stored packed, so the element
     stays 224 bytes (checked by `av1gpu_layout_check` and
     `check_spirv_bindings.py`). `cb_wm_params` is flattened.
  3. **10-bit horizontal deblocking** used the 8-bit limits (the vertical
     shader scales them by 4): fixed.
  4. `unsigned int` → `uint` in four shaders.

## Building and running

On the M5 (the script rsyncs to the guest, runs fetch.sh, verifies the
Vulkan-Headers checksum, then runs cmake and ninja with -j4):

    scripts/build-m5.sh          # prints "VERDICT build ok"

Shaders compile on the Pi (glslangValidator 16.2, spirv-val), with
`scripts/build-shaders.sh <hlsl dir> <spv dir>`.

Decoding:

    av1gpu --spv spv [--md5] [-o out.yuv] [--frames N] [--threads 4] [--timing] clip.ivf
    av1gpu --md5-yuv W H BITS file|-     # per-frame MD5 of raw YUV (dav1d references)

Debugging: `--sync-each` (one submit per dispatch, names logged),
`--barrier-all`, `AV1VK_DUMP_DIR`/`AV1VK_DUMP_MATCH`/`AV1VK_DUMP_LAST`
(buffer dumps after each dispatch).

Lavapipe checks on the M5:

- `scripts/m5-frames.sh clip` compares one clip;
- `scripts/m5-filter-bisect.sh clip W H BITS` compares per filter set;
- `scripts/m5-make-clips.sh` makes the libaom test clips.

### Running on the Pi

Every GPU run goes through `scripts/pi-locked-show.sh`. It:

- takes the shared lock with the fan at maximum;
- logs the GPU-reset count before and after, inside the lock (`resets.log`);
- writes a STOP file if the reset count rises;
- shows the run in a Konsole window on the KDE session (R-0684) when
  plasmashell is up.

`--play CLIP` plays the decoded video on screen with ffplay, capped at 120 s.

    cd ~/claude-vkvideo/av1gpu
    scripts/pi-locked-show.sh 840 scripts/pi-bringup.sh runs/bringup1      # IDCT test, 1 frame, small clips
    scripts/pi-locked-show.sh 840 scripts/pi-check.sh runs/bbb1 --play av1-1080 ~/claude-vkvideo/bbb/av1{,hi,m10}-1080.ivf
    scripts/pi-locked-show.sh 840 scripts/pi-check.sh runs/bbb2 ~/claude-vkvideo/bbb/av1{,hi,m10}-2160.ivf

## Open problems

1. **No V3D results yet.** None of the following has been run on the Pi:
   - first runs of the shaders on V3D;
   - bit-exactness on V3D;
   - fps at 1080p and 4K;
   - per-stage GPU ms.

   The next step is the three locked runs above. The first run is small and
   stops at the first failure.
2. **4K on lavapipe needs a test-only override** (`AV1VK_IGNORE_STORAGE_LIMIT=1`).
   The pool exceeds lavapipe's reported storage range. V3D's 1 GiB limit is enough.
3. **Performance risks on V3D**, to measure first:
   - groupshared memory goes through the TMU;
   - the lockstep fixes add barriers. Film-grain template generation runs
     about 650 barrier steps per frame with grain; deblocking runs 16
     uniform steps per dispatch.

   Possible fixes: per-dispatch descriptor sets → `VK_KHR_push_descriptor`;
   a parallel AR filter; fewer, larger submits.
4. **Robustness:**
   - every buffer must fit `maxStorageBufferRange`, since descriptors bind
     whole buffers; a driver-internal version should bind sub-ranges;
   - the pipeline cache handle still uses upstream's thread pool for
     pipeline creation.
5. Four upstream shaders are never used by the host code and are not built:
   `inter_scale_compound_2x2(_hbd)` and `inter_warp_compound(_hbd)`.
