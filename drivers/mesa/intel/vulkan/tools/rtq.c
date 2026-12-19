/* Ray tracing on Haswell HasVK (VK_KHR_acceleration_structure + VK_KHR_ray_query,
 * built and traversed on the EUs):
 *  - triangle BLAS (two geometries, opaque and non-opaque), AABB BLAS, TLAS with
 *    rotated/scaled/translated instances, a mask-0 instance and an inactive one;
 *  - ray queries from a compute shader and a fragment shader, checked against a
 *    brute-force CPU reference (type, primitive, custom index, geometry, t,
 *    barycentrics, instance id); TerminateOnFirstHit hit/miss check;
 *  - compacted-size query + COMPACT copy, CLONE copy, serialize/deserialize
 *    with the compatibility check, each traced again and compared;
 *  - throughput: 131072-triangle indexed heightfield, build time and rays/s.
 *   rtq ICD SPV_DIR   (VKT_GPU=1 checks; VKT_RT_PERF=0 skips the perf part) */
#include "vkt.h"
#include <math.h>

#define FN(x) X(vkCreateAccelerationStructureKHR) X(vkGetAccelerationStructureBuildSizesKHR) \
   X(vkCmdBuildAccelerationStructuresKHR) X(vkGetAccelerationStructureDeviceAddressKHR) \
   X(vkCmdWriteAccelerationStructuresPropertiesKHR) X(vkCmdCopyAccelerationStructureKHR) \
   X(vkCmdCopyAccelerationStructureToMemoryKHR) X(vkCmdCopyMemoryToAccelerationStructureKHR) \
   X(vkGetDeviceAccelerationStructureCompatibilityKHR) X(vkDestroyAccelerationStructureKHR)
#define X(n) static PFN_##n n;
FN(X)
#undef X

#define NTRI 120
#define W 128
#define H 96
static float tri[NTRI][9];
struct aabb { float lo[3], hi[3]; };
static struct aabb boxes[5];
struct inst { float m[3][4]; uint32_t custom, mask, flags; int blas; /* -1 inactive */ };
static struct inst insts[5];
struct push { uint32_t w, h; float x0, y0, x1, y1; uint32_t flags, pad; };
static const struct push P = { W, H, -0.5f, -0.5f, 4.7f, 3.3f, 0, 0 };

static uint32_t rng = 12345;
static float frand(void) { rng = rng * 1664525u + 1013904223u; return (rng >> 8) / 16777216.0f; }

struct hit { uint32_t type, prim, custom, geom; float t, u, v; uint32_t inst; int ambiguous; };

