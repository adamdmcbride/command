#!/usr/bin/env python3
"""0061 v2: KHR_texture_compression_astc_hdr on drivers that sample only LDR ASTC.

Run on a tree with Pi5-next and the series through 0060 applied. Every edit is
anchored on exact text and asserted to match once.
"""
import sys

root = sys.argv[1] + '/src/'


def edit(path, old, new, count=1):
    p = root + path
    s = open(p).read()
    n = s.count(old)
    assert n == count, (path, n, old[:80])
    s = s.replace(old, new)
    open(p, 'w').write(s)


# --- mtypes.h: the shared shadow -------------------------------------------
edit('mesa/main/mtypes.h', '''    bool needs_validation;

''', '''    bool needs_validation;

    /**
     * st: the RGBA16F decode that a 2D ASTC texture and all its views share
     * when the driver samples only LDR ASTC (struct st_astc_shadow), and the
     * shadow serial this object's sampler views were made for.
     */
    struct st_astc_shadow *astc_shadow;
    unsigned astc_shadow_serial;

''')

# --- texobj.c: drop the reference with the object ----------------------------
edit('mesa/main/texobj.c', '''   pipe_resource_reference(&texObj->pt, NULL);
   st_delete_texture_sampler_views(ctx->st, texObj);
   simple_mtx_destroy(&texObj->validate_mutex);
''', '''   pipe_resource_reference(&texObj->pt, NULL);
   st_delete_texture_sampler_views(ctx->st, texObj);
   st_astc_shadow_reference(&texObj->astc_shadow, NULL);
   simple_mtx_destroy(&texObj->validate_mutex);
''')
edit('mesa/main/texobj.c', '#include "state_tracker/st_sampler_view.h"\n',
     '#include "state_tracker/st_sampler_view.h"\n#include "state_tracker/st_texture.h"\n')

# --- st_context: the switch ------------------------------------------------------
edit('mesa/state_tracker/st_context.h', '''   bool has_astc_5x5_ldr;
''', '''   bool has_astc_5x5_ldr;
   /** KHR_texture_compression_astc_hdr through an RGBA16F shadow (st_texture.h) */
   bool astc_hdr_cpu;
''')
edit('mesa/state_tracker/st_context.c', '''   st_init_extensions(screen, &ctx->Const,
                      &ctx->Extensions, &st->options, ctx->API);
''', '''   st_init_extensions(screen, &ctx->Const,
                      &ctx->Extensions, &st->options, ctx->API);
   st->astc_hdr_cpu = ctx->Extensions.KHR_texture_compression_astc_hdr &&
      !screen->is_format_supported(screen, PIPE_FORMAT_ASTC_4x4_FLOAT,
                                   PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW);
''')
edit('mesa/state_tracker/st_extensions.c', '''   init_format_extensions(screen, extensions, texture_mapping,
                          ARRAY_SIZE(texture_mapping), PIPE_TEXTURE_2D,
                          PIPE_BIND_SAMPLER_VIEW);
''', '''   init_format_extensions(screen, extensions, texture_mapping,
                          ARRAY_SIZE(texture_mapping), PIPE_TEXTURE_2D,
                          PIPE_BIND_SAMPLER_VIEW);
   /* Full-profile ASTC when the driver samples only LDR ASTC: the blocks
    * stay in the native LDR resource, and linear sampling of data with HDR
    * blocks reads an RGBA16F shadow (st_astc_shadow in st_texture.h). */
   if (!extensions->KHR_texture_compression_astc_hdr &&
       extensions->KHR_texture_compression_astc_ldr &&
       screen->is_format_supported(screen, PIPE_FORMAT_R16G16B16A16_FLOAT,
                                   PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW))
      extensions->KHR_texture_compression_astc_hdr = GL_TRUE;
''')

# --- st_format.c: HDR formats are stored in the LDR resource format -------------
edit('mesa/state_tracker/st_format.c', '''   if (st_astc_format_fallback(st, mesaFormat)) {
      const bool is_5x5''', '''   /* With KHR_texture_compression_astc_hdr through st, the full-profile 2D
    * formats keep their blocks in the LDR resource format (st_astc_shadow).
    */
   if (st->astc_hdr_cpu && _mesa_is_format_astc_2d(mesaFormat)) {
      enum pipe_format ldr = st_astc_ldr_pipe_format(mesaFormat);
      if (ldr != PIPE_FORMAT_NONE)
         return ldr;
   }

   if (st_astc_format_fallback(st, mesaFormat)) {
      const bool is_5x5''')

