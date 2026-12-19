#!/usr/bin/env python3
"""0069: AMD_depth_clamp_separate on V3D 7.1.

V3D has one Z clip mode for both planes. When only one plane is clamped, hardware Z
clipping goes off and Z is clamped (both planes), and the plane that must still clip
becomes one more clip distance after the shader's own clip and cull distances; V3D
clips user distances in the fragment shader (nir_lower_clip_fs), so the FS key enables
it. The decision and the distance are C++ (broadcom/compiler/v3d_depth_clip.cpp); the
C files only call them. Run on the tree with the series through 0068.
"""
import sys
root = sys.argv[1] + '/src/'


def edit(path, old, new, count=1):
    p = root + path
    s = open(p).read()
    assert s.count(old) == count, (path, s.count(old), old[:80])
    open(p, 'w').write(s.replace(old, new))


def write(path, text):
    open(root + path, 'w').write(text)


write('broadcom/compiler/v3d_depth_clip.h', '''// SPDX-License-Identifier: MIT
// AMD_depth_clamp_separate on V3D: one plane clamped, the other clipped as an extra
// clip distance (see v3d_depth_clip.cpp).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "compiler/nir/nir_builder.h"

/* v3d_key::depth_clip_plane: 0, or ACTIVE | the clip distance index | flags. */
#define V3D_DEPTH_CLIP_ACTIVE 0x08
#define V3D_DEPTH_CLIP_FAR    0x10
#define V3D_DEPTH_CLIP_HALFZ  0x20
#define V3D_DEPTH_CLIP_INDEX(key) ((key) & 7)

#ifdef __cplusplus
extern "C" {
#endif
uint8_t v3d_depth_clip_plane_key(bool clip_near, bool clip_far, bool halfz,
                                 unsigned used_distances);
nir_def *v3d_depth_clip_distance(nir_builder *b, uint8_t key, nir_def *z,
                                 nir_def *w);
#ifdef __cplusplus
}
#endif
''')

write('broadcom/compiler/v3d_depth_clip.cpp', '''// SPDX-License-Identifier: MIT
// AMD_depth_clamp_separate on V3D 7.1. The hardware has one Z clip mode for both
// planes (v3d_packet.xml: NONE, MIN_ONE_TO_ONE, ZERO_TO_ONE). With one plane
// clamped, the driver turns Z clipping off and clamps Z, and the plane that
// must still clip is a clip distance written by the last pre-raster stage
// after its own clip and cull distances, clipped like the user's in the FS.
#include "v3d_depth_clip.h"

// The key for the last pre-raster stage, or 0 when no plane needs it (both
// clip or both clamp) or the shader leaves no clip distance free.
extern "C" uint8_t v3d_depth_clip_plane_key(bool clip_near, bool clip_far,
                                             bool halfz, unsigned used)
{
    if (clip_near == clip_far || used >= 8)
        return 0;
    return V3D_DEPTH_CLIP_ACTIVE | (clip_far ? V3D_DEPTH_CLIP_FAR : 0) |
           (halfz ? V3D_DEPTH_CLIP_HALFZ : 0) | used;
}

// The distance to the plane that clips, in clip coordinates: far z <= w; near
// z >= -w, or z >= 0 with zero-to-one depth (ARB_clip_control).
extern "C" nir_def *v3d_depth_clip_distance(nir_builder *b, uint8_t key,
                                             nir_def *z, nir_def *w)
{
    if (key & V3D_DEPTH_CLIP_FAR)
        return nir_fsub(b, w, z);
    return (key & V3D_DEPTH_CLIP_HALFZ) ? z : nir_fadd(b, z, w);
}
''')

edit('broadcom/compiler/meson.build', "  'v3d_viewport.cpp',\n",
     "  'v3d_viewport.cpp',\n  'v3d_depth_clip.cpp',\n")

# The key, beside the other last-stage position state.
edit('broadcom/compiler/v3d_compiler.h', '''        bool fb_window_xform;
''', '''        bool fb_window_xform;
        /* AMD_depth_clamp_separate: the clip distance the last pre-raster
         * stage adds (v3d_depth_clip.h), or 0.
         */
        uint8_t depth_clip_plane;
''')

# The last pre-raster stage writes it with the fixed-function outputs.
L = 'broadcom/compiler/v3d_nir_lower_io.c'
edit(L, '#include "v3d_viewport.h"\n', '#include "v3d_viewport.h"\n#include "v3d_depth_clip.h"\n')
edit(L, '''        v3d_viewport_swizzle(c, b, state);

        nir_def *rcp_wc = nir_frcp(b, state->pos[3]);
''', '''        v3d_viewport_swizzle(c, b, state);

        const uint8_t dc = c->key->depth_clip_plane;
        if (dc && c->key->is_last_geometry_stage) {
                const unsigned k = V3D_DEPTH_CLIP_INDEX(dc);
                const int off = v3d_varying_slot_vpm_offset(
                        c, k < 4 ? VARYING_SLOT_CLIP_DIST0 : VARYING_SLOT_CLIP_DIST1,
                        k % 4);
                if (off != -1) {
                        BITSET_SET(state->varyings_stored, off);
                        v3d_nir_store_output(b, state->varyings_vpm_offset + off,
                                             offset_reg,
                                             v3d_depth_clip_distance(b, dc,
                                                                     state->pos[2],
                                                                     state->pos[3]));
                }
        }

        nir_def *rcp_wc = nir_frcp(b, state->pos[3]);
''')

