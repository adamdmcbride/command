#!/usr/bin/env python3
"""0067: EXT_texture_compression_astc_decode_mode through st, decoded on the GPU.

Replaces 0052 (a CPU decode inside v3d). Run on a tree with the series through 0066
(without 0052). The TMU decodes ASTC at FP16 precision only; a unorm8 decode-mode view
reads an RGBA8 decode that the ASTC compute decoder (astc_decoder.glsl, 8-bit mode,
endpoints expanded as (C << 8) | 0x80) writes. It sits in the shared st_astc_shadow,
so a texture and its views see the same decode. Every edit is anchored on exact text
and asserted to match once.
"""
import sys

root = sys.argv[1] + '/src/mesa/'


def edit(path, old, new, count=1):
    p = root + path
    s = open(p).read()
    n = s.count(old)
    assert n == count, (path, n, old[:80])
    s = s.replace(old, new)
    open(p, 'w').write(s)


# --- the switch -------------------------------------------------------------------
edit('state_tracker/st_context.h', '''   bool astc_hdr_cpu;
''', '''   bool astc_hdr_cpu;
   /** EXT_texture_compression_astc_decode_mode through an RGBA8 decode */
   bool astc_unorm8;
''')
edit('state_tracker/st_context.c', '''      !screen->is_format_supported(screen, PIPE_FORMAT_ASTC_4x4_FLOAT,
                                   PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW);
''', '''      !screen->is_format_supported(screen, PIPE_FORMAT_ASTC_4x4_FLOAT,
                                   PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW);
   st->astc_unorm8 = ctx->Extensions.EXT_texture_compression_astc_decode_mode &&
                     !screen->caps.astc_decode_mode;
''')
edit('state_tracker/st_extensions.c', '''      extensions->KHR_texture_compression_astc_hdr = GL_TRUE;
''', '''      extensions->KHR_texture_compression_astc_hdr = GL_TRUE;
   /* Decode-mode views when the driver decodes ASTC at FP16 only: unorm8
    * views read an RGBA8 decode (st_astc_shadow in st_texture.h). */
   if (!extensions->EXT_texture_compression_astc_decode_mode &&
       extensions->KHR_texture_compression_astc_ldr &&
       screen->is_format_supported(screen, PIPE_FORMAT_R8G8B8A8_UNORM,
                                   PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW))
      extensions->EXT_texture_compression_astc_decode_mode = GL_TRUE;
''')

# --- st_texture.h: the RGBA8 decode in the shared shadow ----------------------------
edit('state_tracker/st_texture.h', '''   /** The resource res decodes (not referenced; compared only). */
   const struct pipe_resource *native;
};
''', '''   /** The resource res decodes (not referenced; compared only). */
   const struct pipe_resource *native;
   /**
    * EXT_texture_compression_astc_decode_mode (st->astc_unorm8): the RGBA8
    * decode that views with GL_RGBA8 decode precision read, or NULL; the
    * resource it decodes; set when the data changed after it was decoded.
    */
   struct pipe_resource *unorm8;
   const struct pipe_resource *unorm8_native;
   bool unorm8_stale;
};
''')
edit('state_tracker/st_texture.h', '''st_astc_shadow_active(const struct gl_texture_object *texObj)
{
   return texObj->astc_shadow && texObj->astc_shadow->res &&
          texObj->pt && texObj->astc_shadow->native == texObj->pt;
}
''', '''st_astc_shadow_active(const struct gl_texture_object *texObj)
{
   return texObj->astc_shadow && texObj->astc_shadow->res &&
          texObj->pt && texObj->astc_shadow->native == texObj->pt;
}

/** Does sampling this object read the RGBA8 decode? */
static inline bool
st_astc_unorm8_active(const struct gl_texture_object *texObj)
{
   return texObj->AstcDecodePrecision == GL_RGBA8 && texObj->astc_shadow &&
          texObj->astc_shadow->unorm8 && texObj->pt &&
          texObj->astc_shadow->unorm8_native == texObj->pt;
}

/** Must writes to this object keep a decode in step? */
static inline bool
st_astc_shadow_tracked(const struct gl_texture_object *texObj)
{
   return texObj->astc_shadow &&
          (texObj->astc_shadow->hdr || texObj->astc_shadow->unorm8);
}
''')

