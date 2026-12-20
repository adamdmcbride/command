// SPDX-License-Identifier: MIT
// Test only. Insert after v3dv_job_add_bo(job, uniforms.bo) in CSD recording.
{
   const unsigned end = v3dv_cl_offset(&job->indirect);
   if (job->indirect.bo != uniforms.bo || end < uniforms.offset ||
       (end - uniforms.offset) % 4 || end > uniforms.bo->size)
      abort();
   const uint32_t *words = (const uint32_t *)
      ((const uint8_t *)uniforms.bo->map + uniforms.offset);
   const unsigned count = (end - uniforms.offset) / 4;
   unsigned ids[128];
   unsigned n = 0;
   set_foreach(job->bos, entry) {
      const struct v3dv_bo *bo = entry->key;
      if (n >= 128) abort();
      unsigned i = n++;
      while (i && ids[i-1] > bo->handle) {
         ids[i] = ids[i-1];
         --i;
      }
      ids[i] = bo->handle;
   }
   if (n != job->bo_count) abort();
   fprintf(stderr, "JOB %u", n);
   for (unsigned i=0; i<n; ++i) fprintf(stderr," %u",ids[i]);
   fprintf(stderr, " WORDS %u", count);
   for (unsigned i=0; i<count; ++i) fprintf(stderr," %08x", words[i]);
   fputc('\n',stderr);
}
