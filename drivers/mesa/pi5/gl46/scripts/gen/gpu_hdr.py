import sys
root = sys.argv[1] + '/src/'
def edit(path, old, new, count=1):
    p = root + path; s = open(p).read()
    assert s.count(old) == count, (path, s.count(old), old[:80]); open(p, 'w').write(s.replace(old, new))

G = 'compiler/glsl/astc_decoder.glsl'
edit(G, '''layout(rgba8ui, binding = 7) writeonly uniform uimage2D OutputImage;
const bool DECODE_8BIT = true;
''', '''%s
#ifdef COMMAND_ASTC_FP16
/* Command: FP16 bits for an RGBA16F resource (HDR profile decode). */
layout(rgba16ui, binding = 7) writeonly uniform uimage2D OutputImage;
const bool DECODE_8BIT = false;
#else
layout(rgba8ui, binding = 7) writeonly uniform uimage2D OutputImage;
const bool DECODE_8BIT = true;
#endif
''')
edit(G, '''const uvec4 error_color = uvec4(255, 0, 255, 255);
''', '''#if !defined(VULKAN) && defined(COMMAND_ASTC_FP16)
/* The NaN that astcenc decodes error blocks to in FP16 output. */
const uvec4 error_color = uvec4(0xffffu);
#else
const uvec4 error_color = uvec4(255, 0, 255, 255);
#endif
''')

C = 'mesa/state_tracker/st_texcompress_compute.c'
edit(C, '''   COMMAND_PROGRAM_BC6S,
   COMPUTE_PROGRAM_COUNT''', '''   COMMAND_PROGRAM_BC6S,
   COMMAND_PROGRAM_ASTC_FP16_4x4,
   COMMAND_PROGRAM_ASTC_FP16_12x12 = COMMAND_PROGRAM_ASTC_FP16_4x4 + 13,
   COMPUTE_PROGRAM_COUNT''')