# --- st_astc_hdr.cpp ----------------------------------------------------------------
C = 'state_tracker/st_astc_hdr.cpp'
edit(C, ''' * KHR_texture_compression_astc_hdr on drivers that sample only LDR ASTC: the
 * RGBA16F decode that linear sampling of HDR data reads (see struct
 * st_astc_shadow in st_texture.h).''', ''' * KHR_texture_compression_astc_hdr on drivers that sample only LDR ASTC: the
 * RGBA16F decode that linear sampling of HDR data reads; and
 * EXT_texture_compression_astc_decode_mode on drivers that decode ASTC at
 * FP16 only: the RGBA8 decode that unorm8 views read (see struct
 * st_astc_shadow in st_texture.h). Both are decoded on the GPU.''')
edit(C, '#include "util/texcompress_astc_full.h"\n',
     '#include "util/texcompress_astc_full.h"\n#include "util/texcompress_astc.h"\n')
edit(C, '''      pipe_resource_reference(&(*ptr)->res, NULL);
      free(*ptr);''', '''      pipe_resource_reference(&(*ptr)->res, NULL);
      pipe_resource_reference(&(*ptr)->unorm8, NULL);
      free(*ptr);''')
edit(C, '''   return st->astc_hdr_cpu && img && img->pt &&
          _mesa_is_format_astc_2d(img->TexFormat);''', '''   return (st->astc_hdr_cpu || st->astc_unorm8) && img && img->pt &&
          _mesa_is_format_astc_2d(img->TexFormat);''')

# The compute decode, for both precisions.
edit(C, '''/** Decode a block-aligned region of one level and layer on the GPU, into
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
   struct gl_program *prog = st_astc_decoder_program(st, src->format, true);''',
     '''/** Decode a block-aligned region of one level and layer on the GPU, into
 * the same place of the RGBA16F (fp16) or RGBA8 decode. False when compute
 * is missing. */
static bool
astc_decode_compute(struct st_context *st, struct pipe_resource *src,
                    unsigned level, unsigned layer, unsigned x, unsigned y,
                    unsigned w, unsigned h, struct pipe_resource *dst,
                    bool fp16)
{
   struct pipe_screen *screen = st->screen;
   struct pipe_context *pipe = st->pipe;
   /* The decoder writes the bits through an unsigned image view. */
   const enum pipe_format bits = fp16 ? PIPE_FORMAT_R16G16B16A16_UINT :
                                        PIPE_FORMAT_R8G8B8A8_UINT;
   if (!screen->is_format_supported(screen, bits, PIPE_TEXTURE_2D, 0, 0,
                                    PIPE_BIND_SHADER_IMAGE))
      return false;
   struct gl_program *prog = st_astc_decoder_program(st, src->format, fp16);''')
edit(C, '''      st_texture_create(st, PIPE_TEXTURE_2D, PIPE_FORMAT_R16G16B16A16_FLOAT,
                        0, w, h, 1, 1, 0, 0,
                        PIPE_BIND_SHADER_IMAGE | PIPE_BIND_SAMPLER_VIEW,''',
     '''      st_texture_create(st, PIPE_TEXTURE_2D, dst->format, 0, w, h, 1, 1, 0, 0,
                        PIPE_BIND_SHADER_IMAGE | PIPE_BIND_SAMPLER_VIEW,''')
edit(C, '''   image.format = PIPE_FORMAT_R16G16B16A16_UINT;''',
     '''   image.format = bits;''')
edit(C, '''   if (astc_decode_fp16_compute(st, native, level, layer, x, y, w, h,
                                shadow->res))
      return true;''', '''   if (astc_decode_compute(st, native, level, layer, x, y, w, h,
                           shadow->res, true))
      return true;''')

