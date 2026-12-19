#!/usr/bin/env python3
"""Apply the Crocus surface-state cache (Command) to a Mesa tree: python3 apply-crocus-ss.py <mesa> <perf/src>."""
import shutil, sys
root, src = sys.argv[1], sys.argv[2]
d = f'{root}/src/gallium/drivers/crocus'
for f in ('crocus_ss_cache.h', 'crocus_ss_cache.cpp'):
    shutil.copy(f'{src}/{f}', f'{d}/{f}')

def edit(path, pairs):
    s = open(path).read()
    for old, new in pairs:
        assert s.count(old) == 1, (path, old[:60])
        s = s.replace(old, new)
    open(path, 'w').write(s)

edit(f'{d}/meson.build', [("  'crocus_batch.c',\n", "  'crocus_batch.c',\n  'crocus_ss_cache.cpp',\n  'crocus_ss_cache.h',\n")])

edit(f'{d}/crocus_batch.h', [
    ("   /** What batch is this? (e.g. CROCUS_BATCH_RENDER/COMPUTE) */\n",
     "   /** Command: surface states already written into this batch's state buffer. */\n"
     "   struct crocus_ss_cache *ss_cache;\n\n"
     "   /** What batch is this? (e.g. CROCUS_BATCH_RENDER/COMPUTE) */\n")])

edit(f'{d}/crocus_batch.c', [
    ('#include "crocus_fence.h"\n', '#include "crocus_fence.h"\n#include "crocus_ss_cache.h"\n'),
    ("   batch->name = name;\n   batch->contains_fence_signal = false;\n",
     "   batch->name = name;\n   batch->contains_fence_signal = false;\n   batch->ss_cache = crocus_ss_cache_create();\n"),
    ("   batch->state_base_address_emitted = false;\n   batch->screen->vtbl.batch_reset_dirty(batch);\n",
     "   batch->state_base_address_emitted = false;\n   crocus_ss_cache_reset(batch->ss_cache);\n   batch->screen->vtbl.batch_reset_dirty(batch);\n"),
    ("   crocus_bo_unreference(batch->command.bo);\n   crocus_bo_unreference(batch->state.bo);\n   batch->command.bo = NULL;\n",
     "   crocus_ss_cache_destroy(batch->ss_cache);\n   batch->ss_cache = NULL;\n"
     "   crocus_bo_unreference(batch->command.bo);\n   crocus_bo_unreference(batch->state.bo);\n   batch->command.bo = NULL;\n"),
])

edit(f'{d}/crocus_resource.h', [
    ("   union isl_color_value clear_color;\n\n   /* A short-cut (not a reference) to the actual resource being viewed.\n",
     "   union isl_color_value clear_color;\n\n   /** Command: identity for the batch surface-state cache. */\n   uint32_t ss_serial;\n\n"
     "   /* A short-cut (not a reference) to the actual resource being viewed.\n"),
    ("   union isl_color_value clear_color;\n\n   struct pipe_resource *align_res;\n",
     "   union isl_color_value clear_color;\n\n   struct pipe_resource *align_res;\n\n   /** Command: identity for the batch surface-state cache. */\n   uint32_t ss_serial;\n"),
])

