# Pi 5 hardware-first audit (R-0667, R-0668)

Every feature the Pi 5 driver stack emulates in shaders, compute or on the CPU,
checked against what the V3D 7.1.10.2 hardware can do itself.

- Stack audited: Command Mesa `5040b58efe` + `combined/next/Pi5-next.patch`.
  - The reference tree is rebuilt by `scripts/refsrc.sh` (M5 guest).
- Lane sources read: the gl46, vk14, standards (and its OpenCL copy), vkvideo and khronos
  STATUS files and patches, as of 2026-12-18.
- Hardware evidence used:
  - `src/broadcom/cle/v3d_packet.xml`: one file for versions 42 to 71. A field with no
    `max_ver` applies to 7.1.
  - The QPU op tables (`src/broadcom/qpu/qpu_pack.c`, the `min_ver 71` rows).
  - The perf counter list (`src/broadcom/common/v3d_performance_counters.h`).
  - Linux `drivers/gpu/drm/v3d` (`v3d_regs.h`): it has no tessellation or GS ident bit.
    `HUB_IDENT1` bit 18 "TSY" is the thread synchroniser.
  - Upstream Mesa issue #16821 and draft MRs !46863 and !43506 (read 2026-12-18; see
    "Learned from").

Verdicts:
- **HAS**: the hardware has the unit or mode. Move the feature to it.
- **LACKS**: the hardware has no such unit or mode; the proof is given.
- **PROBE**: unknown. A direct probe on the Pi GPU decides it (`probes/`, log in `LOG.md`).
- **OK-HW**: already on hardware; the "emulation" is only driver glue around a hardware unit.

## Learned from (best open source first)

- **Mesa issue #16821** (Nov–Dec 2026) and **draft MR !46863**, "v3d: implement
  tessellation shaders" (Rusi Genev; head `c0594a34`, base `a2307d8a`).
  - On V3D 4.2 (Pi 4) it reports 406/406 `dEQP-GLES31.functional.tessellation.*`,
    139/140 KHR-GLES32 and 1682/1734 piglit, with no failures. Not tested on Pi 5.
  - Facts found by experiment and confirmed by Igalia from the NDA docs:
    - Bit 5 of the primitive mode selects patches, and the low 5 bits hold control
      points − 1.
    - `IID` gives the TCS invocation ID, because `EIDX` restarts in each 16-lane segment.
    - `LDVPMP` returns the patch ID, and `STVPMP`/`LDVPMP` carry per-patch data.
    - Invocations are 5 bits, with 0 meaning 32.
- **Draft MR !43506**, "v3dv,broadcom: Wire tessellation" (JaeHoon Lee; head `5de01e0d`).
  - This is Vulkan on Pi 5. The author reports that Vulkan tests pass locally.
  - Open problem: bin and render running at the same time can hang or raise an MMU error.
    The author's workaround, a VPM "magic number 2", is not understood.
  - The patch-row layout (levels in rows 0–5, patch ID in row 6) was found by experiment.
- **Igalia's geometry-shader work** (Iago Toral, 2019–2020): the GS VPM segment layout
  and the VPM-fitting loop in `vir.c`, which the tessellation VPM config extends.
- **radeonsi/RADV** `ac_nir_lower_tess_io_to_mem.c` (on-chip LDS layout per patch) and
  **freedreno** `ir3_nir_lower_tess.c` (VS→HS→DS lowering shared with GS). Both are
  models for the TCS/TES I/O lowering.
- **asahi**: AGX has a tessellator that Mesa can't use, so it runs the reference
  tessellator in compute. Our stack's patch route is the same design.
  - LWN reports about 265 fps through compute against about 820 fps on the hardware unit.
  - That gap is the size of win we expect from moving to hardware.

## Table