# Driver: the key from the rasterizer and the last pre-raster stage.
P = 'gallium/drivers/v3d/v3d_program.c'
edit(P, '#include "compiler/v3d_compiler.h"\n',
     '#include "compiler/v3d_compiler.h"\n#include "compiler/v3d_depth_clip.h"\n')
edit(P, '''static void
v3d_update_compiled_gs(struct v3d_context *v3d, enum mesa_prim prim_mode)
{''', '''/** AMD_depth_clamp_separate: the last pre-raster stage's depth_clip_plane. */
uint8_t
v3d_depth_clip_key(struct v3d_context *v3d)
{
        struct v3d_uncompiled_shader *last =
                v3d->prog.bind_gs ? v3d->prog.bind_gs : v3d->prog.bind_vs;
        if (!last || !v3d->rasterizer)
                return 0;
        const struct shader_info *info = &last->base.ir.nir->info;
        const struct pipe_rasterizer_state *r = &v3d->rasterizer->base;
        return v3d_depth_clip_plane_key(r->depth_clip_near, r->depth_clip_far,
                                        r->clip_halfz,
                                        info->clip_distance_array_size +
                                        info->cull_distance_array_size);
}

static void
v3d_update_compiled_gs(struct v3d_context *v3d, enum mesa_prim prim_mode)
{''')
edit(P, '''        key->base.is_last_geometry_stage = true;
        key->base.fb_window_xform = v3d->vp_xform;
''', '''        key->base.is_last_geometry_stage = true;
        key->base.fb_window_xform = v3d->vp_xform;
        key->base.depth_clip_plane = v3d_depth_clip_key(v3d);
''')
edit(P, '''        key->base.fb_window_xform = !v3d->prog.bind_gs && v3d->vp_xform;
''', '''        key->base.fb_window_xform = !v3d->prog.bind_gs && v3d->vp_xform;
        if (!v3d->prog.bind_gs)
                key->base.depth_clip_plane = v3d_depth_clip_key(v3d);
''')
edit(P, '''        key->ucp_enables = v3d->rasterizer->base.clip_plane_enable;
''', '''        key->ucp_enables = v3d->rasterizer->base.clip_plane_enable;
        const uint8_t depth_clip = v3d_depth_clip_key(v3d);
        if (depth_clip)
                key->ucp_enables |= 1 << V3D_DEPTH_CLIP_INDEX(depth_clip);
''')
edit('gallium/drivers/v3d/v3d_context.h', '''void v3d_ensure_prim_counts_allocated(struct v3d_context *ctx);
''', '''void v3d_ensure_prim_counts_allocated(struct v3d_context *ctx);
uint8_t v3d_depth_clip_key(struct v3d_context *v3d);
''')

# Hardware: with one plane clamped, no Z clipping and Z clamped.
edit('gallium/drivers/v3d/v3dx_emit.c', '''                        config.z_clipping_mode = v3d->rasterizer->base.depth_clip_near ||
                           v3d->rasterizer->base.depth_clip_far ?
                           z_clip_mode : V3D_Z_CLIP_MODE_NONE;

                        config.z_clamp_mode = v3d->rasterizer->base.depth_clamp;''', '''                        /* AMD_depth_clamp_separate: with one plane
                         * clamped, Z is clamped and the other plane is a
                         * clip distance (v3d_depth_clip_key).
                         */
                        const bool separate = v3d->rasterizer->base.depth_clip_near !=
                           v3d->rasterizer->base.depth_clip_far;
                        config.z_clipping_mode = v3d->rasterizer->base.depth_clip_near &&
                           v3d->rasterizer->base.depth_clip_far ?
                           z_clip_mode : V3D_Z_CLIP_MODE_NONE;

                        config.z_clamp_mode = v3d->rasterizer->base.depth_clamp ||
                           separate;''')
edit('gallium/drivers/v3d/v3d_screen.c', '''        caps->depth_clip_disable = screen->devinfo.ver >= 71;
''', '''        caps->depth_clip_disable = screen->devinfo.ver >= 71;
        /* AMD_depth_clamp_separate: v3d_depth_clip_key. */
        caps->depth_clip_disable_separate = screen->devinfo.ver >= 71;
''')
print('depth clamp separate ok')