S = f'{d}/crocus_state.c'
edit(S, [
    ('#include "main/macros.h" /* UNCLAMPED_* */\n',
     '#include "main/macros.h" /* UNCLAMPED_* */\n#include "crocus_ss_cache.h"\n'),
    # blend: the gen6+ binding table does not depend on blend state
    ("   ice->state.cso_blend = cso;\n   ice->state.blend_enables = cso ? cso->blend_enables : 0;\n\n"
     "   ice->state.stage_dirty |= CROCUS_STAGE_DIRTY_BINDINGS_FS;\n",
     "   ice->state.cso_blend = cso;\n   ice->state.blend_enables = cso ? cso->blend_enables : 0;\n\n"
     "#if GFX_VER <= 5\n   /* Command: only gen4/5 put blend enables and write masks in the RT surface state. */\n"
     "   ice->state.stage_dirty |= CROCUS_STAGE_DIRTY_BINDINGS_FS;\n#endif\n"),
    # serials
    ("   isv->res = (struct crocus_resource *) tex;\n",
     "   isv->res = (struct crocus_resource *) tex;\n   isv->ss_serial = crocus_ss_next_serial();\n"),
    # null surfaces
    ("""   struct isl_device *isl_dev = &batch->screen->isl_dev;
   uint32_t *surf = stream_state(batch, isl_dev->ss.size,
                                 isl_dev->ss.align,
                                 out_offset);
   //TODO gen 6 multisample crash
""", """   struct isl_device *isl_dev = &batch->screen->isl_dev;
   const struct crocus_ss_key key = {
      .offset = (uint64_t)width | (uint64_t)height << 32,
      .serial = minimum_array_element, .kind = CROCUS_SS_NULL,
      .extra = layers | levels << 16,
   };
   if (crocus_ss_cache_find(batch->ss_cache, &key, out_offset))
      return;
   uint32_t *surf = stream_state(batch, isl_dev->ss.size,
                                 isl_dev->ss.align,
                                 out_offset);
   crocus_ss_cache_add(batch->ss_cache, &key, *out_offset);
   //TODO gen 6 multisample crash
"""),
])
# surface helpers: key building for aux state
edit(S, [("""static uint32_t
emit_surface(struct crocus_batch *batch,
             struct crocus_surface *surf,""", """/* Command: the surface-state cache key for a resource surface. */
static struct crocus_ss_key
ss_key(const void *obj, uint32_t serial, enum crocus_ss_kind kind,
       struct crocus_resource *res, enum isl_aux_usage aux_usage,
       uint32_t extra)
{
   struct crocus_ss_key key = {
      .obj = obj, .bo = res->bo, .offset = res->offset, .serial = serial,
      .kind = kind, .aux_usage = aux_usage, .extra = extra,
   };
   if (aux_usage != ISL_AUX_USAGE_NONE) {
      union isl_color_value c = crocus_resource_get_clear_color(res);
      key.aux_bo = res->aux.bo;
      key.aux_offset = res->aux.offset;
      memcpy(key.clear, c.u32, sizeof(key.clear));
   }
   return key;
}

static uint32_t
emit_surface(struct crocus_batch *batch,
             struct crocus_surface *surf,""")])
