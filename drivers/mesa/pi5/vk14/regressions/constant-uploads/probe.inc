/* SPDX-License-Identifier: MIT
 * Offline diagnostics only. Include after the Vulkan driver headers. */
#include <stdio.h>
#include <stdlib.h>
static void
trace_upload(struct v3dv_cmd_buffer *cb)
{
   const struct v3dv_cl_reloc *r = &cb->push_constants_resource;
   unsigned n = cb->state.push_constants_size;
   if (!r->bo || r->offset > r->bo->size || n > r->bo->size - r->offset) {
      fprintf(stderr, "PC_STOP %u %u %u\n", r->offset, n, r->bo ? r->bo->size : 0);
      fflush(stderr);
      _Exit(86);
   }
   fprintf(stderr, "PC_UPLOAD %u %u %u\n", r->offset, n, r->bo->size);
}
static void
trace_use(struct v3dv_cmd_buffer *cb)
{
   const struct v3dv_cl_reloc *r = &cb->push_constants_resource;
   const unsigned n = cb->state.push_constants_size;
   if (!n || n > 128 || (n & 3) || !r->bo || r->offset > r->bo->size ||
       n > r->bo->size - r->offset)
      _Exit(87);
   const uint32_t *data = (const uint32_t *)((uint8_t *)r->bo->map + r->offset);
   fprintf(stderr, "PC_USE %u %u", r->offset, !!_mesa_set_search(cb->state.job->bos, r->bo));
   for (unsigned i = 0; i < n / 4; ++i)
      fprintf(stderr, " %u", data[i]);
   fprintf(stderr, "\n");
}
