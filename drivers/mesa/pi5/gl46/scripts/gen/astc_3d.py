import sys
M = sys.argv[1] + "/src/mesa/"
def edit(path, old, new, count=1):
    p = M + path; s = open(p).read()
    if s.count(old) != count: sys.exit(f"{path}: anchor x{s.count(old)}: {old[:70]!r}")
    open(p, "w").write(s.replace(old, new))

# core: a slice of 3D-block data is a slab of block-depth texel slices
edit("main/texstore.c", """   src = (const GLubyte *) data + store.SkipBytes;

   for (slice = 0; slice < store.CopySlices; slice++) {
      /* Map dest texture buffer */
      st_MapTextureImage(ctx, texImage, slice + zoffset,""", """   src = (const GLubyte *) data + store.SkipBytes;

   /* With 3D blocks (ASTC 3x3x3 ...) a copied slice is one slab of blocks,
    * block-depth texel slices deep. */
   GLuint bw, bh, bd;
   _mesa_get_format_block_size_3d(texImage->TexFormat, &bw, &bh, &bd);

   for (slice = 0; slice < store.CopySlices; slice++) {
      /* Map dest texture buffer */
      st_MapTextureImage(ctx, texImage, zoffset + slice * bd,""")
edit("main/texstore.c", """         st_UnmapTextureImage(ctx, texImage, slice + zoffset);

         /* advance to next slice */""", """         st_UnmapTextureImage(ctx, texImage, zoffset + slice * bd);

         /* advance to next slice */""")
p = M + "main/texgetimage.c"; s = open(p).read()
i = s.index("\nget_compressed_texsubimage_sw(")
a = s.index("   for (slice = 0; slice < store.CopySlices; slice++) {", i)
s = s[:a] + """   /* With 3D blocks a copied slice is one slab of block-depth texel slices. */
   GLuint bw, bh, bd;
   _mesa_get_format_block_size_3d(texImage->TexFormat, &bw, &bh, &bd);

""" + s[a:]
b = s.index("      st_MapTextureImage(ctx, texImage, zoffset + slice,", a)
s = s[:b] + "      st_MapTextureImage(ctx, texImage, zoffset + slice * bd," + s[b + len("      st_MapTextureImage(ctx, texImage, zoffset + slice,"):]
c = s.index("         st_UnmapTextureImage(ctx, texImage, zoffset + slice);", b)
s = s[:c] + "         st_UnmapTextureImage(ctx, texImage, zoffset + slice * bd);" + s[c + len("         st_UnmapTextureImage(ctx, texImage, zoffset + slice);"):]
open(p, "w").write(s)

# st: context flag, extension, predicates, format, map, unmap
edit("state_tracker/st_context.h", """   bool astc_hdr_cpu;
""", """   bool astc_hdr_cpu;
   /** OES_texture_compression_astc 3D blocks through the CPU decoder */
   bool astc_3d_cpu;
""")
edit("state_tracker/st_context.c", """   st->astc_hdr_cpu = ctx->Extensions.KHR_texture_compression_astc_hdr &&
      !screen->is_format_supported(screen, PIPE_FORMAT_ASTC_4x4_FLOAT,
                                   PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW);
""", """   st->astc_hdr_cpu = ctx->Extensions.KHR_texture_compression_astc_hdr &&
      !screen->is_format_supported(screen, PIPE_FORMAT_ASTC_4x4_FLOAT,
                                   PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW);
   st->astc_3d_cpu = ctx->Extensions.OES_texture_compression_astc &&
      !screen->is_format_supported(screen, PIPE_FORMAT_ASTC_3x3x3,
                                   PIPE_TEXTURE_3D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW);
""")
edit("state_tracker/st_extensions.c", """      extensions->KHR_texture_compression_astc_hdr = GL_TRUE;
   if (options->allow_compressed_fallback)""", """      extensions->KHR_texture_compression_astc_hdr = GL_TRUE;
   /* OES_texture_compression_astc (3D blocks, HDR profile) on the same CPU
    * decoder unless the driver samples 3D ASTC: decoded on upload to RGBA16F
    * (linear formats) or RGBA8 sRGB (sRGB formats). */
   if (extensions->KHR_texture_compression_astc_hdr &&
       screen->is_format_supported(screen, PIPE_FORMAT_R16G16B16A16_FLOAT,
                                   PIPE_TEXTURE_3D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW) &&
       screen->is_format_supported(screen, PIPE_FORMAT_R8G8B8A8_SRGB,
                                   PIPE_TEXTURE_3D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW))
      extensions->OES_texture_compression_astc = GL_TRUE;
   if (options->allow_compressed_fallback)""")