edit(C, '''      get_compute_program(st, astc_id, astc_source, block_w, block_h);
''', '''      get_compute_program(st, astc_id, astc_source, block_w, block_h, "");
''')
edit(C, '''bool
st_init_texcompress_compute(struct st_context *st)
{''', '''/* The ASTC decoder's tables, for a context that did not set up compute
 * transcoding (st_init_texcompress_compute()).
 */
static bool
astc_decoder_ready(struct st_context *st)
{
   if (!st->texcompress_compute.progs) {
      st->texcompress_compute.progs =
         calloc(COMPUTE_PROGRAM_COUNT, sizeof(struct gl_program *));
      if (!st->texcompress_compute.progs)
         return false;
   }
   if (!st->texcompress_compute.astc_partition_tables &&
       !initialize_astc_decoder(st))
      return false;
   return true;
}

/* See st_texcompress_compute.h. */
struct gl_program *
st_astc_decoder_program(struct st_context *st, enum pipe_format format,
                        bool fp16)
{
   if (!_mesa_has_compute_shaders(st->ctx) ||
       !st->shader_has_one_variant[MESA_SHADER_COMPUTE] ||
       !astc_decoder_ready(st))
      return NULL;
   const enum pipe_format astc = util_format_linear(format);
   assert(astc >= PIPE_FORMAT_ASTC_4x4 && astc <= PIPE_FORMAT_ASTC_12x12);
   const unsigned i = astc - PIPE_FORMAT_ASTC_4x4;
   const unsigned bw = util_format_get_blockwidth(astc);
   const unsigned bh = util_format_get_blockheight(astc);
   struct gl_program *prog = fp16 ?
      get_compute_program(st, COMMAND_PROGRAM_ASTC_FP16_4x4 + i, astc_source,
                          bw, bh, "#define COMMAND_ASTC_FP16 1") :
      get_compute_program(st, COMPUTE_PROGRAM_ASTC_4x4 + i, astc_source,
                          bw, bh, "");
   return prog && get_astc_partition_table_view(st, bw, bh) ? prog : NULL;
}

/* See st_texcompress_compute.h. */
struct pipe_sampler_view *
st_astc_decoder_payload(struct st_context *st, const uint8_t *data,
                        unsigned stride, unsigned width_blocks,
                        unsigned height_blocks)
{
   return create_astc_cs_payload_view(st, (uint8_t *)data, stride,
                                      width_blocks, height_blocks);
}

/* See st_texcompress_compute.h. */
void
st_astc_decoder_dispatch(struct st_context *st, struct gl_program *prog,
                         enum pipe_format format,
                         struct pipe_sampler_view *payload,
                         const struct pipe_image_view *image)
{
   const enum pipe_format astc = util_format_linear(format);
   struct pipe_sampler_view *views[] = {
      st->texcompress_compute.astc_luts[0],
      st->texcompress_compute.astc_luts[1],
      st->texcompress_compute.astc_luts[2],
      st->texcompress_compute.astc_luts[3],
      st->texcompress_compute.astc_luts[4],
      get_astc_partition_table_view(st, util_format_get_blockwidth(astc),
                                    util_format_get_blockheight(astc)),
      payload,
   };
   dispatch_compute_state(st, prog, views, NULL, image,
                          DIV_ROUND_UP(payload->texture->width0, 2),
                          DIV_ROUND_UP(payload->texture->height0, 2), 1);
}

bool
st_init_texcompress_compute(struct st_context *st)
{''')
edit(C, '''   for (unsigned i = 0; i < ARRAY_SIZE(st->texcompress_compute.astc_luts); i++)
      st->pipe->sampler_view_release(st->pipe, st->texcompress_compute.astc_luts[i]);
''', '''   for (unsigned i = 0; i < ARRAY_SIZE(st->texcompress_compute.astc_luts); i++) {
      if (st->texcompress_compute.astc_luts[i])
         st->pipe->sampler_view_release(st->pipe, st->texcompress_compute.astc_luts[i]);
   }
''')
H = 'mesa/state_tracker/st_texcompress_compute.h'
p = root + H; s = open(p).read()
i = s.rindex('#endif')
s = s[:i] + '''/* The ASTC decoder (astc_decoder.glsl) for st_astc_hdr.cpp: the program for
 * a format, writing FP16 bits (fp16, for an rgba16ui image view of RGBA16F)
 * or RGBA8, or NULL without compute; the blocks as its payload; one dispatch.
 */
struct gl_program *
st_astc_decoder_program(struct st_context *st, enum pipe_format format,
                        bool fp16);

struct pipe_sampler_view *
st_astc_decoder_payload(struct st_context *st, const uint8_t *data,
                        unsigned stride, unsigned width_blocks,
                        unsigned height_blocks);

void
st_astc_decoder_dispatch(struct st_context *st, struct gl_program *prog,
                         enum pipe_format format,
                         struct pipe_sampler_view *payload,
                         const struct pipe_image_view *image);

''' + s[i:]
open(p, 'w').write(s)

edit('mesa/state_tracker/st_context.c', '''   if (_mesa_has_compute_shaders(st->ctx) && st->transcode_astc)
      st_destroy_texcompress_compute(st);''', '''   if ((_mesa_has_compute_shaders(st->ctx) && st->transcode_astc) ||
       st->texcompress_compute.astc_partition_tables)
      st_destroy_texcompress_compute(st);''')