# Writes mark the RGBA8 decode stale; it is decoded again at the next sample.
edit(C, '''   struct gl_texture_object *obj = img->TexObject;
   if (!obj->astc_shadow) {
      if (!hdr)
         return;''', '''   struct gl_texture_object *obj = img->TexObject;
   if (obj->astc_shadow)
      obj->astc_shadow->unorm8_stale = true;
   if (!obj->astc_shadow) {
      if (!hdr)
         return;''')

# The RGBA8 build, and validation of both decodes.
edit(C, '''/**
 * Before sampling: for linear sampling, build the shadow if its data has HDR
 * blocks and it does not decode the current resource, and drop sampler views made for another
 * shadow (one built through a view, or a rebuild).
 */
void
st_astc_shadow_validate(struct st_context *st,
                        struct gl_texture_object *texObj, bool srgb_skip_decode)
{
   struct st_astc_shadow *shadow = texObj->astc_shadow;
   /* Only linear sampling reads the decode. A view shares its origin's
    * resource, so either can build it. */
   const bool linear = srgb_skip_decode ||
      !_mesa_is_format_srgb(_mesa_base_tex_image(texObj)->TexFormat);
   if (linear && shadow->hdr && texObj->pt && shadow->native != texObj->pt &&
       util_format_is_compressed(texObj->pt->format))
      astc_shadow_build(st, texObj);''', '''/** Decode one level and layer of the native resource to RGBA8. */
static bool
astc_unorm8_decode(struct st_context *st, struct pipe_resource *native,
                   struct pipe_resource *dst, unsigned level, unsigned layer)
{
   const unsigned w = u_minify(native->width0, level);
   const unsigned h = u_minify(native->height0, level);
   if (astc_decode_compute(st, native, level, layer, 0, 0, w, h, dst, false))
      return true;

   /* No compute: decode on the CPU (Mesa's LDR decoder decodes to unorm8 as
    * the ASTC decode_unorm8 mode defines it). */
   struct pipe_transfer *src_t, *dst_t;
   const uint8_t *src = (const uint8_t *)
      pipe_texture_map(st->pipe, native, level, layer, PIPE_MAP_READ,
                       0, 0, w, h, &src_t);
   if (!src)
      return false;
   uint8_t *out = (uint8_t *)
      pipe_texture_map(st->pipe, dst, level, layer,
                       PIPE_MAP_WRITE | PIPE_MAP_DISCARD_RANGE,
                       0, 0, w, h, &dst_t);
   if (out) {
      _mesa_unpack_astc_2d_ldr(out, dst_t->stride, src, src_t->stride, w, h,
                               native->format);
      pipe_texture_unmap(st->pipe, dst_t);
   }
   pipe_texture_unmap(st->pipe, src_t);
   return out != NULL;
}

/** (Re)decode the RGBA8 decode of a texture object's resource. */
static void
astc_unorm8_build(struct st_context *st, struct gl_texture_object *texObj)
{
   struct st_astc_shadow *shadow = texObj->astc_shadow;
   struct pipe_resource *native = texObj->pt;
   if (!shadow->unorm8 || shadow->unorm8_native != native) {
      struct pipe_resource *res =
         st_texture_create(st, native->target, PIPE_FORMAT_R8G8B8A8_UNORM,
                           native->last_level, native->width0,
                           native->height0, native->depth0,
                           native->array_size, native->nr_samples, 0,
                           PIPE_BIND_SAMPLER_VIEW, false,
                           PIPE_COMPRESSION_FIXED_RATE_NONE);
      if (!res) {
         _mesa_error(st->ctx, GL_OUT_OF_MEMORY, "ASTC unorm8 decode");
         return;
      }
      pipe_resource_reference(&shadow->unorm8, res);
      pipe_resource_reference(&res, NULL);
      shadow->unorm8_native = native;
      shadow->serial++; /* views of the old decode are dropped */
      _mesa_perf_debug(st->ctx, MESA_DEBUG_SEVERITY_LOW,
                       "ASTC texture %u: unorm8 decode-mode views read an "
                       "RGBA8 decode", texObj->Name);
   }
   shadow->unorm8_stale = false;

   for (unsigned l = 0; l <= native->last_level; l++) {
      for (unsigned z = 0; z < native->array_size; z++) {
         if (!astc_unorm8_decode(st, native, shadow->unorm8, l, z))
            _mesa_error(st->ctx, GL_OUT_OF_MEMORY, "ASTC unorm8 decode");
      }
   }
}

/**
 * Before sampling: for linear sampling, build the RGBA16F decode if the data
 * has HDR blocks and it does not decode the current resource; for a unorm8
 * decode-mode view, bring the RGBA8 decode up to date; and drop sampler
 * views made for another decode (one built through a view, or a rebuild).
 */
void
st_astc_shadow_validate(struct st_context *st,
                        struct gl_texture_object *texObj, bool srgb_skip_decode)
{
   /* Only linear sampling reads a decode. A view shares its origin's
    * resource, so either can build it. */
   const bool linear = srgb_skip_decode ||
      !_mesa_is_format_srgb(_mesa_base_tex_image(texObj)->TexFormat);
   const bool native_astc = texObj->pt &&
      util_format_description(texObj->pt->format)->layout ==
         UTIL_FORMAT_LAYOUT_ASTC;
   const bool unorm8 = st->astc_unorm8 && linear && native_astc &&
      texObj->AstcDecodePrecision == GL_RGBA8 &&
      _mesa_is_format_astc_2d(_mesa_base_tex_image(texObj)->TexFormat);
   if (unorm8 && !texObj->astc_shadow) {
      texObj->astc_shadow = CALLOC_STRUCT(st_astc_shadow);
      if (!texObj->astc_shadow) {
         _mesa_error(st->ctx, GL_OUT_OF_MEMORY, "ASTC unorm8 decode");
         return;
      }
      texObj->astc_shadow->refcount = 1;
   }
   struct st_astc_shadow *shadow = texObj->astc_shadow;
   if (!shadow)
      return;
   if (unorm8 && (!shadow->unorm8 || shadow->unorm8_native != texObj->pt ||
                  shadow->unorm8_stale))
      astc_unorm8_build(st, texObj);
   if (linear && shadow->hdr && native_astc && shadow->native != texObj->pt)
      astc_shadow_build(st, texObj);''')