static void inv34(const float m[3][4], float r[3][4])
{
   float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1], i = m[2][2];
   float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
   float inv[3][3] = { { (e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det },
                       { (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det },
                       { (d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det } };
   for (int k = 0; k < 3; k++) {
      for (int j = 0; j < 3; j++) r[k][j] = inv[k][j];
      r[k][3] = -(inv[k][0] * m[0][3] + inv[k][1] * m[1][3] + inv[k][2] * m[2][3]);
   }
}
static void xf(const float m[3][4], const float v[3], float w, float o[3])
{
   for (int k = 0; k < 3; k++) o[k] = m[k][0] * v[0] + m[k][1] * v[1] + m[k][2] * v[2] + m[k][3] * w;
}

/* closest hit, CPU; AABB candidates are generated at t = 4 like the shader */
static struct hit cpu_trace(float x, float y)
{
   struct hit best = { 0 }, none = { 0 };
   float bt = 100.0f, second = 1e30f, margin = 1;
   float o[3] = { x, y, 5 }, d[3] = { 0, 0, -1 };
   for (int n = 0; n < 5; n++) {
      struct inst *I = &insts[n];
      if (I->blas < 0 || !(I->mask & 0xff)) continue;
      float wi[3][4], oo[3], dd[3];
      inv34(I->m, wi); xf(wi, o, 1, oo); xf(wi, d, 0, dd);
      if (I->blas == 0) {
         for (int p = 0; p < NTRI; p++) {
            float *v0 = tri[p], *v1 = tri[p] + 3, *v2 = tri[p] + 6, e1[3], e2[3], s[3], pv[3], qv[3];
            for (int k = 0; k < 3; k++) { e1[k] = v1[k] - v0[k]; e2[k] = v2[k] - v0[k]; s[k] = oo[k] - v0[k]; }
            pv[0] = dd[1] * e2[2] - dd[2] * e2[1]; pv[1] = dd[2] * e2[0] - dd[0] * e2[2]; pv[2] = dd[0] * e2[1] - dd[1] * e2[0];
            float det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
            if (fabsf(det) < 1e-9f) continue;
            float u = (s[0] * pv[0] + s[1] * pv[1] + s[2] * pv[2]) / det;
            qv[0] = s[1] * e1[2] - s[2] * e1[1]; qv[1] = s[2] * e1[0] - s[0] * e1[2]; qv[2] = s[0] * e1[1] - s[1] * e1[0];
            float v = (dd[0] * qv[0] + dd[1] * qv[1] + dd[2] * qv[2]) / det;
            float t = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) / det;
            float mg = fminf(fminf(u, v), 1 - u - v);
            if (mg < -1e-4f || t <= 0 || t >= 100) continue;
            if (mg < 1e-4f) { margin = 0; continue; } /* edge: either answer is right */
            if (t < bt) {
               second = fminf(second, bt); bt = t;
               best = (struct hit){ 1, p < 60 ? p : p - 60, I->custom, p < 60 ? 0 : 1, t, u, v, n, 0 };
               margin = mg;
            } else second = fminf(second, t);
         }
      } else {
         for (int p = 0; p < 5; p++) {
            float t0 = -1e30f, t1 = 1e30f;
            int ok = 1;
            for (int k = 0; k < 3; k++) {
               if (fabsf(dd[k]) < 1e-12f) {
                  if (oo[k] < boxes[p].lo[k] || oo[k] > boxes[p].hi[k]) ok = 0;
                  if (fabsf(oo[k] - boxes[p].lo[k]) < 1e-3f || fabsf(boxes[p].hi[k] - oo[k]) < 1e-3f) margin = 0;
               } else {
                  float a = (boxes[p].lo[k] - oo[k]) / dd[k], b = (boxes[p].hi[k] - oo[k]) / dd[k];
                  t0 = fmaxf(t0, fminf(a, b)); t1 = fminf(t1, fmaxf(a, b));
               }
            }
            if (!ok || t0 > t1 || t1 < 0 || t0 > 100) continue;
            float t = 4.0f;
            if (t < bt) { second = fminf(second, bt); bt = t; best = (struct hit){ 2, p, I->custom, 0, t, 0, 0, n, 0 }; }
            else if (t == bt) best.ambiguous = 1; /* two boxes: either primitive */
         }
      }
   }
   if (best.type == 0) { none.ambiguous = margin == 0; return none; }
   if (second - bt < 1e-3f || margin == 0) best.ambiguous = 1;
   return best;
}

struct as { VkAccelerationStructureKHR a; struct vkt_buf buf; uint64_t addr; VkDeviceSize size; };
static struct as make_as(struct vkt *t, VkAccelerationStructureTypeKHR type, VkDeviceSize size)
{
   struct as r = { .size = size };
   r.buf = vkt_buffer_bda(t, size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
   VkAccelerationStructureCreateInfoKHR ci = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
      .buffer = r.buf.b, .size = size, .type = type };
   VKR(vkCreateAccelerationStructureKHR(t->dev, &ci, NULL, &r.a));
   VkAccelerationStructureDeviceAddressInfoKHR ai = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, .accelerationStructure = r.a };
   r.addr = vkGetAccelerationStructureDeviceAddressKHR(t->dev, &ai);
   return r;
}

