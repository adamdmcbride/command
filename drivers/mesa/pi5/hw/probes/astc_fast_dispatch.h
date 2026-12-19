/* Command hw lane: Vulkan (v3dv) interface of the one-pass ASTC decoder, COMMAND_ASTC_FAST.
 * The interface header is C-compatible because v3dv is C; it holds no logic beyond the dispatch math.
 *
 * SPIR-V: compile astc_decoder_fast.glsl with its "%s" line removed (GL hosts fill it with defines):
 *   glslangValidator -V --target-env vulkan1.1 -S comp -x -DCOMMAND_ASTC_FAST                    -> 2D blocks
 *   glslangValidator -V --target-env vulkan1.1 -S comp -x -DCOMMAND_ASTC_FAST -DCOMMAND_ASTC_3D  -> 3D blocks
 * (glslang defines VULKAN itself; -x writes the words as text for #include, like Mesa's astc_spv.h).
 *
 * Descriptor set 0 is the same as vk_texcompress_astc's ds_layout, so v3dv can reuse its LUT buffer,
 * buffer views and set/pipeline layouts (vk_texcompress_astc_init) and only create its own pipelines:
 *   0 storage image   dst: 2D-array view (2D images) or 3D view, format R16G16B16A16_UINT for FP16
 *                     output (the bits of the RGBA16F emulation plane) or R8G8B8A8_UINT for 8-bit
 *   1 sampled image   src: R32G32B32A32_UINT view of the ASTC image (one texel per block)
 *   2..6 texel buffers LUTs (RemainingBitsToEndpointQuantizer, EndpointUnquantize, WeightQuantizer,
 *                     WeightUnquantize, TritQuintDecode), as in vk_texcompress_astc
 *   7 texel buffer    the format's partition table (2D formats); 3D formats use the hash, bind any view
 * Push constants (20 bytes, std430): ivec2 texel_blk_start (first block x,y of the region),
 *   ivec2 texel_end (region end in texels, exclusive), bool is_3Dimage. Same as upstream.
 */
#ifndef COMMAND_ASTC_FAST_DISPATCH_H
#define COMMAND_ASTC_FAST_DISPATCH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Specialization constant IDs. */
enum {
   ASTC_FAST_SPEC_BW = 0,
   ASTC_FAST_SPEC_BH = 1,
   ASTC_FAST_SPEC_DECODE_8BIT = 2, /* bool: 0 = FP16 bits (HDR-capable), 1 = UNORM8 */
   ASTC_FAST_SPEC_BD = 3,          /* block depth, 1 for 2D formats */
   ASTC_FAST_SPEC_PACK = 4,        /* texels per lane at least: 1 or 2 */
};

#define ASTC_FAST_WORKGROUP_SIZE 64
#define ASTC_FAST_MAX_BLOCKS_PER_GROUP 8

/* Blocks one 64-lane workgroup decodes; must match BPW in the shader. */
static inline uint32_t
astc_fast_blocks_per_group(uint32_t bw, uint32_t bh, uint32_t bd, uint32_t pack)
{
   const uint32_t q = (ASTC_FAST_WORKGROUP_SIZE * pack) / (bw * bh * bd);
   return q < 1 ? 1 : (q > ASTC_FAST_MAX_BLOCKS_PER_GROUP ? ASTC_FAST_MAX_BLOCKS_PER_GROUP : q);
}

/* vkCmdDispatchBase arguments for a region (offset in texels, block aligned at its start as Vulkan
 * requires; extent in texels; layers = array layers for 2D images, ignored for 3D). Push constants:
 * texel_blk_start = (offset_x / bw, offset_y / bh), texel_end = (offset_x + width, offset_y + height). */
struct astc_fast_dispatch {
   uint32_t base_z;
   uint32_t groups_x, groups_y, groups_z;
};

static inline struct astc_fast_dispatch
astc_fast_dispatch_region(uint32_t bw, uint32_t bh, uint32_t bd, uint32_t pack, int is_3d,
                          uint32_t offset_z_or_layer, uint32_t width, uint32_t height,
                          uint32_t depth_or_layers)
{
   const uint32_t bpg = astc_fast_blocks_per_group(bw, bh, bd, pack);
   const uint32_t nbx = (width + bw - 1) / bw, nby = (height + bh - 1) / bh;
   struct astc_fast_dispatch d;
   d.groups_x = (nbx + bpg - 1) / bpg;
   d.groups_y = nby;
   if (is_3d) {
      d.base_z = offset_z_or_layer / bd;
      d.groups_z = (depth_or_layers + bd - 1) / bd;
   } else {
      d.base_z = offset_z_or_layer;
      d.groups_z = depth_or_layers;
   }
   return d;
}

#ifdef __cplusplus
}
#endif

#endif