# --- st_sampler_view.c --------------------------------------------------------------
S = 'state_tracker/st_sampler_view.c'
edit(S, '''   if (texObj->astc_shadow)
      st_astc_shadow_validate(st, texObj, srgb_skip_decode);''', '''   if (texObj->astc_shadow ||
       (st->astc_unorm8 && texObj->AstcDecodePrecision == GL_RGBA8))
      st_astc_shadow_validate(st, texObj, srgb_skip_decode);''')
edit(S, '''   /* Linear sampling of ASTC data with HDR blocks reads the RGBA16F
    * decode; sRGB sampling stays on the native LDR resource. */
   if (st_astc_shadow_active(texObj) &&''', '''   /* A unorm8 decode-mode view of ASTC data reads the RGBA8 decode. */
   if (st_astc_unorm8_active(texObj) &&
       util_format_description(format)->layout == UTIL_FORMAT_LAYOUT_ASTC &&
       !util_format_is_srgb(format))
      return PIPE_FORMAT_R8G8B8A8_UNORM;
   /* Linear sampling of ASTC data with HDR blocks reads the RGBA16F
    * decode; sRGB sampling stays on the native LDR resource. */
   if (st_astc_shadow_active(texObj) &&''')
edit(S, '''      res = texObj->astc_shadow->res;
   return st->pipe->create_sampler_view(st->pipe, res, &templ);''', '''      res = texObj->astc_shadow->res;
   else if (format == PIPE_FORMAT_R8G8B8A8_UNORM &&
            st_astc_unorm8_active(texObj))
      res = texObj->astc_shadow->unorm8;
   return st->pipe->create_sampler_view(st->pipe, res, &templ);''')