/* build one AS from geometries; returns it; scratch is allocated per build */
static int checks;
static struct as build(struct vkt *t, VkAccelerationStructureTypeKHR type, const VkAccelerationStructureGeometryKHR *g,
                       const uint32_t *counts, uint32_t ng, VkBuildAccelerationStructureFlagsKHR flags,
                       VkQueryPool ts, uint32_t tsq)
{
   VkAccelerationStructureBuildGeometryInfoKHR bi = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
      .type = type, .flags = flags, .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, .geometryCount = ng, .pGeometries = g };
   VkAccelerationStructureBuildSizesInfoKHR sz = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
   vkGetAccelerationStructureBuildSizesKHR(t->dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi, counts, &sz);
   checks++;
   VKT_CHECK(sz.accelerationStructureSize > 0 && sz.buildScratchSize > 0, "build sizes %llu %llu",
             (unsigned long long)sz.accelerationStructureSize, (unsigned long long)sz.buildScratchSize);
   struct as r = make_as(t, type, sz.accelerationStructureSize);
   struct vkt_buf scratch = vkt_buffer_bda(t, sz.buildScratchSize + 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   bi.dstAccelerationStructure = r.a;
   bi.scratchData.deviceAddress = (vkt_bda(t, &scratch) + 255) & ~255ull;
   VkAccelerationStructureBuildRangeInfoKHR ranges[4];
   const VkAccelerationStructureBuildRangeInfoKHR *pr = ranges;
   for (uint32_t i = 0; i < ng; i++) ranges[i] = (VkAccelerationStructureBuildRangeInfoKHR){ .primitiveCount = counts[i] };
   VkCommandBuffer cb = vkt_begin(t);
   if (ts) { t->vkCmdResetQueryPool(cb, ts, tsq, 2); t->vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, ts, tsq); }
   vkCmdBuildAccelerationStructuresKHR(cb, 1, &bi, &pr);
   VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                          .dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT };
   t->vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                           VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
   if (ts) t->vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ts, tsq + 1);
   vkt_submit(t, cb);
   if (t->gpu && getenv("VKT_RT_DUMP")) {
      /* the common builder's IR header, the first IR leaf and box, and the encoded output */
      const uint32_t *h = (const uint32_t *)((const uint8_t *)scratch.map + ((bi.scratchData.deviceAddress - vkt_bda(t, &scratch))));
      printf("DUMP %s %u prims: ir header", type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR ? "TLAS" : "BLAS", counts[0]);
      for (int i = 0; i < 16; i++) printf(" %08x", h[i]);
      printf("\nDUMP scratch dwords 16..95:");
      for (int i = 16; i < 96; i++) printf("%s%08x", i % 16 ? " " : "\n  ", h[i]);
      printf("\nDUMP output:");
      const uint32_t *o = r.buf.map;
      for (int i = 0; i < 64; i++) printf("%s%08x", i % 16 ? " " : "\n  ", o[i]);
      printf("\n");
   }
   return r;
}

static VkDescriptorSetLayout dsl;
static VkPipelineLayout pl;
static VkDescriptorPool dpool;
static VkDescriptorSet make_set(struct vkt *t, struct as *tlas, struct vkt_buf *out)
{
   VkDescriptorSet s;
   VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dpool, .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VKR(t->vkAllocateDescriptorSets(t->dev, &ai, &s));
   VkWriteDescriptorSetAccelerationStructureKHR wa = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
      .accelerationStructureCount = 1, .pAccelerationStructures = &tlas->a };
   VkDescriptorBufferInfo bi = { out->b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .pNext = &wa, .dstSet = s, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s, .dstBinding = 1, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi } };
   t->vkUpdateDescriptorSets(t->dev, 2, w, 0, NULL);
   return s;
}

static VkPipeline compute_pipe(struct vkt *t, const char *spv)
{
   VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                 .module = vkt_shader(t, spv), .pName = "main" } };
   VkPipeline p; VKR(t->vkCreateComputePipelines(t->dev, VK_NULL_HANDLE, 1, &cci, NULL, &p));
   return p;
}

static void dispatch(struct vkt *t, VkPipeline p, VkDescriptorSet s, const struct push *pc, uint32_t groups,
                     VkQueryPool ts, uint32_t tsq)
{
   VkCommandBuffer cb = vkt_begin(t);
   if (ts) { t->vkCmdResetQueryPool(cb, ts, tsq, 2); t->vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, ts, tsq); }
   t->vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   t->vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &s, 0, NULL);
   t->vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_ALL, 0, sizeof(*pc), pc);
   t->vkCmdDispatch(cb, groups, 1, 1);
   if (ts) t->vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ts, tsq + 1);
   vkt_submit(t, cb);
}