# --- st_texture.h: the shadow interface -------------------------------------------
edit('mesa/state_tracker/st_texture.h', '''bool
st_compressed_format_fallback(struct st_context *st, mesa_format format);
''', '''bool
st_compressed_format_fallback(struct st_context *st, mesa_format format);

/**
 * KHR_texture_compression_astc_hdr on a driver that samples only LDR ASTC
 * (st->astc_hdr_cpu). A 2D ASTC texture keeps its blocks in its native LDR
 * resource, so uploads, PBOs, copies, views and compressed reads all stay on
 * the driver's path and LDR data is sampled by the hardware. Once its data
 * holds an HDR block, linear sampling reads an RGBA16F decode of that
 * resource instead. A texture and its views share one shadow, so data
 * written through any of them is seen by all of them.
 */
struct st_astc_shadow {
   int refcount;
   /** Some data written to the storage has HDR blocks. */
   bool hdr;
   /** Changes whenever res is rebuilt. */
   unsigned serial;
   /** The RGBA16F decode, or NULL. */
   struct pipe_resource *res;
   /** The resource res decodes (not referenced; compared only). */
   const struct pipe_resource *native;
};

enum pipe_format
st_astc_ldr_pipe_format(mesa_format format);

void
st_astc_shadow_reference(struct st_astc_shadow **ptr,
                         struct st_astc_shadow *shadow);

bool
st_astc_shadow_candidate(const struct st_context *st,
                         const struct gl_texture_image *img);

bool
st_astc_region_has_hdr(struct st_context *st, struct gl_texture_image *img,
                       int x, int y, int z, int w, int h, int d);

void
st_astc_shadow_written(struct st_context *st, struct gl_texture_image *img,
                       int x, int y, int z, int w, int h, int d, bool hdr);

void
st_astc_shadow_validate(struct st_context *st,
                        struct gl_texture_object *texObj, bool srgb_skip_decode);

/** Does linear sampling of this texture read its RGBA16F shadow? */
static inline bool
st_astc_shadow_active(const struct gl_texture_object *texObj)
{
   return texObj->astc_shadow && texObj->astc_shadow->res &&
          texObj->pt && texObj->astc_shadow->native == texObj->pt;
}
''')