edit(S, '''      assert(texObj->pt == view->texture ||
             (st_astc_shadow_active(texObj) &&
              texObj->astc_shadow->res == view->texture));''', '''      assert(texObj->pt == view->texture ||
             (st_astc_shadow_active(texObj) &&
              texObj->astc_shadow->res == view->texture) ||
             (st_astc_unorm8_active(texObj) &&
              texObj->astc_shadow->unorm8 == view->texture));''')

# --- the write hooks ----------------------------------------------------------------
edit('state_tracker/st_cb_copyimage.c', '''   const bool tracked = dst_obj->astc_shadow && dst_obj->astc_shadow->hdr;''',
     '''   const bool tracked = st_astc_shadow_tracked(dst_obj);''')
edit('state_tracker/st_cb_texture.c', '''   if (st->astc_hdr_cpu && _mesa_is_format_astc_2d(image->TexFormat)) {''',
     '''   if ((st->astc_hdr_cpu || st->astc_unorm8) &&
       _mesa_is_format_astc_2d(image->TexFormat)) {''')
edit('state_tracker/st_cb_texture.c', '''   /* A 2D ASTC texture and its views share one shadow, created here so
    * that HDR data written through any of them is seen by all of them. */''',
     '''   /* A 2D ASTC texture and its views share one shadow, created here so
    * that data written through any of them is seen by all of them. */''')

# --- The decoder's unorm8 mode for decode-mode views ---------------------------------
# Granite's 8-bit mode expands every LDR endpoint as sRGB does ((C << 8) | 0x80),
# which Mesa's RGBA8 transcode keeps. decode_unorm8 of linear data (astcenc, ARM's
# reference) replicates the endpoints (C * 257) and keeps the top 8 bits of the
# interpolation: a COMMAND_ASTC_UNORM8 variant does that.
G = root.replace('/src/mesa/', '/src/') + 'compiler/glsl/astc_decoder.glsl'
g = open(G).read()
old = """        ep0 = (ep0 << 8) | ivec4(0x80);
        ep1 = (ep1 << 8) | ivec4(0x80);
"""
assert g.count(old) == 1
g = g.replace(old, """#ifdef COMMAND_ASTC_UNORM8
        /* Command: decode_unorm8 of linear LDR data replicates the
         * endpoints, as astcenc does. */
        ep0 *= 0x101;
        ep1 *= 0x101;
#else
        ep0 = (ep0 << 8) | ivec4(0x80);
        ep1 = (ep1 << 8) | ivec4(0x80);
#endif
""")
open(G, 'w').write(g)
edit('state_tracker/st_texcompress_compute.c', """   COMMAND_PROGRAM_ASTC_FP16_12x12 = COMMAND_PROGRAM_ASTC_FP16_4x4 + 13,
""", """   COMMAND_PROGRAM_ASTC_FP16_12x12 = COMMAND_PROGRAM_ASTC_FP16_4x4 + 13,
   COMMAND_PROGRAM_ASTC_U8_4x4,
   COMMAND_PROGRAM_ASTC_U8_12x12 = COMMAND_PROGRAM_ASTC_U8_4x4 + 13,
""")
edit('state_tracker/st_texcompress_compute.c', """      get_compute_program(st, COMPUTE_PROGRAM_ASTC_4x4 + i, astc_source,
                          bw, bh, "");
   return prog""", """      get_compute_program(st, COMMAND_PROGRAM_ASTC_U8_4x4 + i, astc_source,
                          bw, bh, "#define COMMAND_ASTC_UNORM8 1");
   return prog""")
edit('state_tracker/st_texcompress_compute.h', """ * a format, writing FP16 bits (fp16, for an rgba16ui image view of RGBA16F)
 * or RGBA8,""", """ * a format, writing FP16 bits (fp16, for an rgba16ui image view of RGBA16F)
 * or decode_unorm8 RGBA8 (linear LDR, endpoints replicated),""")
print('unorm8 decoder ok')
print('unorm8 ok')
