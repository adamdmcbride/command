# Pi 5 hw lane: experiment log

All GPU runs are on `pi5-command` (Command OS r26, V3D 7.1.10.2), under
`flock ~/claude-gpu.lock command-fan-max`, through `scripts/pi-list.sh`.
- `gpu_resets` counts the kernel's "Resetting GPU for hang" lines that fall inside this
  run's own lock window.
- Other lanes' jobs hang the GPU too, so resets outside a run's window are not counted.

## Kits

| Kit | Source | M5 build |
|---|---|---|
| kit-t2 | clean `5040b58efe` + MR !46863 (37 commits) + the v3dv files of MR !43506 (3-way merged; one conflict in `v3dv_pipeline.c`, resolved by keeping both sides) | t2: GL `ES 3.1`, `GL_EXT_tessellation_shader` exposed |
| kit-h3 | Pi5-next + both MRs + the hybrid route (`hw/patches`) | h3: built, but **screen creation failed** under the shim (MR TCS/TES shader caps made `v3d_init_patch_caps` refuse). Not run. Fixed in h5 |

## 2026-12-19

- **E1, kit-t2, 12 dEQP-GLES31 tessellation cases** (`lists/smoke.txt`): 11 pass, 1 fail,
  10 s, 0 resets.
  - This is the first hardware-tessellated draw on the Pi 5 GPU in this stack.
  - The failure is `shader_input_output.barrier`, which also fails under the emulation
    (kit-f9).
  - Five cases that fail under the emulation pass on the hardware:
    `misc_draw.fill_overlap_quads_*` (3) and
    `invariance.inner_triangle_set.{triangles,quads}_fractional_odd_spacing` (2).
- **E2, kit-t2, full dEQP list**: the first attempt didn't start. dEQP refused the case
  list because the mustpass list holds a `point_size.*` wildcard line. That line is
  dropped: the list is 437 cases.
- **E3, kit-t2 (pure MRs), 437 dEQP tess cases**: 368 pass, 51 fail, 18 not supported (`precise` needs
  gpu_shader5, and the es32 negatives need ES 3.2 on this kit). **38 s**, 0 resets.
  - Failures:
    - `user_defined_io.per_vertex{,_block}` (36)
    - `common_edge` non-precise (6, cracks)
    - `tessellation_geometry_interaction.feedback` (6, TES to GS points/lines)
    - `patch_vertices_5_in_10_out` and `_10_in_5_out`
    - `barrier`
  - `user_defined_io` draws 10-vertex patches into a 5-vertex TCS. So the per-vertex failures and the two
    `patch_vertices_*` failures share one cause: the input patch size differs from the output patch size.
    `probes/tessio.cpp` maps that path.
- **E4, kit-f9 (emulation, standards lane), same 437**: 417 pass, 15 fail, **752 s**, 0 resets.
  - The failures are 14 cases that pass on the hardware (fill_overlap_quads ×3, inner_triangle_set fractional_odd
    ×2, GS limits ×6, GS scatter ×3) and `barrier`, which fails on both.
  - The hardware is about 20x faster. Taking the union, only `barrier` fails both ways.
- **E5, kit-h5, TMU sampler probes** (`lists/tex-wrap.cmds`, `probes/texprobe.cpp`; 38 lines, 0 resets).
  - Setup: a 2x2 RGBA8 texture (red, green, blue, white) sampled over u, v = −1.5..2.5 into a 16x16 RGBA32F
    target. Each image is hashed and compared with the GL reference for each wrap mode.
  - **Wrap codes 0–4** reproduce GL REPEAT, CLAMP_TO_EDGE, MIRRORED_REPEAT, CLAMP_TO_BORDER and
    MIRROR_CLAMP_TO_EDGE bit for bit (hashes 0a819d/fd21a2, 88720b/1167b5, 5de64d/b361fc, border, d3c97d/a8ab8c).
  - **Wrap codes 5, 6 and 7 are identical to REPEAT** (same hashes, nearest and linear). So no hidden mode exists
    for GL_CLAMP or MIRROR_CLAMP_TO_BORDER, and audit #17 is **LACKS**: the gl46 coordinate rewrite stays.
  - **Sampler bit 57 "Wrap I Border"**: no change with wrap 1, 3 or 4, for texelFetch out of range or for nearest
    sampling of RGBA8. Its use is still unknown. A test on integer textures and on texelFetch with border is
    still open.
  - **Sampler bit 63**: the image is identical with the bit set (c3ba45). So there is no hidden min/max
    reduction, and #19 is **LACKS**.
  - **R32F + LINEAR** (desktop GL 4.0, so no ES filterability rule applies): samples come back as texel values
    only (0 or 3), never blended. R16F + LINEAR blends (0.38, 1.9). So the TMU filters 16-bit floats and returns
    32-bit floats unfiltered, and #18 is **LACKS**: the shader footprint filter stays.