T = 'mesa/state_tracker/st_astc_hdr.cpp'
edit(T, '#include "st_texture.h"\n}\n', '#include "st_texture.h"\n#include "st_texcompress_compute.h"\n}\n#include "util/box.h"\n')
edit(T, '/** Decode one layer region of the native resource into the shadow. */\n', """/** Decode a block-aligned region of one level and layer on the GPU, into
 * the same place of the RGBA16F decode. False when compute is missing. */
static bool
astc_decode_fp16_compute(struct st_context *st, struct pipe_resource *src,
                         unsigned level, unsigned layer, unsigned x,
                         unsigned y, unsigned w, unsigned h,
                         struct pipe_resource *dst)
{
   struct pipe_screen *screen = st->screen;
   struct pipe_context *pipe = st->pipe;
   if (!screen->is_format_supported(screen, PIPE_FORMAT_R16G16B16A16_UINT,
                                    PIPE_TEXTURE_2D, 0, 0,
                                    PIPE_BIND_SHADER_IMAGE))
      return false;
   struct gl_program *prog = st_astc_decoder_program(st, src->format, true);
   if (!prog)
      return false;

   /* The blocks, as RGBA32UI texels: one per block. */
   const unsigned bw = util_format_get_blockwidth(src->format);
   const unsigned bh = util_format_get_blockheight(src->format);
   struct pipe_transfer *t;
   const uint8_t *data = (const uint8_t *)
      pipe_texture_map(pipe, src, level, layer, PIPE_MAP_READ, x, y, w, h, &t);
   if (!data)
      return false;
   struct pipe_sampler_view *payload =
      st_astc_decoder_payload(st, data, t->stride, DIV_ROUND_UP(w, bw),
                              DIV_ROUND_UP(h, bh));
   pipe_texture_unmap(pipe, t);
   if (!payload)
      return false;

   /* Images have no offset: decode into a region-sized resource and copy. */
   struct pipe_resource *tmp =
      st_texture_create(st, PIPE_TEXTURE_2D, PIPE_FORMAT_R16G16B16A16_FLOAT,
                        0, w, h, 1, 1, 0, 0,
                        PIPE_BIND_SHADER_IMAGE | PIPE_BIND_SAMPLER_VIEW,
                        false, PIPE_COMPRESSION_FIXED_RATE_NONE);
   if (!tmp) {
      pipe->sampler_view_release(pipe, payload);
      return false;
   }
   struct pipe_image_view image;
   memset(&image, 0, sizeof(image));
   image.resource = tmp;
   image.format = PIPE_FORMAT_R16G16B16A16_UINT;
   image.access = PIPE_IMAGE_ACCESS_WRITE;
   image.shader_access = PIPE_IMAGE_ACCESS_WRITE;
   st_astc_decoder_dispatch(st, prog, src->format, payload, &image);
   pipe->sampler_view_release(pipe, payload);

   struct pipe_box box;
   u_box_origin_2d(w, h, &box);
   pipe->resource_copy_region(pipe, dst, level, x, y, layer, tmp, 0, &box);
   pipe_resource_reference(&tmp, NULL);
   return true;
}

/** Decode one layer region of the native resource into the shadow. */
""")
edit(T, """   const unsigned bw = util_format_get_blockwidth(native->format);
   const unsigned bh = util_format_get_blockheight(native->format);
   struct pipe_transfer *src_t, *dst_t;""", """   if (astc_decode_fp16_compute(st, native, level, layer, x, y, w, h,
                                shadow->res))
      return true;

   /* No compute: decode on the CPU. */
   const unsigned bw = util_format_get_blockwidth(native->format);
   const unsigned bh = util_format_get_blockheight(native->format);
   struct pipe_transfer *src_t, *dst_t;""")
V = 'gallium/drivers/v3d/v3dx_state.c'
edit(V, '''        for (i = 0; i < nr; i++) {
                if (views[i])
                        new_nr = i + 1;
                pipe_sampler_view_reference(&stage_tex->textures[i], views[i]);''', '''        for (i = 0; i < nr; i++) {
                /* views may be NULL: unbind (as st's compute helpers do). */
                struct pipe_sampler_view *view = views ? views[i] : NULL;
                if (view)
                        new_nr = i + 1;
                pipe_sampler_view_reference(&stage_tex->textures[i], view);''')
print('ok')
