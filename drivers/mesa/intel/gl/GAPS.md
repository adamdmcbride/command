# Crocus on Haswell (Iris 5100, Gen7.5): GL / GL ES gap list

Crocus reports **OpenGL 4.6 core and compatibility** and **OpenGL ES 3.2**, so every core GL 4.6
and ES 3.2 feature is exposed. The gaps are optional extensions.

**How the list was made (2026-12-19):**
- Mesa's own extension table (`src/mesa/main/extensions_table.h`, base 8246fd2 plus series-next) was
  compared with what crocus exposes.
- The series-next kit was dumped with `eglinfo -s`, CPU only, under the Intel noop drm shim.
- That dump was cross-checked against the real-Iris dump `caps/caps-kg-series.json`.
- The real Iris exposes AMD_pinned_memory (i915 userptr). The shim only hid it, because the shim has
  no userptr ioctl.
- Result: **57 extensions missing**, listed below.

**Kinds:**
- **HW** — the Gen7.5 hardware does it; only driver work is needed.
- **EMU** — doable on the GPU by shader or driver emulation, with the cost noted.
- **NO** — truly impossible here, with the reason given.
- **NOP** — the extension allows an implementation that does nothing.

**Status values:**
- **written** — patch exists.
- **next** — planned.
- **later** — doable, larger.
- **won't** — NO.

Sources for the HW/NO calls:
- the Haswell PRMs (vol. 2 command reference, vol. 4 configurations, vol. 7 3D media GPGPU);
- genxml `gen75.xml`;
- ISL `isl_format.c` gen columns;
- ELK;
- i965/crocus/iris history, and the hardware audit in STATUS.md.