edit(S, [
    # RT surface
    ("""   if (surf->align_res)
      res = (struct crocus_resource *)surf->align_res;

   uint32_t *surf_state = stream_state(batch, isl_dev->ss.size, isl_dev->ss.align, &offset);

   emit_surface_state(batch, res, &surf->surf, adjust_surf, view, true,
                      aux_usage, blend_enable,
                      write_disables,
                      surf_state, offset);
   return offset;""", """   if (surf->align_res)
      res = (struct crocus_resource *)surf->align_res;

   const struct crocus_ss_key key =
      ss_key(surf, surf->ss_serial, CROCUS_SS_RENDER_TARGET, res, aux_usage,
             blend_enable | write_disables << 1);
   if (crocus_ss_cache_find(batch->ss_cache, &key, &offset))
      return offset;

   uint32_t *surf_state = stream_state(batch, isl_dev->ss.size, isl_dev->ss.align, &offset);

   emit_surface_state(batch, res, &surf->surf, adjust_surf, view, true,
                      aux_usage, blend_enable,
                      write_disables,
                      surf_state, offset);
   crocus_ss_cache_add(batch->ss_cache, &key, offset);
   return offset;"""),
    # RT read surface
    ("""   struct isl_view *view = &surf->read_view;
   uint32_t offset = 0;
   uint32_t *surf_state = stream_state(batch, isl_dev->ss.size, isl_dev->ss.align, &offset);

   emit_surface_state(batch, res, &surf->surf, true, view, false,
                      aux_usage, 0, false,
                      surf_state, offset);
   return offset;""", """   struct isl_view *view = &surf->read_view;
   uint32_t offset = 0;
   const struct crocus_ss_key key =
      ss_key(surf, surf->ss_serial, CROCUS_SS_RENDER_TARGET_READ, res, aux_usage, 0);
   if (crocus_ss_cache_find(batch->ss_cache, &key, &offset))
      return offset;
   uint32_t *surf_state = stream_state(batch, isl_dev->ss.size, isl_dev->ss.align, &offset);

   emit_surface_state(batch, res, &surf->surf, true, view, false,
                      aux_usage, 0, false,
                      surf_state, offset);
   crocus_ss_cache_add(batch->ss_cache, &key, offset);
   return offset;"""),
    # UBO
    ("""   UNUSED struct isl_device *isl_dev = &batch->screen->isl_dev;
   uint32_t offset = 0;

   uint32_t *surf_state = stream_state(batch, isl_dev->ss.size,
                                       isl_dev->ss.align, &offset);
   isl_buffer_fill_state(isl_dev, surf_state,
                         .address = crocus_state_reloc(batch, offset + isl_dev->ss.addr_offset,
                                                       crocus_resource_bo(buffer->buffer),
                                                       buffer->buffer_offset,
                                                       RELOC_32BIT),
                         .size_B = buffer->buffer_size,
                         .format = 0,""", """   UNUSED struct isl_device *isl_dev = &batch->screen->isl_dev;
   uint32_t offset = 0;

   const struct crocus_ss_key key = {
      .obj = buffer->buffer, .bo = crocus_resource_bo(buffer->buffer),
      .offset = buffer->buffer_offset, .kind = CROCUS_SS_UBO,
      .extra = buffer->buffer_size,
   };
   if (crocus_ss_cache_find(batch->ss_cache, &key, &offset))
      return offset;
   uint32_t *surf_state = stream_state(batch, isl_dev->ss.size,
                                       isl_dev->ss.align, &offset);
   crocus_ss_cache_add(batch->ss_cache, &key, offset);
   isl_buffer_fill_state(isl_dev, surf_state,
                         .address = crocus_state_reloc(batch, offset + isl_dev->ss.addr_offset,
                                                       crocus_resource_bo(buffer->buffer),
                                                       buffer->buffer_offset,
                                                       RELOC_32BIT),
                         .size_B = buffer->buffer_size,
                         .format = 0,"""),
    # sampler view
    ("""   UNUSED struct isl_device *isl_dev = &batch->screen->isl_dev;
   uint32_t offset = 0;

   uint32_t *surf_state = stream_state(batch, isl_dev->ss.size,
                                       isl_dev->ss.align, &offset);

   if (isv->base.target == PIPE_BUFFER) {""", """   UNUSED struct isl_device *isl_dev = &batch->screen->isl_dev;
   uint32_t offset = 0;

   const enum isl_aux_usage ss_aux = isv->base.target == PIPE_BUFFER ?
      ISL_AUX_USAGE_NONE : crocus_resource_texture_aux_usage(isv->res);
   const struct crocus_ss_key key =
      ss_key(isv, isv->ss_serial,
             for_gather ? CROCUS_SS_SAMPLER_VIEW_GATHER : CROCUS_SS_SAMPLER_VIEW,
             isv->res, ss_aux, 0);
   if (crocus_ss_cache_find(batch->ss_cache, &key, &offset))
      return offset;

   uint32_t *surf_state = stream_state(batch, isl_dev->ss.size,
                                       isl_dev->ss.align, &offset);
   crocus_ss_cache_add(batch->ss_cache, &key, offset);

   if (isv->base.target == PIPE_BUFFER) {"""),
])
# crocus_surface serial: set right after the calloc in crocus_create_surface
s = open(S).read()
old = "   struct crocus_surface *surf = calloc(1, sizeof(struct crocus_surface));\n"
i = s.index(old) + len(old)
j = s.index("\n", s.index("if (!surf)", i))  # the 'if (!surf)' line
k = s.index("\n", j + 1)                      # its 'return NULL;' line
s = s[:k + 1] + "   surf->ss_serial = crocus_ss_next_serial();\n" + s[k + 1:]
open(S, 'w').write(s)
print('APPLIED')