| # | Feature | Emulated where (lane: file) | Hardware evidence | Verdict |
|---|---|---|---|---|
| 1 | **Tessellation** (TCS, tessellator, TES) | base: `gallium/drivers/v3d/patches/` patch route. TCS runs as compute (`tess/control.hpp`), the mesh is generated in compute with one indirect draw per patch (`mesh.hpp`), and TES becomes a VS (`evaluation/`). Fixes in gl46 (0025–0027, 0032, 0034, 0039–0042, 0047, 0049, 0050) and standards (`tess*.patch`, `tespos.patch`) | XML packets 65/67 and "Tessellation Shader State Record" (bin and render TCS/TES code and uniforms); "Tessellation/Geometry Common Params" (tri/quad/isoline, point mode, 3 spacings, cw, invocations); "Shader Params" (TCS flush mode, per-patch column depth, TCS/TES segment sizes, TBG/TPG limits). QPU `LDVPMP`/`STVPMP` and `IID`. All have no `max_ver`. MR !46863 passes 406/406 dEQP tess on V3D 4.2 | **HAS, on hardware** (LOG E8–E14). The fix on top of the MRs: the TES reads with `LDVPMG_OUT` on 7.1. Also the restart trim, point-size variants, dynamic patch stores, LDVPM*_OUT scheduling, and the one-thread packed TCS for barrier() with more than 16 vertices (no hardware barrier orders QPU threads: TSY hangs, SYNCB does not order). GLES31 tess 436/437 in 21 s, against 399/31 in 720 s for emulation (h15); final numbers in STATUS |
| 2 | GS after tessellation | base `geometry_stage.hpp` | Packet 67, "GL Shader State including TS/GS" | **HAS**, comes with #1 |
| 3 | Tess point mode feeding a GS (4 CTS cases left by gl46) | gl46 "Left" | Common Params "Tessellation point mode" | **HAS**, comes with #1 |
| 4 | PRIMITIVES_GENERATED / TF written for patch draws | base `v3d_query_pipe.c` (counted in compute) | Packet 72, Primitive Counts Feedback: prims generated, written and overflowed in hardware. MR !46863 patch 30 uses it for tessellation | **HAS**, comes with #1 |
| 5 | Vertex streams 1–3 (GL `ARB_transform_feedback3`/`gpu_shader5` streams) | gl46 0005 `v3d_nir_lower_gs_stream.c`: one binning-only pass per stream | TF Output Data Spec has a 2-bit **"Stream number"** (bits 14–15). The GS vertex header uses bit 0 (new primitive) and bits 8+ (length); bits 1–7 are unknown | **PROBE**: GS header bits 1–2 as stream ID, with TF specs per stream |
| 6 | Transform feedback in Vulkan | vk14 0007 `v3dv_xfb.c` (coordinate-shader capture; a one-invocation compute job builds packets; DrawIndirectByteCount) | Packets 73/74/75 and 72: the same hardware TF that GL uses | **OK-HW** for capture; **LACKS** a hardware replacement for the compute job. Packet 72 only stores and loads opaque TF state (remaining space and current address per buffer, ops 2/3/8). Vulkan counter buffers hold app-visible byte counts, and DrawIndirectByteCount needs (counter − offset) / stride. The control list has no arithmetic, so a compute (or CPU) step stays. Ops 2/3/8 could still resume TF across jobs inside one render pass without the counter round trip |
| 7 | XFB skip components / interleaved buffers | base `scatter.hpp`, `interleave.hpp`, `feedback.hpp`; gl46 0037 | A TF spec is first value + count + buffer, with no stride or offset field, and capture appends contiguously | **LACKS** (no offset/stride field) |
| 8 | Geometry shaders | stock v3d (hardware GS, packet 66) | — | **OK-HW** |
| 9 | GS output record/replay when a GS writes images | base `geometry.cpp` | GS runs in both bin and render (two code addresses in the GS record) | **LACKS** single execution (required by the bin/render split) |
| 10 | BC4/BC5 (RGTC), BC6H/BC7 (BPTC) | vk14 0017 (compute decode to a twin image); base `st_command_bc.cpp` (GL core compute decode); gl46 0010; standards `esext2.patch` (CPU decode) | Texture Data Format enum: BC1=48, BC2=49, BC3=50, then nothing up to ASTC at 64. The 7-bit `Texture type` field leaves 41–47, 51–63, 78–95 and 113–127 undocumented | **LACKS** (LOG E7): codes 51–63, 80–95, 43, 44 and 46 return a constant whatever the block data, and 78–79 return magenta, so no BC4–BC7 decoder follows BC3. Codes 41, 42 and 45 decode something that is not RGTC; a BC6H/BC7 check of them is open, at low odds. The compute decode stays |
| 11 | FXT1, ATC, LATC | gl46 0046, 0011 (CPU decode) | No such formats in the enum | **LACKS** (LOG E7): no decoder behind any spare texture-type code (51–63 and 80–95 constant; 43, 44 and 46 constant; 78–79 magenta), and there are no FXT1/ATC/LATC enum values |
| 12 | ASTC HDR | gl46 0060/0061 (vendored astcenc, CPU decode to RGBA16F) | gl46: "the TMU decodes ASTC at half-float precision". There is no separate HDR format code | **LACKS in the TMU; most of it already on the GPU through the GL lane, the rest planned** (LOG E16). The TMU decoder is LDR-only: an HDR void-extent block returns the error colour. Owner, 2026-12-19: everything the GPU can do runs on the GPU. LDR images keep sampling the native `ASTC_*` formats on the TMU. **Already on the GPU (GL lane, gl46 0065):** Mesa's shared `src/compiler/glsl/astc_decoder.glsl` (Granite's decoder) in a GL FP16 variant (`COMMAND_ASTC_FP16`, `DECODE_8BIT` off, rgba16ui image) decodes 2D HDR images into the RGBA16F shadow of gl46 0061. **Still on the CPU:** the HDR block scan at upload (`util_astc_has_hdr`, 0061), the no-compute fallback (0060, astcenc), and 3D-block ASTC (0062, astcenc). **Remaining work:** (1) an atomic has-HDR flag set by the decode kernel, read at first bind, to replace the CPU scan; (2) a GPU route for 3D blocks. The shared decoder handles 2D block sizes only: its Vulkan `is_3Dimage` path is for 3D images of 2D blocks, and its partition LUT is 2D. 3D blocks need new shader code: 3D weight-grid infill (the spec's simplex interpolation), the partition hash computed in the shader, and the 3D void-extent layout; (2b) 0065 maps the native resource on the CPU to rebuild the payload, a CPU round trip; an RGBA32UI view of the ASTC resource itself would remove it; (3) retire 0060 once (1) and (2) land; (4) Vulkan: v3dv with VK_EXT_texture_compression_astc_hdr on the same shader. **Split (agreed through the coordinator, 2026-12-19):** the hw lane first proves the 0065 shader build on the Pi in a standalone probe (2D and 3D blocks, bit-exact against astcenc, with timing); then the GL lane does v3d/st (1)–(3) and the Vulkan lane does v3dv (4) |
| 13 | ASTC 3D blocks | gl46 0062 (CPU decode) | Enum has 2D sizes only (64–77) | **PROBE** a little: codes 78–95 are undocumented (14 3D sizes would fit) |
| 14 | ASTC LDR void-extent blocks read as red | gl46 g61 open failure `astchdr.ldr_values` | — | **Not the hardware** (LOG E16): the TMU decodes LDR void-extent blocks exactly (0.25/0.5/0.75/1 from UNORM16). The gl46 red result comes from the path around the decoder (its CPU HDR route or return size), for the gl46 lane |
| 15 | ASTC decode_mode RGBA8 | gl46 0052 (CPU RGBA8 shadow) | Same decoder as #12. A 32-bit return gives fp16 only | **LACKS** (LOG E16): the TMU returns fp16 of the UNORM16 value (0x4080 gives 0.251953, not the RGBA8-mode 0.25098). fp16 cannot recover the top byte near byte boundaries, so the RGBA8 shadow stays |
| 16 | YCbCr sampling and SAND detile | Vulkan/GL sample per plane (R8 + RG8). VA-API `GetImage` untiles SAND128 on the **CPU** (standards `va/sand128.patch`). Import draws at 61.4 fps (GL 4K 10-bit) and 57 fps (VK path, per coordinator) | Formats `YCBCR_LUMA`=39 and `YCBCR_420_CHROMA`=40, plus 7.1 Texture Shader State fields for the Cb and Cr base pointers and chroma offset x/y. But the TMU reads only raster/LT/UBLINEAR/UIF and never SAND; only the **TFU** detiles SAND (standards lane) | **HAS** for TFU detile, proven (LOG E6): SAND128 to raster, bit-exact for NV12 and P030→P010; 4K 10-bit in 8.3 ms against 45 ms on the CPU. **LACKS** a one-lookup Y+Cb+Cr (E12): type 39 returns 0 everywhere; type 40 is a 2-channel fetch from the base pointer that ignores the Cb/Cr pointers, with an undocumented layout; the texture state has no tiling or stride field for raster or SAND planes |
| 17 | GL_CLAMP, MIRROR_CLAMP_EXT, MIRROR_CLAMP_TO_BORDER | gl46 0051 (coordinates rewritten, then CLAMP_TO_BORDER; implicit LOD becomes gradients) | Wrap Mode is a 3-bit field with REPEAT/CLAMP/MIRROR/BORDER/**MIRROR_ONCE=4**; 5–7 are undocumented. Sampler bit 57 "Wrap I Border" has no known meaning. MIRROR_ONCE is mirror-clamp-to-edge (v3dv exposes `samplerMirrorClampToEdge`) | MIRROR_CLAMP_TO_EDGE is **OK-HW**. **LACKS** the rest (LOG E5): wrap codes 5–7 behave exactly like REPEAT, and bit 57 changes nothing on RGBA8. The gl46 0051 rewrite stays |
| 18 | 32-bit float linear filtering | gl46 0053/0056 (footprint fetches blended in the shader) | gl46: "the TMU returns those texels unfiltered". No sampler field for it | **LACKS** (LOG E5): R32F with LINEAR returns texel values unblended, while R16F with LINEAR blends. The shader filter stays |
| 19 | Min/max reduction filtering | gl46 0054/0056; vk14 0035/0038 | Sampler State bits 0–62 are all named; bit 63 and Texture Shader State bits 190–191 ("Pad") are not. No reduction field | **LACKS** (LOG E5): setting bit 63 leaves the image identical, and there is no reduction field. The emulation stays |
| 20 | Non-seamless cube maps | base `cube_nir.cpp` (2D-array lookups) | No seamless field in either state record; cubes are always seamless | **LACKS** a non-seamless mode: no field in either state record, and the only spare sampler bit (63) changes nothing (LOG E5) |
| 21 | 16K "POINT" layouts, seamless cube filter/gather | base `v3d_point.cpp` | 14-bit image width/height fields (≤16383); jobs over 7680 hang (gl46) | **LACKS** larger render jobs (gl46 hang evidence) |
| 22 | Render/sample beyond 7680 (windowed jobs) | gl46 0020, 0036; base `v3d_clear_plan.cpp`, `v3d_draw_plan.cpp` | As #21 | **LACKS** |
| 23 | 32-bit float atomics, inc_wrap/dec_wrap | gl46 0030, 0015; vk14 0027 | TMU Op enum: ADD, SUB, XCHG, CMPXCHG, UMIN, UMAX, SMIN, SMAX, AND, OR, XOR; reads INC, DEC, NOT. No float ops and no wrap limit | **LACKS** (enum) |
| 24 | fp64, double `mix`, int64, 64-bit subgroup ops, double vertex attributes | base `float64.glsl`, `soft64.cpp`, `vertex64.hpp`; vk14 0002; gl46 0008; standards `cl.patch`/`clfix.patch` | QPU ALU tables have only 32-bit and packed-16 ops. Attribute types are half, float, fixed, byte, short, int and 2_10_10_10 (3-bit field, all 8 codes used) | **LACKS** |
| 25 | Exact fp32 divide/sqrt, single-rounding FMA | base `binary32*.hpp`, `fused.hpp` | SFU `RECIP`/`RSQRT`/`EXP`/`LOG` are estimates; no FFMA op | **LACKS** |
| 26 | fp16 ops other than add/sub/mul/min/max | gl46 0045 | 7.1 packed ops: `VFMUL`, `VFADD`-type, `VFMIN`/`VFMAX`; no fp16 SFU | **LACKS** (the native ones already used) |
| 27 | Shader clock | vk14 0015 (atomic counter) | No QPU timer op or magic register | **LACKS** |
| 28 | Viewport arrays, multiViewport | base `view_array.cpp`; vk14 0005/0016 | One Clipper XY Scaling / Viewport Offset state per job | **LACKS** |
| 29 | VS/TES writing gl_Layer/gl_ViewportIndex | gl46 0016/0039; vk14 0025 | Layer comes only from the GS output header (upstream v3d) | **LACKS**. With #1, a TES can't write the layer either: keep the passthrough GS |
| 30 | Multiview | gl46 0031; standards `mv.patch`; vk14 0032 | No multiview state | **LACKS** |
| 31 | Cull distance, window rectangles, NV_viewport_swizzle | gl46 0003/0017/0038; vk14 0014 | No such clipper or raster state | **LACKS** |
| 32 | 16K viewport transform | gl46 0024 | Fixed 8192×8192 clip window (gl46 evidence) | **LACKS** |
| 33 | Primitive restart with a non-fixed index; restart inside patches | base `v3d_count.cpp` (CPU split), `restart.hpp` | Prim list packets have only "Enable Primitive Restarts" (fixed all-ones index) | **LACKS** a custom index. **HAS** restart inside patches: the hardware restarts GL_PATCHES at the fixed index (restartprobe, E12). The driver trim that dropped the last patch is fixed |
| 34 | GL base vertex with a signed bias (CPU maps the indirect buffer) | base `v3d_count.cpp` `v3d_submit_bias_batch` | 7.1.10 has "GL Shader State Record Draw Index" (draw index and base vertex); the indirect indexed packet takes base vertex from the record | **PROBE** whether the hardware passes the record's base vertex to the VS. If so the CPU map (a GPU stall) can go |
| 35 | VK drawIndirectCount, conditional rendering, copy_memory_indirect | vk14 0009, 0008, 0011 (compute jobs) | No CL predicate packet and no count-from-memory field; indirect packets take a CL-encoded count | **LACKS** |
| 36 | Pipeline statistics (GL, VK) | gl46 0014; vk14 0037 (shader atomics, CPU counts) | Packet 72 gives prims generated. Perf counters `PTB-primitives-binned`, `-need-clipping`, `-discarded-outside-viewport` and `-discarded-reversed`, plus `QPU-total-active-clk-cycles-vertex-coord-shading`, are hardware counts per perfmon (kernel `DRM_IOCTL_V3D_PERFMON_*`) | **HAS** for clipper counts (LOG E16): `PTB-primitives-binned` counts every assembled primitive (CLIPPING_INPUT), and `PTB-primitives-discarded-outside-viewport` the ones clipped away, so CLIPPING_OUTPUT = binned − outside. Face culling is counted separately (`-discarded-reversed`). Per perfmon, so per job: the query must split the job at begin/end. **LACKS** shader-invocation counts (cycle counters only), so those emulations stay |
| 37 | BGRA vertex swizzle, R11G11B10F vertex attributes | base `va_swap_rb_mask`, `v3d_packed.hpp` | Attribute record has no swizzle field; type enum has no packed float | **LACKS** |
| 38 | RGB32 texel buffers | vk14 0034 | No 96-bit texture format | **LACKS** |
| 39 | Texel buffer at any texel offset | vk14 0033/0036 | Texture base pointer bits 0–5 hold flip/transfer/reverse bits, so the base is 64-byte aligned | **LACKS** |
| 40 | Linear-modifier sampled/storage images (tiled private copy) | vk14 0031 | The standards lane says the TMU reads raster layouts; the vk14 lane says 2D images "only when they are tiled" | **PROBE**: raster 2D sampling and storage on the TMU |
| 41 | OpenCL independent samplers (combined unit per image-sampler pair) | standards `cl.patch` `cl_samplers.c` | TMU config P0 (texture state) and P1 (sampler state) are separate uniforms; the compiler already takes them separately | **HAS** at the driver level: no emulation needed. Recommend to the standards lane |
| 42 | EXT_render_snorm (8-bit) | gl46 0055; standards `snorm.patch` | Render Target Internal Type enum has no snorm | **LACKS** |
| 43 | Software blend: logic op, some blend equations | stock; vk14 0029 | No logic-op field in the blend config packets | **LACKS** |
| 44 | Workgroups >256 | base `fixed_compute.cpp`; gl46 0012 | CSD CFG3 WG_SIZE is 8 bits | **LACKS** |
| 45 | Compute derivatives, MSRTT, default vertex attributes | gl46 0044, 0033; vk14 0010/0016 | QPU FDX/FDY in any stage; 4x tile buffer with resolve; default-attribute address in the shader record | **OK-HW** |
| 46 | Robustness2, non-uniform bindless, dynamic block indexing, formatless image store, cube imageSize | vk14 0004/0018/0022; base `indexed.hpp`, `images.cpp` | TMU has no bounds or format-free store | **LACKS** |
| 47 | Group vote outside CS/FS; subgroups in tessellated stages | base `dispatch.cpp`; gl46 0040 | Masks are native in CS/FS (lane). With #1, TCS/TES become QPU stages | **HAS** (LOG E17): with V3D_PROBE_NATIVE_VOTE the QPU vote flags leave idle lanes out in VS (also with stale attributes from an earlier draw), TCS, TES and GS at 1, 5, 17 and 33 invocations (o1, o2; 0 resets). The trivial lowering goes; handover build hw24 |
| 48 | Centroid for noperspective varyings | base `ntq_linear_centroid` | The hardware gives a centre-based plane for noperspective | **LACKS** |
| 49 | Cooperative matrix; integer_functions2; trinary min/max; samples_identical | vk14 0020/0003; gl46 0029/0007 | Plain ALU lowerings, no unit | **LACKS** a unit (these are ordinary ALU code) |
| 50 | Timeline semaphores; H.265 slice-header parse | gl46 0013; vkvideo | Kernel (no `DRIVER_SYNCOBJ_TIMELINE`) and the rpi-hevc-dec V4L2 interface, not the GPU | **Not GPU hardware**: out of this lane |
| 51 | Compositor scanout stores linear (V3D renders the frame, then stores raster for the HVS) | stock: plane offers LINEAR and VC4_T_TILED for RGB; v3d renders UIF but can only share LINEAR with the display | HVS6 `SCALER6_CTL0_ADDR_MODE`: LINEAR, 128B, 256B, MAP8, **UIF**. No T mode; `vc6_plane_mode_set` takes LINEAR and SAND (YUV only), so the T_TILED offer fails. tileprobe: V3D UIF matches the Mesa UIF model byte for byte (no XOR at 720p–4K); SAND128/256 and T-format do not (E15) | **HAS, needs the kernel**: HVS6 UIF mode, unused by the driver. SAND and T cannot be written by V3D. A scanout test needs a vc4 kernel change (Pi session and owner) |
| 52 | MSAA 2x/8x/16x (only 4x exists; Vulkan reports 1 and 4) | vk14/gl46: sample counts 1 and 4 only | Cfg Bits "Rasterizer Oversample Mode", 2 bits: drivers write 0/1; 2 and 3 undocumented. Tile config has only "Multisample Mode (4x)" | **PROBE** (coordinator 2026-12-19): `probes/msaaprobe.cpp` maps each sample bit's position to 1/64 px. Modes 0/1 in run o5; 2/3 in reset slot 2 (f7), as they could overrun the 4-sample tile buffer. A mode with the Vulkan standard 2x or 8x positions would give real 2x/8x |
| 53 | KHR_blend_equation_advanced (multiply, screen, darken, lighten, ...) | stock st: shader blend through framebuffer fetch (`NativeAdvancedBlendModes` = 0, v3d sets no `blend_equation_advanced` cap) | Blend Mode enum (4 bits): ADD, SUB, RSUB, MIN, MAX, then **MUL=5, SCREEN=6, DARKEN=7, LIGHTEN=8**; 9-15 undocumented. No Mesa driver code uses 5-8 | **PROBE**: `probes/blendprobe.cpp` (kit h25p `V3D_PROBE_BLEND_MODE`) compares the TLB result with the KHR premultiplied formula and with plain f(Cs,Cd). If 5-8 match KHR, those four modes leave the shader (st takes a partial native mask); 9-15 go to reset slot 2 |

## Order of work

1. #1–#4 tessellation. This is the biggest win: the 12 slow ES cases take 42–245 s under
   emulation. Start from MR !46863 and !43506.
2. #5 vertex streams, #10 BC4–7, #12–15 ASTC, #17 wrap modes, #18, #19, #34, #36, #40:
   direct probes.
3. #16(a) TFU for `GetImage`, and #41: driver changes with no probe needed; hand to the
   standards lane.