- **E6, TFU SAND128 to raster** (`probes/tfuprobe.cpp`, raw `DRM_IOCTL_V3D_SUBMIT_TFU`; no Mesa; 0 resets).
  - Upstream asserts `dst tiling != RASTER` for SAND input and never tries it. On the Pi 5 the TFU writes a
    raster destination (IOC format 0, stride in pixels) from SAND128, **bit-exact** for:
    - 8-bit luma (R8) and chroma (RG8), i.e. NV12;
    - 10-bit P030 into R10X6/RG10X6 (value << 6). That is **exactly the P010 layout**.
  - Checked: every sample at 3840x2160 and at 1920x1080.
  - Timings, 20 iterations each. "TFU only" is the job until its syncobj signals. "TFU + copy" adds a memcpy out of
    the write-combined BO into malloc'd memory.

    | frame | CPU detile (what va/sand128 does) | TFU + copy | TFU only |
    |---|---|---|---|
    | 4K NV12 | 19.3 ms | 17.3 ms | **6.1 ms** |
    | 4K P030 to P010 | 45.0 ms | 29.9 ms | **8.3 ms** |
    | 1080p NV12 | 4.5 ms | 4.3 ms | 1.3 ms |
    | 1080p P030 to P010 | 11.4 ms | 8.0 ms | 2.2 ms |

  - With the VAImage buffer itself as the TFU destination (a v3d BO the application maps), the copy goes away:
    4K 10-bit GetImage drops from 45 ms to 8.3 ms (5.4x), with no CPU cost apart from the ioctl.
- **E7, kit-h5, undocumented Texture Type codes** (`lists/tex-codes.cmds`; 82 lines, 0 resets).
  - Setup: random 8-byte (DXT1-sized) and 16-byte (DXT5-sized) blocks in an 8x8 texture, with
    `V3D_PROBE_TEXTYPE` forcing codes 41–47, 51–63 and 78–95. The texels are read back by texelFetch.
  - References: the RGTC1, SRGTC1 and RGTC2 references decode on this ES kit. BPTC is not exposed in ES here
    (GL_INVALID_ENUM), so there is no BC6H/BC7 reference yet.
  - **Codes 51–63 and 80–95**: one constant (0,0,0,1) for every texel, whatever the block data. **Codes 78–79**:
    constant (1,0,1,1). Constant output from random data means no decoder sits behind these codes. In particular,
    **no BC4–BC7 decoder follows BC3 (50)**.
  - Codes 43, 44 and 46: constant. **Codes 41, 42 and 45 vary with the data** (8 to 33 distinct texels). Their
    output does not match the RGTC1 or RGTC2 decode (red-only and red-green). They look like plain or packed
    formats, not BC4/BC5. Comparing 42 and 45 with a CPU BC7/BC6H decode of the same 16-byte blocks is still open
    (low odds).
  - So audit #10 is **LACKS** for BC4/BC5 (proven) and for BC6H/BC7 at codes 51–63. The vk14 and gl46 compute
    decode stays.
- **Builds h7 to h10** (M5, shim only, no GPU):
  - h7a: `hw_ready.cpp` failed to compile. `v3d_context.h` is not C++-clean: `v3d_bufmgr.h` has a field named
    `private`, `v3d_cl.h` relies on implicit `void *` conversions, and `extern "C"` around the util headers breaks
    their templates. `v3d_hw_tess_ready` therefore stays C, in `v3d_program.c`; it takes the FBO job first (the h6
    segfault).
  - h8: that fix (VERDICT rc=0). h9 adds the knob `V3D_TCS_IID=eidx`, and h10 adds `V3D_TCS_STAGE=1`, which runs
    the 4.2 TCS output staging on 7.1.