# --- st_texture.c: the shadow implementation --------------------------------------
edit('mesa/state_tracker/st_texture.c', '''#include "tgsi/tgsi_from_mesa.h"
''', '''#include "tgsi/tgsi_from_mesa.h"
#include "main/errors.h"
#include "main/teximage.h"
#include "util/texcompress_astc_full.h"
''')
edit('mesa/state_tracker/st_texture.c', '''#define DBG if(0) printf
''', '''#define DBG if(0) printf

/** The LDR resource format that holds the blocks of a 2D ASTC format. */
enum pipe_format
st_astc_ldr_pipe_format(mesa_format format)
{
   switch ((enum pipe_format)format) {
#define ASTC(x) \\
   case PIPE_FORMAT_ASTC_##x: \\
   case PIPE_FORMAT_ASTC_##x##_FLOAT: \\
      return PIPE_FORMAT_ASTC_##x; \\
   case PIPE_FORMAT_ASTC_##x##_SRGB: \\
      return PIPE_FORMAT_ASTC_##x##_SRGB;
   ASTC(4x4) ASTC(5x4) ASTC(5x5) ASTC(6x5) ASTC(6x6) ASTC(8x5) ASTC(8x6)
   ASTC(8x8) ASTC(10x5) ASTC(10x6) ASTC(10x8) ASTC(10x10) ASTC(12x10)
   ASTC(12x12)
#undef ASTC
   default:
      return PIPE_FORMAT_NONE;
   }
}

void
st_astc_shadow_reference(struct st_astc_shadow **ptr,
                         struct st_astc_shadow *shadow)
{
   if (*ptr == shadow)
      return;
   if (shadow)
      p_atomic_inc(&shadow->refcount);
   if (*ptr && p_atomic_dec_zero(&(*ptr)->refcount)) {
      pipe_resource_reference(&(*ptr)->res, NULL);
      free(*ptr);
   }
   *ptr = shadow;
}

/** Can writes to this image need the RGBA16F shadow? */
bool
st_astc_shadow_candidate(const struct st_context *st,
                         const struct gl_texture_image *img)
{
   return st->astc_hdr_cpu && img && img->pt &&
          _mesa_is_format_astc_2d(img->TexFormat);
}

/** Resource level and first layer of slice z of an image. */
static void
astc_image_place(struct gl_texture_image *img, int z,
                 unsigned *level, unsigned *layer)
{
   struct gl_texture_object *obj = img->TexObject;
   *level = st_texture_image_resource_level(img);
   *layer = z + img->Face + (obj->Immutable ? obj->Attrib.MinLayer : 0);
}

/** Does a region of the native blocks of an image hold an HDR block? */
bool
st_astc_region_has_hdr(struct st_context *st, struct gl_texture_image *img,
                       int x, int y, int z, int w, int h, int d)
{
   unsigned bw, bh, level, layer;
   _mesa_get_format_block_size(img->TexFormat, &bw, &bh);
   astc_image_place(img, z, &level, &layer);
   for (int s = 0; s < d; s++) {
      struct pipe_transfer *transfer;
      const uint8_t *map =
         pipe_texture_map(st->pipe, img->pt, level, layer + s, PIPE_MAP_READ,
                          x, y, w, h, &transfer);
      if (!map)
         return true; /* unknown: decode to be safe */
      const bool hdr = util_astc_has_hdr(map, transfer->stride, 0,
                                         DIV_ROUND_UP(w, bw),
                                         DIV_ROUND_UP(h, bh), 1, bw, bh, 1);
      pipe_texture_unmap(st->pipe, transfer);
      if (hdr)
         return true;
   }
   return false;
}

/** Decode one layer region of the native resource into the shadow. */
static bool
astc_shadow_decode(struct st_context *st, struct st_astc_shadow *shadow,
                   struct pipe_resource *native, unsigned level,
                   unsigned layer, int x, int y, int w, int h)
{
   const unsigned bw = util_format_get_blockwidth(native->format);
   const unsigned bh = util_format_get_blockheight(native->format);
   struct pipe_transfer *src_t, *dst_t;
   const uint8_t *src =
      pipe_texture_map(st->pipe, native, level, layer, PIPE_MAP_READ,
                       x, y, w, h, &src_t);
   if (!src)
      return false;
   uint8_t *dst =
      pipe_texture_map(st->pipe, shadow->res, level, layer,
                       PIPE_MAP_WRITE | PIPE_MAP_DISCARD_RANGE,
                       x, y, w, h, &dst_t);
   bool ok = dst && util_astc_decode(src, src_t->stride, 0, w, h, 1, bw, bh,
                                     1, false, true, dst, dst_t->stride, 0);
   if (dst)
      pipe_texture_unmap(st->pipe, dst_t);
   pipe_texture_unmap(st->pipe, src_t);
   return ok;
}

/** (Re)build the whole shadow of a texture object's resource. */
static void
astc_shadow_build(struct st_context *st, struct gl_texture_object *texObj)
{
   struct st_astc_shadow *shadow = texObj->astc_shadow;
   struct pipe_resource *native = texObj->pt;
   struct pipe_resource *res =
      st_texture_create(st, native->target, PIPE_FORMAT_R16G16B16A16_FLOAT,
                        native->last_level, native->width0, native->height0,
                        native->depth0, native->array_size, native->nr_samples,
                        0, PIPE_BIND_SAMPLER_VIEW, false,
                        PIPE_COMPRESSION_FIXED_RATE_NONE);
   if (!res) {
      _mesa_error(st->ctx, GL_OUT_OF_MEMORY, "ASTC HDR decode");
      return;
   }
   pipe_resource_reference(&shadow->res, res);
   pipe_resource_reference(&res, NULL);
   shadow->native = native;
   shadow->serial++;

   _mesa_perf_debug(st->ctx, MESA_DEBUG_SEVERITY_LOW,
                    "ASTC texture %u has HDR blocks: sampled from an RGBA16F "
                    "decode", texObj->Name);

   for (unsigned l = 0; l <= native->last_level; l++) {
      for (unsigned z = 0; z < native->array_size; z++) {
         if (!astc_shadow_decode(st, shadow, native, l, z, 0, 0,
                                 u_minify(native->width0, l),
                                 u_minify(native->height0, l)))
            _mesa_error(st->ctx, GL_OUT_OF_MEMORY, "ASTC HDR decode");
      }
   }
}

/**
 * Blocks of an image were written (any path). hdr: the written blocks have
 * an HDR block. Keeps the shadow in step, or marks it for a rebuild when the
 * image is not in the texture object's resource yet.
 */
void
st_astc_shadow_written(struct st_context *st, struct gl_texture_image *img,
                       int x, int y, int z, int w, int h, int d, bool hdr)
{
   struct gl_texture_object *obj = img->TexObject;
   if (!obj->astc_shadow) {
      if (!hdr)
         return;
      obj->astc_shadow = CALLOC_STRUCT(st_astc_shadow);
      if (!obj->astc_shadow) {
         _mesa_error(st->ctx, GL_OUT_OF_MEMORY, "ASTC HDR decode");
         return;
      }
      obj->astc_shadow->refcount = 1;
   }
   struct st_astc_shadow *shadow = obj->astc_shadow;
   shadow->hdr |= hdr;
   if (!shadow->hdr)
      return;
   if (!shadow->res || shadow->native != obj->pt || img->pt != obj->pt) {
      shadow->native = NULL; /* (re)built by st_astc_shadow_validate() */
      return;
   }
   unsigned level, layer;
   astc_image_place(img, z, &level, &layer);
   for (int s = 0; s < d; s++) {
      if (!astc_shadow_decode(st, shadow, obj->pt, level, layer + s,
                              x, y, w, h))
         _mesa_error(st->ctx, GL_OUT_OF_MEMORY, "ASTC HDR decode");
   }
}

/**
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
      astc_shadow_build(st, texObj);
   if (texObj->astc_shadow_serial != shadow->serial) {
      st_texture_release_all_sampler_views(st, texObj);
      texObj->astc_shadow_serial = shadow->serial;
   }
}
''')
edit('mesa/state_tracker/st_texture.c', '#include "st_texture.h"\n',
     '#include "st_texture.h"\n#include "st_sampler_view.h"\n')