/* compare GPU output (8 dwords per ray) with the CPU reference */
static int compare(const char *what, const uint32_t *o, int any_hit_only)
{
   int bad = 0, amb = 0, hits[3] = { 0 };
   for (int r = 0; r < W * H; r++) {
      float x = P.x0 + ((r % W) + 0.37f) * (P.x1 - P.x0) / W, y = P.y0 + ((r / W) + 0.61f) * (P.y1 - P.y0) / H;
      struct hit c = cpu_trace(x, y);
      const uint32_t *g = o + r * 8;
      if (c.ambiguous) { amb++; continue; }
      hits[c.type]++;
      int ok;
      if (any_hit_only) ok = (g[0] != 0) == (c.type != 0);
      else if (c.type == 0) ok = g[0] == 0;
      else {
         float gt, gu, gv; memcpy(&gt, &g[4], 4); memcpy(&gu, &g[5], 4); memcpy(&gv, &g[6], 4);
         ok = g[0] == c.type && g[1] == c.prim && g[2] == c.custom && g[3] == c.geom && g[7] == c.inst &&
              fabsf(gt - c.t) < 1e-3f && (c.type != 1 || (fabsf(gu - c.u) < 1e-3f && fabsf(gv - c.v) < 1e-3f));
      }
      if (!ok && bad++ < 6) {
         float gt; memcpy(&gt, &g[4], 4);
         printf("  %s ray %d (%.3f,%.3f): gpu type %u prim %u custom %u geom %u t %.4f inst %u; cpu type %u prim %u custom %u geom %u t %.4f inst %u\n",
                what, r, x, y, g[0], g[1], g[2], g[3], gt, g[7], c.type, c.prim, c.custom, c.geom, c.t, c.inst);
      }
   }
   printf("%s: %d rays, %d triangle hits, %d aabb hits, %d misses, %d ambiguous skipped, %d wrong\n",
          what, W * H, hits[1], hits[2], hits[0], amb, bad);
   checks++;
   VKT_CHECK(bad == 0 && hits[1] > 1000 && hits[2] > 100 && hits[0] > 100, "%s: %d wrong", what, bad);
   return bad;
}

static VkAccelerationStructureGeometryKHR tlas_geom(struct vkt *t, struct vkt_buf *ib)
{
   return (VkAccelerationStructureGeometryKHR){ .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
      .geometry.instances = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
                              .data.deviceAddress = vkt_bda(t, ib) } };
}
static void fill_instances(VkAccelerationStructureInstanceKHR *vi, uint64_t blas0, uint64_t blas1)
{
   for (int n = 0; n < 5; n++) {
      memcpy(vi[n].transform.matrix, insts[n].m, sizeof(insts[n].m));
      vi[n].instanceCustomIndex = insts[n].custom;
      vi[n].mask = insts[n].mask;
      vi[n].instanceShaderBindingTableRecordOffset = 0;
      vi[n].flags = insts[n].flags;
      vi[n].accelerationStructureReference = insts[n].blas < 0 ? 0 : insts[n].blas == 0 ? blas0 : blas1;
   }
}

static const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
static void scene(void)
{
   for (int p = 0; p < NTRI; p++) {
      float cx = frand() * 1.5f, cy = frand() * 1.5f, cz = frand() * 3.0f - 1.0f;
      for (int k = 0; k < 3; k++) {
         tri[p][k * 3 + 0] = cx + (frand() - 0.5f) * 0.5f;
         tri[p][k * 3 + 1] = cy + (frand() - 0.5f) * 0.5f;
         tri[p][k * 3 + 2] = cz + (frand() - 0.5f) * 0.3f;
      }
   }
   for (int p = 0; p < 5; p++) {
      float cx = 0.2f + p * 0.2f, cy = frand();
      boxes[p] = (struct aabb){ { cx - 0.08f, cy - 0.15f, -0.5f }, { cx + 0.08f, cy + 0.15f, 0.5f } };
   }

   memcpy(insts[0].m, id, sizeof(id)); insts[0].custom = 7; insts[0].mask = 0x01; insts[0].blas = 0;
   const float m1[3][4] = { { 0, -1, 0, 3.2f }, { 1, 0, 0, 0.1f }, { 0, 0, 1.5f, 0.3f } };
   memcpy(insts[1].m, m1, sizeof(m1)); insts[1].custom = 9; insts[1].mask = 0x80; insts[1].blas = 0;
   insts[1].flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
   const float m2[3][4] = { { 1, 0, 0, 0.5f }, { 0, 1, 0, 2.0f }, { 0, 0, 1, 0 } };
   memcpy(insts[2].m, m2, sizeof(m2)); insts[2].custom = 11; insts[2].mask = 0xff; insts[2].blas = 1;
   const float m3[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 3 } };
   memcpy(insts[3].m, m3, sizeof(m3)); insts[3].custom = 13; insts[3].mask = 0x00; insts[3].blas = 0; /* never hit */
   memcpy(insts[4].m, m3, sizeof(m3)); insts[4].custom = 15; insts[4].mask = 0xff; insts[4].blas = -1; /* inactive */

}

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceRayQueryFeaturesKHR rq = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR };
   VkPhysicalDeviceAccelerationStructureFeaturesKHR asf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rq };
   const char *ext[] = { "VK_KHR_acceleration_structure", "VK_KHR_ray_query", "VK_KHR_deferred_host_operations" };
   /* query first, then enable what is reported (vkt_init enables the chain as passed) */
   {
      struct vkt q; vkt_init(&q, argc, argv, NULL, NULL, 0);
      VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &asf };
      q.vkGetPhysicalDeviceFeatures2(q.pd, &f2);
      printf("accelerationStructure %u rayQuery %u indirectBuild %u hostCommands %u captureReplay %u\n",
             asf.accelerationStructure, rq.rayQuery, asf.accelerationStructureIndirectBuild,
             asf.accelerationStructureHostCommands, asf.accelerationStructureCaptureReplay);
      checks++;
      VKT_CHECK(asf.accelerationStructure && rq.rayQuery, "features missing");
      q.vkDestroyDevice(q.dev, NULL);
      if (!asf.accelerationStructure || !rq.rayQuery) return vkt_done(&q, "rtq", checks);
   }
   asf.pNext = &rq; rq.pNext = NULL;
   vkt_init(&t, argc, argv, &asf, ext, 3);