| Extension (APIs missing) | Kind | Reason / how | Status |
|---|---|---|---|
| EXT_texture_compression_latc (compat) | HW | BC4/BC5 surfaces + HSW shader channel select (RRR1 / RRRG) | written (0018) |
| INTEL_shader_integer_functions2 (compat, core) | HW | scalar ELK has every op; vec4 lacks iadd_sat/hadd/32x16 multiplies, lowered in NIR (shared elk-vec4-integer-functions2) | written (0018 + shared) |
| GREMEDY_string_marker (compat, core) | NOP | markers accepted and ignored (exposed only with ST_DEBUG=gremedy) | written (0018) |
| ARB_shader_ballot (compat, core) | HW | int64 is lowered already; FS/CS subgroups are native. Missing: the vec4 stages run SIMD4x2, so ballot/readInvocation across the thread's two vertices must be written in the vec4 backend (subgroup = 2 live invocations out of a 32/64-wide ballot) | next |
| MESA_ycbcr_texture (compat, core) | HW | sampler YCRCB_NORMAL / YCRCB_SWAPY formats; gallium's UYVY/YUYV return converted RGB, so the shader does the conversion after a raw fetch | next |
| EXT_texture_mirror_clamp, ATI_texture_mirror_once (compat, core) | EMU | MIRROR_CLAMP_TO_EDGE is HW (TCM_MIRROR_ONCE). MIRROR_CLAMP = abs(coord) + crocus's existing GL_CLAMP shader saturate; MIRROR_CLAMP_TO_BORDER = abs(coord) + HW CLAMP_BORDER. Needs a per-sampler mirror mask in the ELK sampler key (cache-key change for HasVK too) | next |
| NV_timeline_semaphore (compat, core, es) | HW | i915 has DRM syncobj timelines (execbuf fence-array extension). Needs crocus timeline fence import/signal and max_timeline_semaphore_difference | next |
| AMD_depth_clamp_separate (compat, core) | EMU | Gen7 has one ViewportZClipTestEnable bit (separate near/far bits are Gen9+). Clamp one side in HW and clip the other with an extra clip distance in the last vertex stage | later |
| EXT_window_rectangles (compat, core, es) | EMU | no HW window-rectangle test; up to 8 inclusive/exclusive rectangles as a fragment discard against a uniform list (shader-key bit) | later |
| NV_fill_rectangle (compat, core) | EMU | GS turns each triangle into its screen-space bounding rectangle | later |
| OVR_multiview, OVR_multiview2 (compat, core, es) | EMU | nir_lower_multiview + instanced layered rendering (AMD_vertex_shader_layer is exposed) | later |
| EXT_multisampled_render_to_texture(2) (es), OVR_multiview_multisampled_render_to_texture | EMU | implicit MSAA surface + resolve at unbind/flush (the gallium surface_sample_count path) | later |
| EXT_shader_framebuffer_fetch (coherent; compat, core, es), ARM_shader_framebuffer_fetch_depth_stencil | EMU | no RT-read message (Gen9+); fetch from the bound RT surface inside a fragment-interlock critical section (PixelSync: the interlock probe is written) | later |
| KHR_blend_equation_advanced_coherent (compat, core, es) | EMU | same interlock + fetch as coherent framebuffer fetch (non-coherent advanced blend is already exposed) | later |
| EXT_YUV_target (es) | EMU | needs a YUV-renderable/sampleable external format (NV12 or YUYV render target); write a shader-side YUV↔RGB conversion and plane binding | later |
| EXT_shader_image_load_formatted, EXT_shader_image_load_store (compat, core) | EMU | HSW typed reads are R32-only; reads with an unknown format branch at run time on a format code in the image params | later |
| EXT_texture_compression_astc_decode_mode (compat, core, es) | EMU | ASTC is transcoded already; choose the transcode target from the decode mode (RGBA8 vs RGBA16F) | later |
| KHR_texture_compression_astc_hdr, OES_texture_compression_astc (es and desktop) | EMU | no ASTC in HSW; decode HDR (and 3D) blocks to RGBA16F on upload (learn from ARM astc-encoder's decompressor, Apache-2.0) | later |
| AMD_compressed_ATC_texture (es) | EMU | decode ATC to RGBA8 on upload (S3TC-like block format) | later |
| ARB_texture_filter_minmax, EXT_texture_filter_minmax (compat, core, es) | EMU | sampler min/max reduction is Gen9+; gather4 + min/max for nearest/linear, manual mip lerp for trilinear; anisotropic made exact by turning off aniso for reduction samplers. Large | later |
| INTEL_conservative_rasterization, NV_conservative_raster (+_dilate, _pre_snap, _pre_snap_triangles) | EMU | conservative raster is Gen9+; GS triangle dilation (overestimating) plus fragment clip. Large | later |
| NV_viewport_array2, NV_viewport_swizzle (compat, core, es) | EMU | viewport index from any stage is native; viewport *mask* (multicast) through GS amplification; swizzle in the last vertex stage | later |
| EXT_depth_bounds_test (compat, core) | EMU | depth bounds is Gen12; compare the stored depth fetched inside an interlock critical section and discard. Slow | later |
| NV_shader_atomic_int64 (compat, core) | EMU | no 64-bit atomics on Gen7; a per-address spinlock from 32-bit cmpxchg (risky with SIMD divergence; needs care for forward progress) | later |
| EXT_shader_pixel_local_storage (es) | EMU | tile-local storage via a per-pixel image + fragment interlock | later |
| EXT_mesh_shader (compat, core, es) | EMU | mesh pipeline is Gen12. In principle compute pass → vertex/index buffers → indirect draw; very large | later |
| ARB_bindless_texture (compat, core) | EMU | no bindless surface heap on Gen7 (Gen9+); handles as binding-table indices with resident textures bound per draw (limit ~240 resident). Large | later |
| AMD_framebuffer_multisample_advanced (compat, core, es) | EMU | EQAA (fewer colour than coverage samples) isn't Intel hardware; exposable with only equal colour/depth sample counts | later |
| NV_representative_fragment_test (compat, core, es) | NOP? | the test only *allows* fragments to be dropped; check the spec wording before exposing a pass-everything version | check |
| ARB_color_buffer_float (core) | — | exposed in compat; Mesa keeps it out of core when vertex colour clamping isn't selectable (vertex_color_unclamped); check crocus caps | check |
| ARB_shader_stencil_export, AMD_shader_stencil_export | NO | the PS stencil output (render-target write with stencil) is Gen9+. Emulating per-pixel stencil values needs up to 8 bit-plane passes, which a transparent driver can't do for arbitrary draws | won't |
| ARB_post_depth_coverage | NO | coverage after the early depth/stencil test isn't in the Gen7 PS payload (Gen9+ "post-depth coverage"); a shader can't rebuild it | won't |
| ARB_sparse_buffer, ARB_sparse_texture, ARB_sparse_texture2, ARB_sparse_texture_clamp | NO here | needs GPU page remapping: this kernel runs HSW with aliasing PPGTT, so a context can't remap its own pages (full PPGTT + softpin needed). sparse_texture2 also needs a residency result from the sampler (Gen9+). Revisit only if the owner moves the boot kernel to full PPGTT on HSW | won't (recorded) |
| EXT_protected_textures | NO | protected content (PXP) is Gen12+; there is no protected-memory path on Gen7 | won't |
| EXT_shader_realtime_clock | NO | needs a device-wide clock readable in shaders; Gen7 has only the per-EU `tm0` counter (ARB_shader_clock is exposed from it) | won't |
| EXT_memory_object_win32, EXT_semaphore_win32 | NO | Windows handles; this is Linux | won't |
| MESA_tile_raster_order | NO | tiler-only ordering control; HSW is an immediate-mode renderer | won't |
| MESA_texture_const_bandwidth | NO | constant-bandwidth texture compression (AFBC/UBWC-style) doesn't exist on HSW | won't |
| MESA_map_buffer_client_pointer | — | check what the driver must provide (new Mesa extension) | check |

## Order of work

1. HW and cheap: batch 1 (written): LATC, INTEL_shader_integer_functions2, GREMEDY.
2. HW: ARB_shader_ballot (vec4 subgroup ops), MESA_ycbcr_texture, NV_timeline_semaphore.
3. EMU with small shader keys: mirror clamp / mirror once, depth clamp separate, window rectangles,
   fill rectangle.
4. EMU through fragment interlock: coherent framebuffer fetch, coherent advanced blend, depth bounds,
   pixel local storage.
5. Larger: multiview, MSRTT, formatted image loads, ASTC HDR/decode mode, ATC, filter minmax,
   conservative raster, viewport array2/swizzle, int64 atomics, bindless, mesh.

## Learned from

- iris (Gen8+ versions of the same caps);
- i965 (GL_CLAMP and swizzle emulation on Gen7);
- Mesa gallium st_extensions.c (which cap gates which extension);
- nir_opt_algebraic (integer-function lowering);
- HasVK (vec4 subgroup limits on HSW).