# --- st_sampler_view.c: sample the shadow ------------------------------------------
edit('mesa/state_tracker/st_sampler_view.c', '''   /* if resource format matches then YUV wasn't lowered */
   if (format == texObj->pt->format)
      return format;
''', '''   /* Linear sampling of ASTC data with HDR blocks reads the RGBA16F
    * decode; sRGB sampling stays on the native LDR resource. */
   if (st_astc_shadow_active(texObj) &&
       util_format_description(format)->layout == UTIL_FORMAT_LAYOUT_ASTC &&
       !util_format_is_srgb(format))
      return PIPE_FORMAT_R16G16B16A16_FLOAT;

   /* if resource format matches then YUV wasn't lowered */
   if (format == texObj->pt->format)
      return format;
''')
edit('mesa/state_tracker/st_sampler_view.c', '''   return st->pipe->create_sampler_view(st->pipe, texObj->pt, &templ);
}
''', '''   struct pipe_resource *res = texObj->pt;
   if (format == PIPE_FORMAT_R16G16B16A16_FLOAT &&
       st_astc_shadow_active(texObj))
      res = texObj->astc_shadow->res;
   return st->pipe->create_sampler_view(st->pipe, res, &templ);
}
''')
edit('mesa/state_tracker/st_sampler_view.c', '''   if (!ignore_srgb_decode && samp->Attrib.sRGBDecode == GL_SKIP_DECODE_EXT)
      srgb_skip_decode = true;

   enum pipe_format format''', '''   if (!ignore_srgb_decode && samp->Attrib.sRGBDecode == GL_SKIP_DECODE_EXT)
      srgb_skip_decode = true;

   if (texObj->astc_shadow)
      st_astc_shadow_validate(st, texObj, srgb_skip_decode);

   enum pipe_format format''')
edit('mesa/state_tracker/st_sampler_view.c', '''      assert(texObj->pt == view->texture);
''', '''      assert(texObj->pt == view->texture ||
             (st_astc_shadow_active(texObj) &&
              texObj->astc_shadow->res == view->texture));
''')