#define X(n) n = (PFN_##n)t.gipa(t.inst, #n); if (!n) { printf("missing %s\n", #n); return 2; }
   FN(X)
#undef X
   VkPhysicalDeviceAccelerationStructurePropertiesKHR asp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR };
   VkPhysicalDeviceProperties2 pp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &asp };
   t.vkGetPhysicalDeviceProperties2(t.pd, &pp);
   printf("maxGeometry %llu maxInstance %llu maxPrimitive %llu scratchAlign %u maxASdesc %u\n",
          (unsigned long long)asp.maxGeometryCount, (unsigned long long)asp.maxInstanceCount,
          (unsigned long long)asp.maxPrimitiveCount, asp.minAccelerationStructureScratchOffsetAlignment,
          asp.maxDescriptorSetAccelerationStructures);

   scene();

   VkBufferUsageFlags in = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
   struct vkt_buf vb = vkt_buffer_bda(&t, sizeof(tri), in);
   memcpy(vb.map, tri, sizeof(tri));
   struct vkt_buf ab = vkt_buffer_bda(&t, sizeof(boxes), in);
   memcpy(ab.map, boxes, sizeof(boxes));
   struct vkt_buf ib = vkt_buffer_bda(&t, 5 * sizeof(VkAccelerationStructureInstanceKHR), in);

   VkAccelerationStructureGeometryKHR g[2];
   for (int i = 0; i < 2; i++)
      g[i] = (VkAccelerationStructureGeometryKHR){ .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
         .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR, .flags = i == 0 ? VK_GEOMETRY_OPAQUE_BIT_KHR : 0,
         .geometry.triangles = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
            .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT, .vertexData.deviceAddress = vkt_bda(&t, &vb) + i * 60 * 36,
            .vertexStride = 12, .maxVertex = 60 * 3 - 1, .indexType = VK_INDEX_TYPE_NONE_KHR } };
   uint32_t c2[2] = { 60, 60 };
   struct as blas0 = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, g, c2, 2,
                           VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, 0, 0);
   VkAccelerationStructureGeometryKHR ga = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_AABBS_KHR,
      .geometry.aabbs = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR,
                          .data.deviceAddress = vkt_bda(&t, &ab), .stride = 24 } };
   uint32_t c5 = 5;
   struct as blas1 = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, &ga, &c5, 1, 0, 0, 0);
   fill_instances(ib.map, blas0.addr, blas1.addr);
   VkAccelerationStructureGeometryKHR gi = tlas_geom(&t, &ib);
   struct as tlas = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, &gi, &c5, 1,
                          VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR, 0, 0);
   printf("sizes: blas0 %llu blas1 %llu tlas %llu; addresses %llx %llx %llx\n", (unsigned long long)blas0.size,
          (unsigned long long)blas1.size, (unsigned long long)tlas.size, (unsigned long long)blas0.addr,
          (unsigned long long)blas1.addr, (unsigned long long)tlas.addr);
   if (t.gpu) {
      const uint32_t *h = blas0.buf.map;
      printf("blas0 header: bounds %.3f %.3f %.3f / %.3f %.3f %.3f compacted %u serial %u inst %u leaves at %u\n",
             ((float *)h)[0], ((float *)h)[1], ((float *)h)[2], ((float *)h)[3], ((float *)h)[4], ((float *)h)[5],
             h[6], h[7], h[8], h[9]);
   }

   /* pipelines and descriptors */
   VkDescriptorSetLayoutBinding b[2] = {
      { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_ALL },
      { .binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_ALL } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = b };
   VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_ALL, .size = sizeof(struct push) };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 8 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 8 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 8, .poolSizeCount = 2, .pPoolSizes = ps };
   VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dpool));
   VkPipeline cs = compute_pipe(&t, "rtq.comp");
   struct vkt_buf out = vkt_buffer(&t, W * H * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkDescriptorSet s0 = make_set(&t, &tlas, &out);
   uint32_t groups = (W * H + 63) / 64;

   dispatch(&t, cs, s0, &P, groups, 0, 0);
   if (t.gpu) compare("CS closest hit", out.map, 0);
   struct push pf = P; pf.flags = 4; /* TerminateOnFirstHit */
   memset(out.map, 0, out.size);
   dispatch(&t, cs, s0, &pf, groups, 0, 0);
   if (t.gpu) compare("CS terminate-on-first-hit", out.map, 1);

   /* fragment stage */
   {
      struct vkt_target tg = vkt_target(&t, W, H, VK_FORMAT_R32G32B32A32_UINT, 16);
      VkPipeline gp = vkt_graphics(&t, "rtq.vert", "rtq.frag", VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FORMAT_R32G32B32A32_UINT, pl);
      VkCommandBuffer cb = vkt_begin(&t);
      VkClearColorValue cc = { .uint32 = { 0, 0, 0, 0 } };
      vkt_begin_render(&t, cb, &tg, &cc);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, gp);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &s0, 0, NULL);
      t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_ALL, 0, sizeof(P), &P);
      t.vkCmdDraw(cb, 3, 1, 0, 0);
      vkt_end_render(&t, cb, &tg);
      vkt_submit(&t, cb);
      dispatch(&t, cs, s0, &P, groups, 0, 0);
      if (t.gpu) {
         int bad = 0;
         const uint32_t *f = tg.rb.map, *o = out.map;
         for (int r = 0; r < W * H; r++) {
            const uint32_t *g = o + r * 8, *q = f + r * 4;
            float a, c; memcpy(&a, &g[4], 4); memcpy(&c, &q[3], 4);
            int ok = q[0] == g[0] && (g[0] == 0 || (q[1] == g[1] && q[2] == g[2] && fabsf(a - c) < 1e-4f));
            if (!ok && bad++ < 4) printf("  FS ray %d: fs %u %u %u %.4f cs %u %u %u %.4f\n", r, q[0], q[1], q[2], c, g[0], g[1], g[2], a);
         }
         printf("FS vs CS: %d of %d pixels differ\n", bad, W * H);
         checks++;
         VKT_CHECK(bad == 0, "FS ray query differs from CS in %d pixels", bad);
      }
   }

   /* properties, compaction, clone, serialization */
   VkQueryPoolCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                 .queryType = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, .queryCount = 2 };
   VkQueryPool qc, qs;
   VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &qc));
   qci.queryType = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_SIZE_KHR;
   VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &qs));
   {
      VkCommandBuffer cb = vkt_begin(&t);
      t.vkCmdResetQueryPool(cb, qc, 0, 2);
      t.vkCmdResetQueryPool(cb, qs, 0, 2);
      VkAccelerationStructureKHR both[2] = { blas0.a, tlas.a };
      vkCmdWriteAccelerationStructuresPropertiesKHR(cb, 2, both, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, qc, 0);
      vkCmdWriteAccelerationStructuresPropertiesKHR(cb, 2, both, VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_SIZE_KHR, qs, 0);
      vkt_submit(&t, cb);
   }
   uint64_t csz[2] = { 0 }, ssz[2] = { 0 };
   if (t.gpu) { /* the no-device shim never writes availability */
      VKR(t.vkGetQueryPoolResults(t.dev, qc, 0, 2, sizeof(csz), csz, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
      VKR(t.vkGetQueryPoolResults(t.dev, qs, 0, 2, sizeof(ssz), ssz, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
   }
   printf("compacted size blas0 %llu tlas %llu; serialization size blas0 %llu tlas %llu\n", (unsigned long long)csz[0],
          (unsigned long long)csz[1], (unsigned long long)ssz[0], (unsigned long long)ssz[1]);
   if (!t.gpu) { csz[0] = blas0.size; csz[1] = tlas.size; ssz[0] = blas0.size + 64; ssz[1] = tlas.size + 128; }
   checks++;
   VKT_CHECK(csz[0] > 0 && csz[0] <= blas0.size && csz[1] > 0 && csz[1] <= tlas.size &&
             ssz[1] >= csz[1] + 56 + 5 * 8, "property queries");

   struct as blas0c = make_as(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, csz[0]);
   struct as tlasc = make_as(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, tlas.size);
   struct as tlasd = make_as(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, csz[1]);
   struct vkt_buf ser = vkt_buffer_bda(&t, ssz[1], VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   {
      VkCommandBuffer cb = vkt_begin(&t);
      VkCopyAccelerationStructureInfoKHR ci = { .sType = VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR,
         .src = blas0.a, .dst = blas0c.a, .mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR };
      vkCmdCopyAccelerationStructureKHR(cb, &ci);
      ci.src = tlas.a; ci.dst = tlasc.a; ci.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_CLONE_KHR;
      vkCmdCopyAccelerationStructureKHR(cb, &ci);
      VkCopyAccelerationStructureToMemoryInfoKHR cm = { .sType = VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_TO_MEMORY_INFO_KHR,
         .src = tlas.a, .dst.deviceAddress = vkt_bda(&t, &ser), .mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_SERIALIZE_KHR };
      vkCmdCopyAccelerationStructureToMemoryKHR(cb, &cm);
      VkMemoryBarrier mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                             .dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_HOST_READ_BIT };
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                             VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
      VkCopyMemoryToAccelerationStructureInfoKHR mc = { .sType = VK_STRUCTURE_TYPE_COPY_MEMORY_TO_ACCELERATION_STRUCTURE_INFO_KHR,
         .src.deviceAddress = vkt_bda(&t, &ser), .dst = tlasd.a, .mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_DESERIALIZE_KHR };
      vkCmdCopyMemoryToAccelerationStructureKHR(cb, &mc);
      t.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
      vkt_submit(&t, cb);
   }
   if (t.gpu) {
      VkAccelerationStructureVersionInfoKHR vi = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_VERSION_INFO_KHR, .pVersionData = ser.map };
      VkAccelerationStructureCompatibilityKHR compat = 99;
      vkGetDeviceAccelerationStructureCompatibilityKHR(t.dev, &vi, &compat);
      const uint64_t *sh = (const uint64_t *)((const uint8_t *)ser.map + 32);
      printf("serialized: compat %d, serialized size %llu, deserialized size %llu, blas pointers %llu: %llx %llx %llx\n", compat,
             (unsigned long long)sh[0], (unsigned long long)sh[1], (unsigned long long)sh[2],
             (unsigned long long)sh[3], (unsigned long long)sh[4], (unsigned long long)sh[5]);
      checks++;
      VKT_CHECK(compat == VK_ACCELERATION_STRUCTURE_COMPATIBILITY_COMPATIBLE_KHR && sh[0] == ssz[1] && sh[2] == 5 &&
                sh[3] == blas0.addr && sh[4] == blas0.addr && sh[5] == blas1.addr, "serialization header");
   }
   struct vkt_buf ib2 = vkt_buffer_bda(&t, 5 * sizeof(VkAccelerationStructureInstanceKHR), in);
   fill_instances(ib2.map, blas0c.addr, blas1.addr);
   VkAccelerationStructureGeometryKHR gi2 = tlas_geom(&t, &ib2);
   struct as tlas2 = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, &gi2, &c5, 1, 0, 0, 0);
   struct as *again[3] = { &tlasc, &tlasd, &tlas2 };
   const char *names[3] = { "CS cloned TLAS", "CS deserialized TLAS", "CS TLAS over compacted BLAS" };
   for (int k = 0; k < 3; k++) {
      memset(out.map, 0, out.size);
      VkDescriptorSet s = make_set(&t, again[k], &out);
      dispatch(&t, cs, s, &P, groups, 0, 0);
      if (t.gpu) compare(names[k], out.map, 0);
   }

   /* throughput */
   if (!getenv("VKT_RT_PERF") || atoi(getenv("VKT_RT_PERF"))) {
      const int N = 256, V = N + 1;
      struct vkt_buf hv = vkt_buffer_bda(&t, (size_t)V * V * 12, in);
      struct vkt_buf hi = vkt_buffer_bda(&t, (size_t)N * N * 6 * 4, in);
      float *pv = hv.map; uint32_t *pi = hi.map;
      for (int y = 0; y < V; y++)
         for (int x = 0; x < V; x++) {
            float fx = x / (float)N, fy = y / (float)N;
            pv[(y * V + x) * 3 + 0] = fx * 4 - 1.5f;
            pv[(y * V + x) * 3 + 1] = fy * 4 + 1.0f;
            pv[(y * V + x) * 3 + 2] = 0.15f * sinf(fx * 23) * cosf(fy * 17) + 0.1f * sinf((fx + fy) * 41);
         }
      for (int y = 0; y < N; y++)
         for (int x = 0; x < N; x++) {
            uint32_t a = y * V + x, *q = pi + (y * N + x) * 6;
            q[0] = a; q[1] = a + 1; q[2] = a + V; q[3] = a + 1; q[4] = a + V + 1; q[5] = a + V;
         }
      VkAccelerationStructureGeometryKHR gh = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
         .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR, .flags = VK_GEOMETRY_OPAQUE_BIT_KHR,
         .geometry.triangles = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
            .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT, .vertexData.deviceAddress = vkt_bda(&t, &hv), .vertexStride = 12,
            .maxVertex = V * V - 1, .indexType = VK_INDEX_TYPE_UINT32, .indexData.deviceAddress = vkt_bda(&t, &hi) } };
      uint32_t nt = N * N * 2, one = 1;
      VkQueryPoolCreateInfo tci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 8 };
      VkQueryPool ts; VKR(t.vkCreateQueryPool(t.dev, &tci, NULL, &ts));
      struct as hb = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, &gh, &nt, 1,
                           VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, ts, 0);
      struct vkt_buf hib = vkt_buffer_bda(&t, sizeof(VkAccelerationStructureInstanceKHR), in);
      VkAccelerationStructureInstanceKHR *hi1 = hib.map;
      memcpy(hi1->transform.matrix, id, sizeof(id)); hi1->mask = 0xff; hi1->accelerationStructureReference = hb.addr;
      VkAccelerationStructureGeometryKHR ghi = tlas_geom(&t, &hib);
      struct as ht = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, &ghi, &one, 1, 0, 0, 0);
      struct vkt_buf po = vkt_buffer(&t, 1024 * 768 * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
      VkDescriptorSet sp = make_set(&t, &ht, &po);
      VkPipeline perf = compute_pipe(&t, "rtqperf.comp");
      struct push pp2 = { 1024, 768, 0, 0, 0, 0, 0, 0 };
      dispatch(&t, perf, sp, &pp2, 1024 * 768 / 64, 0, 0); /* warm-up */
      dispatch(&t, perf, sp, &pp2, 1024 * 768 / 64, ts, 2);
      uint64_t tv[4] = { 0 };
      if (t.gpu) t.vkGetQueryPoolResults(t.dev, ts, 0, 4, sizeof(tv), tv, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
      double per = t.props.limits.timestampPeriod;
      double bms = (tv[1] - tv[0]) * per / 1e6, tms = (tv[3] - tv[2]) * per / 1e6;
      int hit = 0;
      for (int r = 0; r < 1024 * 768; r++) hit += ((float *)po.map)[r] > 0;
      printf("PERF heightfield %u triangles: BLAS build %.2f ms (%llu bytes); 786432 primary rays %.2f ms = %.2f Mrays/s, %d hits\n",
             nt, bms, (unsigned long long)hb.size, tms, tms > 0 ? 786432 / tms / 1000.0 : 0, hit);
      if (t.gpu) { checks++; VKT_CHECK(hit > 100000, "heightfield hits %d", hit); }
   }
   return vkt_done(&t, "rtq", checks);
}
