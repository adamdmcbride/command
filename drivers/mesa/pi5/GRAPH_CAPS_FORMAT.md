# Capability files for the adaptive graph (owner R-0681, R-0683)

Every driver lane, Pi and MacBook, writes one file per kit that passes on the GPU:
`caps-<kit>.graph`, beside that kit's results. These lines are what the adaptive
graph reads; any JSON next to them is optional. Format from the upscaling session (the
graph's dispatcher, Command-Engine `dispatcher/src/dispatcher.cpp`, parser near line 684).
Plain text, one statement per line, `name=value` pairs, comma lists.

1. Capabilities, one line per machine:

       machine key="<device> | <driver build or kit> | <W>x<H>" api=vulkan has=<token>,<token>,...

   - **Write exactly one machine line per file, with api=vulkan (the graph's API).** A machine
     line replaces the whole has= set, so a second machine line overwrites the first.
   - Tokens from other APIs carry a prefix: `cl_` for OpenCL, SYCL and OpenVX, `gl_` for desktop
     GL, `gles_` for GLES. A token with no prefix is a Vulkan capability.

   - `has=` is a flat set of lowercase snake_case tokens with no values.
   - A limit becomes a threshold token, for example `sampled_images_48` (48 or more per stage).
   - Other examples: `storage_images`, `compute`, `float16`, `float16_pairs`, `descriptor_indexing`,
     `timeline_semaphore`, `display_planes`, `zero_copy_feedback`.
   - Use the device name exactly as the driver reports it, the same in every lane's files for
     that GPU (for example "Intel(R) Iris(R) Graphics 5100 (HSW GT3)"), so a machine's files
     group together.
   - Put the driver build or kit name in the key. Changing the key clears the graph's stored
     measurements, and the three parts match Studio's live key (command_drawing.cpp:111).

2. What a pass needs is written on the pass in the job files (`impl <name> for=<job> needs=...`,
   for example studio/binding/upscale_jobs.h), not in these files. Today's upscale tokens are
   `compute`, `float16`, `studio_sgsr`, `fused_post`, `display_planes`, `mesa_handoff` and
   `full_size`. If you need a new token, propose its name and meaning to the coordinator, who
   passes it to the upscaling session and Codex. Never invent one silently.

3. Measured costs, one line per job and pass:

       sample <job> <impl> gpu=<ms> [cpu=<ms>] [noise=<ms>]

   For example: `sample upscale sgsr1 gpu=7.43 noise=0.05`. Use only job and impl names that
   exist in the job files. A `measure` line instead of `sample` replaces every earlier sample.

3a. Approved tokens so far (upscaling session, 2026-12-19). A token goes on the machine line only
   when that standard's GPU conformance part passes on that kit; partial results stay in JSON.
   - OpenCL side: `cl_generic_address_space` (CTS generic_address_space group), `cl_sycl`, `cl_usm_device`, `cl_usm_shared`, `cl_openvx` (every node on the GPU,
     vision CTS 1.3.2), `cl_openvx_nn`.
   - Vulkan: `openxr` (Monado reaches FOCUSED and the OpenXR CTS core passes), `ktx2` (byte-exact
     KTX2 upload), `basis_etc2`, `basis_astc`, `basis_bc7` (Basis/UASTC transcode sampled
     correctly on the GPU), `gltf_materials` (every ratified KHR_materials_* sample correct),
     `slang`, `spirv_1_6`.
   - Native sampling, separate from transcoding: `tex_etc2`, `tex_astc`, `tex_bc` (all of BC1-7), with the
     `gl_`/`gles_` prefixes for GL and GLES.
   - GL/GLES use the same pattern: `gl_ktx2`, `gles_ktx2`, `gl_basis_etc2` and so on,
     `gl_gltf_materials`, `gl_slang`, `gl_spirv` (ARB_gl_spirv takes the corpus), `gles_webgl1`
     and `gles_webgl2` (the WebGL CTS in a browser on this driver).
   - Vulkan features (a token goes on only when that feature's CTS group passes on the kit, not
     merely because the driver reports it; core requirements of the API, such as compute,
     storage_images and the sampled_images thresholds, come straight from the vkdump; feature
     tokens belong to the driver lanes' caps files, and perf lanes' cost files don't run CTS for them): `ray_query`, `ray_tracing_pipeline`, `float64`, `int64`,
     `int64_atomics`, `geometry_shader`, `tessellation`, `multi_draw_indirect`,
     `draw_indirect_count`, `dynamic_rendering`, `video_decode_h264`, `fragment_shading_rate`,
     `subgroup_arithmetic`, `subgroup_ballot`. Limits are cumulative thresholds
     (`sampled_images_16` ... `_128`). Use one source per kit.
   - Ray-tracing job names wait until those passes exist. A job is a visual result (shadows,
     reflections, gi) and its impls are the ways to make it (raster, rt_query, rt_pipeline).
   - Draft start-time job `driver` (impls system, hasvk, crocus, ...), kept as driver_jobs.graph in
     the perf lanes until Codex agrees. Every job needs one impl with no needs.
   - `display_uif`: the display scans out V3D UIF-tiled buffers (r27). It goes on only after
     uifscan passes on the real display.
   - Draft start-time job `final_store` (impls linear, uif needs=display_uif), kept as
     final_store_jobs.graph in the Pi perf lane until Codex agrees. uif only pays with direct
     scanout. Keep different pixel formats in different machine keys.
   - Raw-hardware files (hw-caps.graph) prefix every token with `hw_` (hw_tessellation,
     hw_geometry_shader, hw_transform_feedback, hw_subgroup_vote, hw_tex_astc, hw_tex_bc1_3,
     hw_tfu_detile, hw_perf_clipper_counts, hw_render_size_7680, hw_workgroup_256,
     hw_display_uif). Driver files stay unprefixed: geometry_shader, transform_feedback,
     tessellation, tex_astc (LDR; tex_astc_hdr for HDR), tex_bc1_3, subgroup_vote,
     subgroup_arithmetic, subgroup_ballot and their _fragment forms, workgroup_128 to _1024,
     render_size_4096/_7680/..., msaa_2x/_4x/_8x, buffer_device_address, image_atomics_32,
     vulkan_memory_model, vertex_pipeline_stores, shader_clock, depth_resolve, multiview,
     descriptor_indexing, fragment_shading_rate, shading_rate_attachment.
   - Graph jobs are only for visual results with a real speed/quality trade-off that depends on
     the machine. When one path is always faster and looks the same (TFU detile, hardware
     tessellation, GPU ASTC decode), the driver just uses it, and the timings stay in JSON.
   - YUV and HDR: `gles_yuv_target_nv12`, `gles_yuv_sample_nv12`, `gles_yuv_sample_p030`
     (bit-exact zero-copy import), `gles_hdr_metadata`.
   - Colour spaces: `gles_colorspace_srgb`, `_display_p3`, `_bt2020_pq`, `_bt2020_hlg`, `_scrgb`.
     These go on the machine line only once they pass on a window surface on the real display;
     surfaceless-only results stay in the JSON.
   - Draft job `video_out`, kept as video_out_jobs.graph in the standards lane until a Command
     feature writes NV12. The graph needs a `picture` score for each impl and three or more
     `sample` lines before it trusts a pass.

4. A pass that broke or gave wrong output on a machine that meets its needs. This is only for
   job and impl names that exist in the job files; a standard with no job keeps its failures in
   the JSON. Don't write a fail line for a pass whose needs the machine doesn't meet, because the
   graph already skips those:

       fail <job> <impl> why="<reason>"

   For example: `fail upscale fsr2 why="sampled images per stage 16 < 48"`. Each fail line is
   also a driver limit to remove.

Each file is the machine line, then its sample and fail lines, readable line by line by
dispatcher_say. Report each new path to the coordinator, who sends it to the upscaling session
to check that it parses.