- **E8, kit-h10, hybrid route on the Pi**, chains A and B, one lock each (the coordinator's 2-job rule):
  - GLES31 tessellation (437 cases): **378 pass / 59 fail in 20 s**. `V3D_HW_TESS_STATS`: 15133 hardware draws,
    0 fallbacks.
    - Failures: user_defined_io per_vertex 36, common_edge 12 (6 on kit-t2), geometry feedback 6,
      geometry point_size 2 (new against kit-t2), barrier 1, patch_vertices 5-in-10-out and 10-in-5-out 2.
  - smoke: 11/12 (barrier), the same as kit-t2. KHR es-tess: 98 pass / 161 fail.
  - Vulkan tessellation parts 1–3: 84 pass / 10 fail, 0/0 with 267 NS (multiViewport), and 105 pass / 18 fail.
    0 resets. The Vulkan failures are the same classes as GL:
    - user_defined_io per_vertex 18;
    - cross_invocation_per_vertex 6;
    - barrier and tess_factor_barrier_bug;
    - patch_vertices 5/10 and 10/5.
  - Every GL run on kit-h10 has **one GPU hang (2 reset lines) about 2 s after it starts**, even t2-fail runs
    whose cases all fail. Kernel: `V3D_ERR_STAT: 0x00001000`. The kit-t2 GL runs had 0. Chain C isolates the
    trigger: info-only, one plain draw, one tessellation case, and the same on kit-t2.
  - The tessio probe did not compile: GLSL ES needs `gl_out[gl_InvocationID]` literally, not through a local.
    Fixed.
  - V3D_TESS_VPM `1:1:1:1:1:8` and `V3D_DEBUG=sync` do not change the t2-fail list (51/51 fail): the failures
    are not VPM-pressure or overlap bugs.
- **E9, GPU hangs from 21:41 to 22:40 (Pi local time), mapped to runs** (the perf lane's question). Sources: the
  kernel log (`journalctl -k -o short-precise`) and each run's `run.log` and verdict times. A hang is one pair of
  "Resetting GPU for hang" lines 1.0 s apart, always `V3D_ERR_STAT 0x1000`.

  | run (kit) | V3D_TESS_VPM (a:b:c:d:e:div) | run window | hang at | when in the run |
  |---|---|---|---|---|
  | vpm1/mr22 (h6) | 2:2:1:2:2:4 (the MR's values) | 21:40:40–21:41:32 | 21:41:06 | +26 s, then segfault |
  | vpm1/orig (h6) | 1:1:16:8:8:4 (original) | 21:41:32–21:42:28 | 21:42:02 | +30 s, then segfault |
  | vpm1/p1 (h6) | 1:1:1:8:8:4 | 21:42:28–21:43:20 | 21:42:54 | +26 s, then segfault |
  | h6-deqp (h6) | default | 21:43:20–21:44:20 | 21:44:17 | +57 s, killed at the segfault |
  | h10a smoke / deqp / estess | default | 22:38:14 / :23 / :43 | 22:38:16 / :25 / :45 | +2 s each |
  | h10b f-def / f-min8 / f-sync | default / 1:1:1:1:1:8 / V3D_DEBUG=sync | 22:40:30 / :42 / :54 | 22:40:32 / :44 / :56 | +2 s each |

  - The 22:42:52 reset falls after both of my chains had ended (22:41:06), so it is not mine.
  - **Conclusion:** there was exactly one hang per run, whatever the VPM values: the MR's "2", the original
    defaults, the fully minimal 1:1:1:1:1 with a VPM divisor of 8, and serialised jobs. **None of these hangs is
    evidence about the VPM value.**
    - On kit-h6, the hang came with the h6 segfault (v3d->job NULL), so a half-built job reached the kernel.
    - On kit-h10, the hang comes 2 s into every GL run, before or at the first case. Vulkan runs on the same kit
      have none, and kit-t2 has none.
  - The "magic 2" question is still open. The original-defaults smoke runs (s-orig, s-p1, s-p1t1, s-all1,
    s-origsync) are to be re-run once the start-up hang is fixed. They have not yet run on a sound kit.
- **E10, kit-h10: fixed tessio and edgeprobe, plus per-case timing** (chains C and D).
  - The probes first failed with `GL_INVALID_FRAMEBUFFER_OPERATION`: a surfaceless ES context has no default
    framebuffer, even with rasterizer discard. They now bind a 4x4 RGBA8 FBO.
  - **tessio, hardware route:** all 72 N×M combinations fail (N, M in {1,3,5,10,16,32}, with and without 4
    extra vec4 outputs). **Emulation** (`V3D_HW_TESS=false`): 10/5, 5/10 and 3/3 all pass.
    - Pattern: the TES reads v[k] = (p·N+k, 0, 0, 0). That is the **vertex shader's** output for vertex k (in_x
      in row 0, nothing in rows 1–3), not the TCS output (k, p, p·N+k, p·N+N-1).
    - **The TES `LDVPMG_IN` reads the TCS's input segment (VS outputs), not the TCS output segment.**
  - The NIR dump under the M5 no-device shim (`scripts/shimrun.sh`, V3D_DEBUG=nir) shows that the row layout
    is right: the TCS stores v.xyzw to rows 0–3, and the TES_BIN reads POS rows 0–3 with `load_per_vertex_input`.
    The fault is the read instruction or segment, not the slot map.
  - This explains the CTS pattern. A pass-through TCS (in == out, outputs = inputs) passes by accident. Any TCS
    that changes data, changes the patch size or reads across invocations fails: user_defined_io, patch_vertices,
    cross_invocation, feedback.
  - The MR says 4.2 needs `LDVPMG_OUT` in the TES and "7.1 keeps the IN form". The Pi says otherwise. Knob
    `V3D_TES_LDOUT=1` (build h11/h12) tests `LDVPMG_OUT` on 7.1 (chain E).
  - **edgeprobe** (two patches sharing an edge, 30 level/spacing sets):
    - The shared-edge tess coordinates are identical in all 30 sets. u+v+w == 1 exactly.
    - The two "DIFFER" cases (odd spacing, L=4, inner 1) differ only by duplicated corner points in the
      degenerate inner-level-1 patch.
    - Coordinates are 16-bit fixed point (0.266662598 = 17476/65536).
    - So common_edge cracks do not come from the tessellator. The likely cause is the same TES read: positions
      come from the VS segment.
  - **Hang attribution:** dEQP output is now timestamped (`run-list.sh`, `stdbuf -oL`, uptime per "Test case"
    line). The one hang per GL run is **`shader_input_output.barrier`**: it starts at 25918.08, the reset comes at
    25919.05, and the next case starts at 25920.26.
    - That case has 32 output vertices, more than 16 lanes, so `emit_tcs_barrier` emits a TSY barrier with a
      quorum of 2. The runs without that case (i-info, i-tess, chain C's iso runs) have 0 resets.
    - So the earlier "+2 s" hangs were the barrier case early in each list. **Not VPM-related** (E9).
- **E11, kit-h12 and kit-h14, the LDVPMG_OUT fix on the Pi** (chains E and F).
  - **tessio with `V3D_TES_LDOUT=1`: 72/72 shapes pass**, including M=32, so 32 TCS invocations do run per
    patch. h13+ makes this the default.
  - h12, GLES31 without barrier (436 cases): 434/2 in 24 s. The 2 failures are the point_size cases, where the
    TES is the last stage.
    - Cause: the draw called `v3d_update_compiled_shaders(info->mode)`, so with PATCHES `raster_prim` was not
      POINTS and the shader record's "point size in shaded vertex data" flag stayed off.
    - h14 compiles the variants for the effective primitive.
  - **kit-h14, all hardware, 0 fallbacks:**
    - **GLES31 tessellation without barrier: 436/436 pass, 18 s, 0 resets.**
    - **Vulkan tessellation parts 0–3: 275 + 94 + 0 + 123 = 492 pass, 0 fail.** 622 are NotSupported, 534 of
      them for multiViewport. This now includes the Vulkan barrier and cross_invocation cases.
    - **KHR es-tess (259 cases): 254/5**, with 2 resets from the dEQP barrier case that is in this list. Failures:
      - dEQP barrier;
      - KHR `gl_InvocationID_PatchVerticesIn_PrimitiveID` (GLES31 and GLES32): the indexed draw with primitive
        restart inside a patch stream gives a wrong invocation id at result 64;
      - KHR `tc_barriers.barrier_guarded_read_write_calls` (GLES31 and GLES32). 16 vertices, so 1 thread and no
        TSY. A per-patch output written by invocation 4 under a condition reads back 0; invocation 0's write is
        kept. That looks like STVPMP taking its value from lane 0. patchprobe tests this (chain H).
  - **Barrier knobs, on the single dEQP barrier case (32 vertices):**
    - `none`: fail, no hang. `cs` (BARRIERID to SYNCB, the compute form): fail, no hang.
    - `q1` (TSY with quorum 1): hang. Default TSY with quorum 2: hang.
    - Emulation fails this case too (as did kit-f9). barprobe separates ordering from patch-output semantics
      (chain H).
- **E12, kit-h15: timing, point size, patch outputs, barrier, restart, YCbCr** (chains H and I).
  - **Timing** (same kit and the same 436-case GLES31 tessellation list, barrier left out; only `V3D_HW_TESS=false`
    differs):
    - hardware: 436 pass in 21 s;
    - emulation: 399 pass, 31 fail in 720 s; 6 cases gave no result.
  - **psizprobe** (point_mode TES, gl_PointSize 4): hardware lights 16 of 16 pixels; emulation lights 0.
  - **patchprobe** (per-patch output, STVPMP): written by one invocation K, it reads back 100+K for K = 0, 5, 15 (and
    20 with M=32), so the hardware takes the writing lane's value.
    - Written by every invocation without a barrier, it reads back 0. GLSL leaves that undefined.
    - A write after a barrier, read back by all: correct with M=16. With M=32 and the `cs` barrier, invocation 0
      still reads the old value (-1).
  - **barprobe** (CTS barrier case reduced: a[id]=id; barrier; one invocation sets the patch output; barrier; read a
    neighbour):
    - M = 8, 16, 17: pass with `none` and with `cs`.
    - M = 32: `none` passes this time (racy; the CTS case fails), `cs` fails 6 of 12 vertices. Thread 2 reads the
      patch output before thread 1 has written it, so BARRIERID to SYNCB does not order the threads.
    - E11 showed TSY to SYNCB hangs with quorum 2 and with quorum 1.
    - Emulation writes nothing for barprobe and patchprobe (written=0).
  - **restartprobe** (GL_PATCHES, 8-bit indices 0..7, FF, 8..15, FF, 16..23, restart on):
    - hardware draws 5 patches, emulation 6, without restart 6 (shifted).
    - The hardware splits at FF correctly. The missing last patch came from the driver: it trimmed the count, which
      includes the restart indices, to a multiple of 4.
    - Fixed in h16: no trim when primitive restart is on. This is the KHR `gl_InvocationID_PatchVerticesIn_PrimitiveID`
      failure.
  - **YCbCr, types on the chroma view and ramp data:**
    - Type 39 is 0 everywhere.
    - Type 40 returns R and B from the base pointer only. B is never a Cr-plane value, so the Cb/Cr pointers are
      ignored. Per 4 luma texels it returns byte 8b and byte 8b+4: no R8/RG8 UIF 4:2:0 model fits.
    - Verdict: one lookup returning Y+Cb+Cr is **LACKS**, accepted by the coordinator.
    - The 7.1 texture state has no tiling or stride field, so raster and SAND128 planes cannot be described to the
      TMU; SAND exists only as a TFU input.
- **E13, the packed TCS (builds h17, h18).**
  - h17: with more than 16 vertices, a TCS barrier now emits no TSY by default and warns once (the Vulkan stopgap).
    `V3D_TCS_BAR=tsy|q1|cs|u|u1` keep the experiments; `u` and `u1` write the TSY op to SYNCU instead of SYNCB, not
    yet run.
  - h18: a TCS with barrier() and 17..32 output vertices runs in one QPU thread. Pass: `v3d_tcs_pack.cpp`, C++.
    - The hardware is told 16 invocations.
    - The body is cut at its top-level barriers. Each phase runs copy 0 (invocation i), then copy 1 (invocation
      i+16, guarded by i+16 < M), then the barrier.
    - Output vertex v is stored at hardware vertex v&15, row 2*row + (v>>4), for the TCS stores and read-back and
      for the TES reads (`v3d_tes_key::tcs_packed`).
    - GL no longer sends these shaders to the compute route; v3dv uses the same path.
- **E14, the h19–h21 fixes and chain L (kit-h21 = port b141453, 2026-12-19 03:12).**
  - h20: `qpu_schedule.c` orders `LDVPMV_OUT`/`LDVPMD_OUT`/`LDVPMG_OUT` against VPM stores, as it already did for
    the `_IN` forms (barprobe M=32 failed at k=31 on h19: the read was scheduled after the next `STVPMV`).
    `nir_schedule.c`: in a TCS, `store_output` depends on barriers too (minimal upstream C edit).
  - h21: `v3d_nir_split_dynamic_patch_stores` (C++, `v3d_tcs_pack.cpp`): a per-patch store with a non-constant
    index becomes one guarded store per element. Before, the index was dropped and every invocation wrote element 0
    (KHR `barrier_guarded_read_write_calls`).
  - Chain L, all on the Pi GPU, 0 GPU resets:
    - barprobe M=17, 24, 31, 32 (4 patches) and M=32 with 64 patches: PASS.
    - guardprobe on hardware: r0=8 r4=32 r8=56 r12=80 r1=0 r5=0, all correct. Emulation (`V3D_HW_TESS=false`) writes
      nothing (written=0).
    - tessio 10/32 and 32/32+4 PASS; patchprobe 32/20 correct; restartprobe 36/36; psiz 16/16.
    - dEQP-GLES31 tessellation 437/437 pass in 19 s, barrier included.
    - KHR-GLES32 tessellation 259/259 pass in 97 s.
    - dEQP-VK tessellation parts 0–3: 492 pass, 0 fail, the rest NotSupported.
- **E14b, chain M: the clean handover patch (kit-h22 = `hw-tess.patch`, 2026-12-19 03:27).** It is h21 without
  the probe hooks (`V3D_HW_PROBE*`) and the `V3D_TCS_IID/STAGE/BAR` knobs. All results on the Pi GPU, 0 GPU resets:
  - Every chain L probe gives the same result (guardprobe, barprobe up to M=32 × 64 patches, tessio, patchprobe,
    restartprobe, psiz).
  - dEQP-GLES31 tessellation 437/437 in 20 s. KHR-GLES32 tessellation 259/259 in 95 s.
  - dEQP-VK tessellation parts 0–3: 492 pass, 0 fail.
  - Timing on the same 437 cases with the same kit: hardware 437 pass in 20 s; emulation (`V3D_HW_TESS=false`)
    399 pass, 32 fail in 712 s.
- **E15, scanout layouts: can V3D render something the BCM2712 HVS scans out without a linear store?**
  - Kernel source (raspberrypi/linux rpi-6.12.y `vc4_plane.c` 3075bc07…, `vc4_regs.h` 992e746d…; torvalds master
    `vc4_plane.c` f7648e2c…, `vc4_regs.h` 550f2517…):
    - HVS6 (BCM2712; the Pi reports `brcm,bcm2712-d0`, so VC4_GEN_6_D) has `SCALER6_CTL0_ADDR_MODE` (bits 22:20):
      LINEAR=0, 128B=1, 256B=2, MAP8=3, **UIF=4**. There is no T-format mode and no 64B mode. HVS4/5 had
      `SCALER_CTL0_TILING` LINEAR, 64B, 128B, 256B_OR_T.
    - `vc6_plane_mode_set` accepts only LINEAR, SAND128 and SAND256, and the SAND modes only for NV12/NV21/P030.
      Neither tree uses MAP8 or UIF.
    - The plane still advertises `VC4_T_TILED` for 8 RGB formats (`modetest -p` on the Pi, read only), but
      `vc6_plane_mode_set` returns -EINVAL for it. On the Pi 5 T-format is advertised and cannot be used.
  - Byte probe `tileprobe` (kit-h21, surfaceless render node, display untouched, 0 GPU resets). It renders x/y into
    RGBA8, exports the texture as a dma-buf and maps the raw bytes. At 64×64, 256×64, 1280×720, 1920×1080 and
    3840×2160 the export is `DRM_FORMAT_MOD_BROADCOM_UIF` (0x0700000000000006), and every pixel sits exactly where
    the UIF model puts it: no XOR, column height = the image height in 8-row UIF blocks.
    - Against SAND128 used for RGB it matches 1/16 of the pixels: a UIF column is also 32 px (128 B) wide, but it
      stores 8×8 blocks of 4×4 utiles, not rows. No 32-px row segment is contiguous.
    - Against SAND256 it matches 0.01%, and against VC4 T-format 64–128 pixels.
    - LT and UBLINEAR are only chosen for images at most 2 UIF blocks (16 px) wide, so they cannot be screen layouts.
    - VC4 T-format: 4 KiB tiles in boustrophedon order with 1 KiB subtiles. No V3D TLB store or TFU output layout
      writes it, and HVS6 cannot read it anyway.
  - Verdict:
    - Neither the SAND column modes nor T-format can be written by V3D byte for byte.
    - The one zero-copy path is HVS6 `ADDR_MODE_UIF`, which matches V3D's own render layout by name. The HVS6
      pitch/column-height encoding for UIF and its XOR handling are undocumented.
    - Proving it needs a kernel change: accept `DRM_FORMAT_MOD_BROADCOM_UIF` in `vc6_plane_mode_set`, advertise it
      for RGB on gen 6, and stop advertising T_TILED there. It also needs a scanout test, which belongs to the Pi
      session and the owner. Not done.
- **E16, chain N (kit-h22, 0 GPU resets, display untouched).**
  - `uifscan --dry`, the scanout path short of a modeset:
    - The Pi is at 1920×1080. A vc4 dumb buffer (CMA, 1080 lines) imported into V3D as UIF and rendered:
      1 of 59,520 sampled pixels differs from the UIF model, a diagonal pixel on a grid line.
    - AddFB2 with `DRM_FORMAT_MOD_BROADCOM_UIF` returns -EINVAL on the r26 kernel, as expected.
    - So V3D renders UIF straight into scanout (CMA) memory. Only the vc4 side is missing.
  - `astcprobe` (native `ASTC_4x4`, RGBA32F target):
    - LDR void-extent (0x4000, 0x8000, 0xC000, 0xFFFF) returns exactly 0.25, 0.5, 0.75, 1.0. The TMU decodes LDR
      void-extent blocks correctly, so the gl46 "read as red" failure (#14) is not the hardware decoder. It sits
      in the path around it (CPU HDR path or return size), and belongs to the gl46 lane.
    - The ldr8 block returns 0.251953 for 0x4080: the TMU returns fp16 of the UNORM16 value. ASTC decode-mode
      RGBA8 (top byte only, 0.25098) is not produced. fp16 cannot recover the top byte exactly near byte boundaries,
      so #15 is **LACKS**.
    - sRGB blocks decode through 8 bits (0.05127 = sRGB→linear of 64/255), as the spec requires.
    - HDR void-extent (fp16 1.5, 4.0, 0.25, 1) returns magenta (1, 0, 1, 1), the ASTC error colour: the decoder
      is LDR-only. #12 is **LACKS**; the vendored CPU decode stays.
  - `perfprobe` (GL_AMD_performance_monitor over the kernel perfmon, 93 counters, 64-triangle batches):
    - `PTB-primitives-binned` counts every assembled triangle (64 in every batch).
    - `PTB-primitives-discarded-outside-viewport` counts the triangles wholly outside (64).
    - `PTB-primitives-discarded-reversed` counts back faces (64) and zero-area slivers (23 of the inside batch).
    - `FEP-valid-primitives-rendered-pixels` counts 41 = 64 − 23.
    - `PTB-primitives-need-clipping` is 0 for triangles straddling the viewport edge: they stay inside the guard
      band.
    - So the clipper's input and discards are hardware counts, per perfmon (per job). GL/VK pipeline statistics
      CLIPPING_INPUT/OUTPUT_PRIMITIVES can come from them (#36). Shader invocation counts have no counter, only
      cycle counts.
- **E17, runs o1 and o2 (kit-h23p, 0 GPU resets in my windows; the resets at uptime 42446 and 49273 s were outside them).**
  - `voteprobe N` checks anyInvocation/allInvocations/allInvocationsEqual in each stage on data where every
    real invocation agrees, so an idle lane that joined a vote would flip a result.
    - Cases: `vs`; `vs-stale-attr` (a 64-vertex draw with attribute 7777 first, so idle VPM lanes hold stale
      non-zero data); `gs` (gl_PrimitiveIDIn); `tcs` (3 of 16 lanes busy per patch); `tes`.
    - Stock (trivial lowering) and `V3D_PROBE_NATIVE_VOTE=1` (native QPU vote flags) both PASS at N = 1, 5, 17
      and 33 in every stage. So the hardware leaves lanes without an invocation out of the vote in every stage,
      and audit #47 is **HAS**. The handover drops the lowering (reference stack final23 `04d1abb`, build hw24).
    - GL_KHR_shader_subgroup reports stages 0x22 (FS, CS) and size 16, so no VS ballot test on this kit.
  - `rastprobe` (stock): 4096/4096 texels match through the tiled shadow copy. This is the reference only; the
    raster-TMU half of #40 (`V3D_PROBE_NO_SHADOW=1`) is still to run.
  - `bvprobe` (stock): every value -99, gl=0x506 (INVALID_FRAMEBUFFER_OPERATION): the surfaceless context had no
    framebuffer. Probe fixed (4x4 RGBA8 FBO), queued in o4. #34 still open.
- **E18, run o4 (kit-h23p, 0 GPU resets in my window 51540–51842 s; the reset at 51367 s was before it).**
  - `storeprobe` (full-screen textured quad, glFinish per frame): the driver's own UIF renderbuffer against a
    LINEAR dma-buf render target.

    | target | UIF renderbuffer | LINEAR | linear costs |
    |---|---|---|---|
    | 1920x1080 | 3.29 ms | 3.95 ms | +0.66 ms (+20%) |
    | 3840x2160 | 7.49 ms | 10.66 ms | +3.17 ms (+42%) |

    A GBM buffer with the BROADCOM_UIF modifier was refused ("Unsupported modifier requested"), so the UIF
    figure is the private renderbuffer. This is the cost a UIF scanout (#51) would save per frame.
  - `bvprobe` (fixed, stock): all six draws give the wanted gl_VertexID/BaseVertex/DrawID, including the
    negative base vertex. This is the CPU-bias reference; the hardware Draw Index half of #34 is slot-2 f6.
  - `astchdrprobe3` with the 3D-capable shader, 48x48 blocks per 2D size (1/16 HDR void-extent, 1/16 LDR
    void-extent, 1/16 error blocks; the rest random valid blocks, about half HDR):
    - 13 of 14 2D sizes bit-exact against astcenc. 6x6 differed in 36 texels of one block: an HDR void-extent
      block whose green is a signalling NaN (0xfd2a). astcenc quiets it (0xff2a); the shader passes it
      through. Both are NaN, so this is payload only; the probe now compares per channel with NaN = NaN.
    - 12x12 hit the 300 s line timeout before printing. The per-size cost is not the compile (0.8–1.3 s) or
      the block generation; the reference decode, readback or compare takes ~20 s a size. To profile.
    - Timing, 2048x2048 (upload of the payload + decode + glFinish) against astcenc on one CPU core:
      4x4 GPU 1068 ms / CPU 221 ms; 6x6 690 / 204 ms; 8x8 326 / 172 ms. **The GPU decoder is 2–5x slower
      than one A76 core** and scales with block count (about 4 µs a block): every invocation redoes the
      block's mode, partition and endpoint decode. A shared-memory per-block decode would cut that.
    - 3D sizes not reached (they come after 12x12). Small 2D/3D runs were in o5, which was withdrawn.
  - o5 (kit-h24: hw24 alias copy, native votes default, msaaprobe modes 0/1, small ASTC runs) and o6
    (blendprobe modes 0, 5–8) were withdrawn from the lock queue unrun when the R-0687 bundle run started.
- **E19, device-free (M5 guest, softpipe; no GPU): one-pass shared-block ASTC decoder.**
  - Tooling: `combine.sh SOFTPIPE=1` adds softpipe to the kit build (run sp1, hw24 patch, rc=0), so shader
    correctness runs without the Pi. softpipe offers ES 3.1 only; `astchdrprobe` with `ASTC_ES31=1` swaps the
    header to `#version 310 es` + `GL_EXT_texture_buffer`. `scripts/m5/spastc.sh` runs it.
  - `probes/astc_decoder_fast.glsl` (`COMMAND_ASTC_FAST`, host defines ASTC_BW/BH/BD): 64 lanes a workgroup,
    whole blocks per group (64/texels blocks, or one block whose lanes loop over its texels). Every lane of a
    block decodes the block mode; the block's weights are split over its lanes into shared memory; lane p
    decodes partition p's endpoints into shared memory; after the barrier each texel only infills (bilinear
    2D / simplex 3D from the shared weights), picks its partition (LUT 2D, hash 3D) and interpolates.
    It also keeps every workgroup at 64 invocations: the old (bw, bh, 4) groups reach 576 for 12x12, past
    V3D's 256, so the driver splits them in fixed_compute.cpp.
  - Result on softpipe: **bit-exact against astcenc for all 14 2D and all 10 3D block sizes**, LDR and HDR,
    void-extent and error blocks (2D 12 blocks/side, 3D 18/3 blocks/side). The old one-texel-per-invocation
    shader (with my 3D additions) is bit-exact on softpipe too, so its 3D route is also proven in logic.
  - softpipe timing is not V3D timing (it interprets every invocation); the fast path is 15–35% less work
    there. The V3D speed needs a Pi run, held while the R-0687 bundle run owns the GPU.
  - The source is a printf format for the host (block size, defines), so it may not contain `%` other than
    the two `%u` and one `%s`: the first build broke on `t % ASTC_BW`.
- **E20, device-free (M5 guest): two texels per lane, and the Vulkan binding of COMMAND_ASTC_FAST.**
  - `ASTC_PACK` (GL define / Vulkan spec constant 4): blocks per group = clamp(64·PACK/texels, 1, 8). The
    clamp is written as ternaries, because Vulkan specialization-constant expressions allow no built-ins.
  - softpipe, against astcenc: PACK=1 and PACK=2 are bit-exact for all 14 2D sizes (12 blocks/side) and all
    10 3D sizes.
  - The 3D runs end with `gl=501`, a GL_INVALID_VALUE that the old path's 3D runs also show. It comes from the
    probe's 3D setup and doesn't affect the compare; still to trace.
  - Vulkan: glslang -V (vulkan1.1) of the fast 2D and 3D variants: 97,860 and 106,204 bytes. Both pass
    spirv-val, and SpecIds 0–4 and bindings 0–7 are as documented in `probes/astc_fast_dispatch.h`. The
    header's dispatch math is checked as C99 and C++.
  - Nothing was run on V3D or any Vulkan device.
- **E21, device-free (M5 guest): the 3D `gl=501` traced and fixed; TFU/UIF store test prepared.**
  - The 3D runs' `gl=501` (GL_INVALID_VALUE) came from the timing step, not the decode. 3D timing uses a
    time_side/16 cube: at time_side 64 that is 4³, which holds no whole 6x6x6 block, so `glTexStorage3D` got a
    zero size.
    - Reproduced: `3x3x3,4x4x4` gives gl=0, `6x6x6` alone gives gl=501.
    - Fixed in astchdrprobe, which now skips the timing and says so. Rerun: gl=0.
    - The compare results never depended on it. The o7 Pi runs use time_side 2048, a 128³ cube, which was
      never affected.
    - Pi binary rebuilt: `bin/astchdrprobe5` sha256 f41115aa82883564430450a4be08a9c2e4014a59184f662520da3dff48382765.
  - `probes/tfustoreprobe.cpp` (design in STATUS) builds with -Wall -Wextra and 0 warnings.
    - softpipe 256x128: uif store bad=0 for RGBA8 and RGBA16F. The linear and TFU modes were skipped: no GBM
      device in the guest.
    - Pi binary `bin/tfustoreprobe` sha256 3356763bb4b1be5842ee44c4b7e30e36431425c5c7b26fd8ca9bb436444527cd;
      list `lists/o8.cmds`. Not run.
- **E22, device-free: why uifscan on r28 said "VERDICT NONE" with every mode at rc=124 and no output.**
  - Run by the Pi session at 07:38:19–07:39:4x Pi time: `~/claude-pi/logs/uifscan-r28.out`.
  - **uifscan never ran.** Each mode called `timeout 20 flock ~/claude-gpu.lock command-fan-max uifscan --wb`,
    so the GPU-lock wait sat inside the 20 s timeout.
    - If flock had ever returned, command-fan-max (called without `--`) would have exited 64 at once with its
      usage text. All four modes gave 124 and the log has no usage text, so flock never got the lock.
    - dmesg shows no v3d or vc4 line at all from 07:36 to 07:40, so nothing reached the kernel.
    - The lock was taken by GPU work queued behind the cmdup bench, which held it 07:32:29–07:38:09.
  - Nothing points at r28: no uAPI, syncobj or fence wait was involved.
  - A second latent bug: uifscan's stdout was a fully buffered pipe, so a timeout would have hidden which
    step hung.
  - **Fixed:**
    - `uifscan.sh` takes the GPU lock once for the whole scan, waiting up to LOCKWAIT=120 s. A busy lock gives
      its own verdict, "GPU lock busy … nothing ran" (exit 75).
    - command-fan-max now gets `--`.
    - The per-mode timeout (MODETIMEOUT=30 s) covers only uifscan, and a timeout line names the hung step.
    - A `--dry` pass runs first: V3D render, the UIF byte check and AddFB2, before any modeset.
    - `uifscan.cpp` prints line-buffered, timestamped steps (egl init, render, wb atomic commit, wb fence poll).
  - **Checks run:**
    - uifscan built in the M5 guest with -Wall -Wextra: 0 warnings, sha256 6bf4f23d….
    - The script's logic was tested in the M5 guest with a fake uifscan, fake param and own lock
      (`scripts/m5/uifscan-logic-test.sh`): the free lock picks the matching mode and reports a 2 s timeout
      with the hint; the busy lock gives the busy verdict, rc=75.
    - Not run on the Pi: it needs root, a KDE-off window and a free GPU lock.
  - **Copied to the Pi:**
    - `bin/uifscan` (the old binary kept as `bin/uifscan.e17`);
    - `kernel/uifscan.sh`, sha256 2a482c1c… (the old one kept as `.e17`);
    - `kernel/uifscan.cpp`.