# --- st_cb_texture.c: watch compressed uploads --------------------------------------
edit('mesa/state_tracker/st_cb_texture.c', '''#include "util/texcompress_astc.h"
''', '''#include "util/texcompress_astc.h"
#include "util/texcompress_astc_full.h"
''')
edit('mesa/state_tracker/st_cb_texture.c', '''void
st_CompressedTexSubImage(struct gl_context *ctx, GLuint dims,
                         struct gl_texture_image *texImage,
                         GLint x, GLint y, GLint z,
                         GLsizei w, GLsizei h, GLsizei d,
                         GLenum format, size_t imageSize, const void *data)
{
''', '''/** Does the uploaded data (user memory or PBO) hold an HDR ASTC block? */
static bool
astc_upload_has_hdr(struct gl_context *ctx, GLuint dims,
                    struct gl_texture_image *texImage,
                    GLsizei w, GLsizei h, GLsizei d,
                    size_t imageSize, const void *data)
{
   struct compressed_pixelstore store;
   _mesa_compute_compressed_pixelstore(dims, texImage->TexFormat, w, h, d,
                                       &ctx->Unpack, &store);
   const GLubyte *src = (const GLubyte *)
      _mesa_validate_pbo_compressed_teximage(ctx, dims, imageSize, data,
                                             &ctx->Unpack,
                                             "glCompressedTexSubImage");
   if (!src)
      return false;

   unsigned bw, bh;
   _mesa_get_format_block_size(texImage->TexFormat, &bw, &bh);
   const bool hdr =
      util_astc_has_hdr(src + store.SkipBytes, store.TotalBytesPerRow,
                        (size_t)store.TotalBytesPerRow * store.TotalRowsPerSlice,
                        DIV_ROUND_UP(w, bw), DIV_ROUND_UP(h, bh), d, bw, bh, 1);
   _mesa_unmap_teximage_pbo(ctx, &ctx->Unpack);
   return hdr;
}

static void
compressed_tex_sub_image(struct gl_context *ctx, GLuint dims,
                         struct gl_texture_image *texImage,
                         GLint x, GLint y, GLint z,
                         GLsizei w, GLsizei h, GLsizei d,
                         GLenum format, size_t imageSize, const void *data);

void
st_CompressedTexSubImage(struct gl_context *ctx, GLuint dims,
                         struct gl_texture_image *texImage,
                         GLint x, GLint y, GLint z,
                         GLsizei w, GLsizei h, GLsizei d,
                         GLenum format, size_t imageSize, const void *data)
{
   struct st_context *st = st_context(ctx);

   /* The blocks always go to the native resource. With full-profile ASTC
    * on an LDR-only driver, HDR data is also decoded to the shadow. */
   const bool watch = st_astc_shadow_candidate(st, texImage);
   const bool hdr = watch &&
      astc_upload_has_hdr(ctx, dims, texImage, w, h, d, imageSize, data);

   compressed_tex_sub_image(ctx, dims, texImage, x, y, z, w, h, d, format,
                            imageSize, data);

   if (watch && (hdr || texImage->TexObject->astc_shadow))
      st_astc_shadow_written(st, texImage, x, y, z, w, h, d, hdr);
}

static void
compressed_tex_sub_image(struct gl_context *ctx, GLuint dims,
                         struct gl_texture_image *texImage,
                         GLint x, GLint y, GLint z,
                         GLsizei w, GLsizei h, GLsizei d,
                         GLenum format, size_t imageSize, const void *data)
{
''')
# Views share the origin's shadow; new storage starts without one.
edit('mesa/state_tracker/st_cb_texture.c', '''   texObj->lastLevel = levels - 1;
''', '''   texObj->lastLevel = levels - 1;

   /* New storage holds no data: it starts without an ASTC shadow. */
   st_astc_shadow_reference(&texObj->astc_shadow, NULL);
''')
edit('mesa/state_tracker/st_cb_texture.c', '''   int face;
   int level;

   pipe_resource_reference(&tex->pt, orig->pt);
''', '''   int face;
   int level;

   pipe_resource_reference(&tex->pt, orig->pt);

   /* A 2D ASTC texture and its views share one shadow, created here so
    * that HDR data written through any of them is seen by all of them. */
   if (st->astc_hdr_cpu && _mesa_is_format_astc_2d(image->TexFormat)) {
      if (!orig->astc_shadow) {
         orig->astc_shadow = CALLOC_STRUCT(st_astc_shadow);
         if (orig->astc_shadow)
            orig->astc_shadow->refcount = 1;
      }
      st_astc_shadow_reference(&tex->astc_shadow, orig->astc_shadow);
   }
''')