edit("state_tracker/st_texture.h", """enum pipe_format
st_astc_ldr_pipe_format(mesa_format format);
""", """enum pipe_format
st_astc_ldr_pipe_format(mesa_format format);

bool
st_astc_3d_format(mesa_format format);
""")
C = "state_tracker/st_cb_texture.c"
edit(C, """bool
st_compressed_format_fallback(struct st_context *st, mesa_format format)
{""", """/** Is this a 3D-block ASTC format (OES_texture_compression_astc)? */
bool
st_astc_3d_format(mesa_format format)
{
   return _mesa_get_format_layout(format) == MESA_FORMAT_LAYOUT_ASTC &&
          util_format_get_blockdepth((enum pipe_format)format) > 1;
}

bool
st_compressed_format_fallback(struct st_context *st, mesa_format format)
{""")
edit(C, """      return st_astc_format_fallback(st, format);
   default:
      return false;""", """      if (st_astc_3d_format(format))
         return st->astc_3d_cpu;
      return st_astc_format_fallback(st, format);
   default:
      return false;""")
edit(C, """      unsigned blk_w, blk_h;
      _mesa_get_format_block_size(texImage->TexFormat, &blk_w, &blk_h);

      unsigned y_blocks = DIV_ROUND_UP(texImage->Height2, blk_h);""", """      unsigned blk_w, blk_h, blk_d;
      _mesa_get_format_block_size_3d(texImage->TexFormat, &blk_w, &blk_h,
                                     &blk_d);

      unsigned y_blocks = DIV_ROUND_UP(texImage->Height2, blk_h);""")
edit(C, """         ((size_t)z * y_blocks + (y / blk_h)) * stride +""", """         ((size_t)(z / blk_d) * y_blocks + (y / blk_h)) * stride +""")
edit(C, """         /* Toggle logging for the different unmap paths. */
         const bool log_unmap_time = false;""", """         if (st_astc_3d_format(texImage->TexFormat)) {
            /* One slab of 3D blocks: decode its block-depth texel slices. */
            unsigned bw, bh, bd;
            _mesa_get_format_block_size_3d(texImage->TexFormat, &bw, &bh, &bd);
            const unsigned nz = MIN2(bd, texImage->Depth - slice);
            const bool srgb = _mesa_is_format_srgb(texImage->TexFormat);
            struct pipe_transfer *transfer;
            GLubyte *map = st_texture_image_map(st, texImage,
                                                PIPE_MAP_WRITE |
                                                PIPE_MAP_DISCARD_RANGE,
                                                itransfer->box.x,
                                                itransfer->box.y, slice,
                                                itransfer->box.width,
                                                itransfer->box.height, nz,
                                                &transfer);
            if (!map ||
                !util_astc_decode(itransfer->temp_data, itransfer->temp_stride,
                                  0, itransfer->box.width,
                                  itransfer->box.height, nz, bw, bh, bd,
                                  srgb, !srgb, map, transfer->stride,
                                  transfer->layer_stride))
               _mesa_error(ctx, GL_OUT_OF_MEMORY, "ASTC 3D decode");
            if (map)
               st_texture_image_unmap(st, texImage, slice);
            memset(&itransfer->box, 0, sizeof(struct pipe_box));
            itransfer->temp_data = NULL;
            itransfer->temp_stride = 0;
            return;
         }

         /* Toggle logging for the different unmap paths. */
         const bool log_unmap_time = false;""")
edit("state_tracker/st_format.c", """   if (st_astc_format_fallback(st, mesaFormat)) {
      const bool is_5x5""", """   if (st->astc_3d_cpu && st_astc_3d_format(mesaFormat))
      return _mesa_is_format_srgb(mesaFormat) ? PIPE_FORMAT_R8G8B8A8_SRGB :
                                                PIPE_FORMAT_R16G16B16A16_FLOAT;

   if (st_astc_format_fallback(st, mesaFormat)) {
      const bool is_5x5""")
print("3d edits ok")