# --- st_cb_copyimage.c: copies into ASTC ---------------------------------------------
edit('mesa/state_tracker/st_cb_copyimage.c', '''void
st_CopyImageSubData(struct gl_context *ctx,
''', '''/**
 * Can a copy from this source bring HDR ASTC blocks? Every write of ASTC
 * blocks through st is scanned, so an ASTC source whose data never had HDR
 * blocks cannot; raw bits of another format can.
 */
static bool
copy_may_bring_hdr(const struct gl_texture_image *src)
{
   if (!src || !_mesa_is_format_astc_2d(src->TexFormat))
      return true;
   return src->TexObject->astc_shadow && src->TexObject->astc_shadow->hdr;
}

void
st_CopyImageSubData(struct gl_context *ctx,
''')
edit('mesa/state_tracker/st_cb_copyimage.c', '''void
st_CopyImageSubData(struct gl_context *ctx,
                    struct gl_texture_image *src_image,
                    struct gl_renderbuffer *src_renderbuffer,
                    int src_x, int src_y, int src_z,
                    struct gl_texture_image *dst_image,
                    struct gl_renderbuffer *dst_renderbuffer,
                    int dst_x, int dst_y, int dst_z,
                    int src_width, int src_height, int src_depth)
{
''', '''static void
copy_image_sub_data(struct gl_context *ctx,
                    struct gl_texture_image *src_image,
                    struct gl_renderbuffer *src_renderbuffer,
                    int src_x, int src_y, int src_z,
                    struct gl_texture_image *dst_image,
                    struct gl_renderbuffer *dst_renderbuffer,
                    int dst_x, int dst_y, int dst_z,
                    int src_width, int src_height, int src_depth);

void
st_CopyImageSubData(struct gl_context *ctx,
                    struct gl_texture_image *src_image,
                    struct gl_renderbuffer *src_renderbuffer,
                    int src_x, int src_y, int src_z,
                    struct gl_texture_image *dst_image,
                    struct gl_renderbuffer *dst_renderbuffer,
                    int dst_x, int dst_y, int dst_z,
                    int src_width, int src_height, int src_depth)
{
   struct st_context *st = st_context(ctx);

   copy_image_sub_data(ctx, src_image, src_renderbuffer, src_x, src_y, src_z,
                       dst_image, dst_renderbuffer, dst_x, dst_y, dst_z,
                       src_width, src_height, src_depth);

   /* The copy wrote blocks into the native resource. Keep the ASTC shadow
    * in step: scan the copied blocks unless the source cannot hold HDR. */
   if (!st_astc_shadow_candidate(st, dst_image))
      return;
   struct gl_texture_object *dst_obj = dst_image->TexObject;
   const bool tracked = dst_obj->astc_shadow && dst_obj->astc_shadow->hdr;
   if (!tracked && !copy_may_bring_hdr(src_image))
      return;

   unsigned sbw = 1, sbh = 1, dbw, dbh;
   if (src_image)
      _mesa_get_format_block_size(src_image->TexFormat, &sbw, &sbh);
   _mesa_get_format_block_size(dst_image->TexFormat, &dbw, &dbh);
   const int w = MIN2(DIV_ROUND_UP(src_width, sbw) * dbw,
                      dst_image->Width - dst_x);
   const int h = MIN2(DIV_ROUND_UP(src_height, sbh) * dbh,
                      dst_image->Height - dst_y);
   const bool hdr = st_astc_region_has_hdr(st, dst_image, dst_x, dst_y, dst_z,
                                           w, h, src_depth);
   st_astc_shadow_written(st, dst_image, dst_x, dst_y, dst_z, w, h,
                          src_depth, hdr);
}

static void
copy_image_sub_data(struct gl_context *ctx,
                    struct gl_texture_image *src_image,
                    struct gl_renderbuffer *src_renderbuffer,
                    int src_x, int src_y, int src_z,
                    struct gl_texture_image *dst_image,
                    struct gl_renderbuffer *dst_renderbuffer,
                    int dst_x, int dst_y, int dst_z,
                    int src_width, int src_height, int src_depth)
{
''')
print('ok')
