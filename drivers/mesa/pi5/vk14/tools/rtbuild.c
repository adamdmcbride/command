/* VK_KHR_acceleration_structure on the GPU (R-0667, patch 0039): builds a
 * triangle BLAS (indexed, 2 geometries), an AABB BLAS and a TLAS of 3
 * instances, copies one, serializes and deserializes the TLAS, then walks
 * every structure on the CPU in the V3DV layout (bvh/v3dv_bvh.h):
 * each primitive appears once with its geometry id, every box holds its
 * child, instance nodes hold the BLAS address and inverse transforms, the
 * header and serialized data hold the sizes, UUIDs and instance list.
 * Then VK_KHR_ray_query: shaders/rayquery.comp traces a grid of rays
 * through the TLAS and the CPU checks every closest hit by brute force.
 * Without a GPU (shim) it only records the builds and compiles the
 * shaders (the builder's and the ray query) through the V3D compiler.
 *   rtbuild ICD SPV_DIR    (VKT_GPU=1 submits and checks; sets V3DV_RT=1)
 */
#include "vkt.h"
#include <math.h>

/* bvh/v3dv_bvh.h, as the GPU writes it */
struct aabb { float min[3], max[3]; };
struct hdr { struct aabb bounds; uint32_t compacted, serialization, instances, leaf_off;
             uint64_t self; uint32_t internal, copy_dispatch[3]; };
struct box { struct aabb b[2]; uint32_t child[2]; };
struct tri { float c[3][3]; uint32_t pad, prim, geom; };
struct aabbn { struct aabb b; uint32_t prim, geom; };
struct inst { uint64_t bvh; uint32_t custom_mask, sbt_flags; float wto[3][4]; uint32_t pad, id; float otw[3][4]; };
_Static_assert(sizeof(struct hdr) == 64, "hdr");
_Static_assert(sizeof(struct box) == 56, "box");
_Static_assert(sizeof(struct inst) == 120, "inst");

#ifndef NT
#define NT 64 /* triangles per geometry */
#endif
#define NA 16 /* boxes */

static PFN_vkCreateAccelerationStructureKHR CreateAS;
static PFN_vkGetAccelerationStructureBuildSizesKHR BuildSizes;
static PFN_vkCmdBuildAccelerationStructuresKHR CmdBuild;
static PFN_vkGetAccelerationStructureDeviceAddressKHR ASAddr;
static PFN_vkCmdCopyAccelerationStructureKHR CmdCopy;
static PFN_vkCmdCopyAccelerationStructureToMemoryKHR CmdSerialize;
static PFN_vkCmdCopyMemoryToAccelerationStructureKHR CmdDeserialize;
static PFN_vkCmdWriteAccelerationStructuresPropertiesKHR CmdWriteProps;

struct as { VkAccelerationStructureKHR h; struct vkt_buf buf; uint64_t addr; };

static struct as make_as(struct vkt *t, VkAccelerationStructureTypeKHR type, VkDeviceSize size)
{
   struct as a;
   a.buf = vkt_buffer_bda(t, size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
   VkAccelerationStructureCreateInfoKHR ci = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
      .buffer = a.buf.b, .size = size, .type = type };
   VKR(CreateAS(t->dev, &ci, NULL, &a.h));
   VkAccelerationStructureDeviceAddressInfoKHR ai = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
      .accelerationStructure = a.h };
   a.addr = ASAddr(t->dev, &ai);
   return a;
}

static struct as build(struct vkt *t, VkAccelerationStructureTypeKHR type, const VkAccelerationStructureGeometryKHR *g,
                       const uint32_t *counts, uint32_t ng)
{
   VkAccelerationStructureBuildGeometryInfoKHR bi = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
      .type = type, .flags = VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR,
      .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, .geometryCount = ng, .pGeometries = g };
   VkAccelerationStructureBuildSizesInfoKHR sz = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
   BuildSizes(t->dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi, counts, &sz);
   printf("RTBUILD sizes type %d: as %llu scratch %llu\n", type, (unsigned long long)sz.accelerationStructureSize,
          (unsigned long long)sz.buildScratchSize);
   struct as a = make_as(t, type, sz.accelerationStructureSize);
   struct vkt_buf scratch = vkt_buffer_bda(t, sz.buildScratchSize + 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   bi.dstAccelerationStructure = a.h;
   bi.scratchData.deviceAddress = (vkt_bda(t, &scratch) + 255) & ~255ull;
   VkAccelerationStructureBuildRangeInfoKHR r[4] = {0};
   const VkAccelerationStructureBuildRangeInfoKHR *pr = r;
   for (uint32_t i = 0; i < ng; i++) r[i].primitiveCount = counts[i];
   VkCommandBuffer cb = vkt_begin(t);
   CmdBuild(cb, 1, &bi, &pr);
   vkt_submit(t, cb);
   return a;
}

static int contains(const struct aabb *o, const float *p)
{
   for (int k = 0; k < 3; k++)
      if (!(p[k] >= o->min[k] && p[k] <= o->max[k])) return 0;
   return 1;
}

static int box_in(const struct aabb *o, const struct aabb *i)
{
   return contains(o, i->min) && contains(o, i->max);
}

/* Walks the tree; seen[prim + geom * NT] counts leaves; returns max depth */
static int walk(const uint8_t *m, uint32_t node, const struct aabb *parent, int depth, int *seen, int nseen,
                int type, int *bad)
{
   if (depth > 64) { (*bad)++; return depth; }
   const uint32_t off = node & ~3u, kind = node & 3u;
   if (kind == 1) {
      const struct box *b = (const void *)(m + off);
      int d = depth;
      for (int c = 0; c < 2; c++) {
         if (b->child[c] == 0xffffffffu) continue;
         if (parent && !box_in(parent, &b->b[c])) (*bad)++;
         int cd = walk(m, b->child[c], &b->b[c], depth + 1, seen, nseen, type, bad);
         if (cd > d) d = cd;
      }
      return d;
   }
   if (kind != (uint32_t)type) { (*bad)++; return depth; }
   if (kind == 0) {
      const struct tri *tr = (const void *)(m + off);
      for (int v = 0; v < 3; v++) if (parent && !contains(parent, tr->c[v])) (*bad)++;
      int idx = tr->prim + (tr->geom & 0xffffff) * NT;
      if (idx < nseen) seen[idx]++; else (*bad)++;
   } else if (kind == 3) {
      const struct aabbn *a = (const void *)(m + off);
      if (parent && !box_in(parent, &a->b)) (*bad)++;
      if (a->prim < (uint32_t)nseen) seen[a->prim]++; else (*bad)++;
   } else {
      const struct inst *in = (const void *)(m + off);
      if (in->id < (uint32_t)nseen) seen[in->id]++; else (*bad)++;
   }
   return depth;
}

/* Checks one structure in host memory: header, tree, every leaf once */
static void check(const char *name, const uint8_t *m, uint64_t self, int type, int nleaves, int *checks)
{
   const struct hdr *h = (const void *)m;
   int seen[2 * NT] = {0}, bad = 0;
   int depth = walk(m, 64 | 1, NULL, 0, seen, nleaves, type, &bad);
   int missing = 0;
   for (int i = 0; i < nleaves; i++) missing += seen[i] != 1;
   printf("RTBUILD %s: internal %u leaf_off %u compacted %u serial %u instances %u depth %d bad %d missing %d "
          "bounds (%g %g %g)-(%g %g %g)\n", name, h->internal, h->leaf_off, h->compacted, h->serialization,
          h->instances, depth, bad, missing, h->bounds.min[0], h->bounds.min[1], h->bounds.min[2],
          h->bounds.max[0], h->bounds.max[1], h->bounds.max[2]);
   (*checks) += 3;
   VKT_CHECK(h->self == self, "%s self_ptr %llx != %llx", name, (unsigned long long)h->self, (unsigned long long)self);
   VKT_CHECK(bad == 0 && missing == 0, "%s tree: bad %d missing %d", name, bad, missing);
   VKT_CHECK(h->internal == (uint32_t)(nleaves > 1 ? nleaves - 1 : 1),
             "%s internal nodes %u for %d leaves", name, h->internal, nleaves);
}

int main(int argc, char **argv)
{
   setenv("V3DV_RT", "1", 1);
   struct vkt t;
   VkPhysicalDeviceRayQueryFeaturesKHR rqf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR };
   VkPhysicalDeviceAccelerationStructureFeaturesKHR asf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rqf };
   const char *ext[] = { "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations", "VK_KHR_ray_query" };
   vkt_init(&t, argc, argv, &asf, ext, 3);
   int checks = 0;
   /* every vertex format the runtime BVH builder reads carries the AS vertex buffer bit */
   {
      PFN_vkGetPhysicalDeviceFormatProperties2 fp2 =
         (PFN_vkGetPhysicalDeviceFormatProperties2)t.gipa(t.inst, "vkGetPhysicalDeviceFormatProperties2");
      static const VkFormat vf[] = { VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
         VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16_SNORM,
         VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16A16_SNORM, VK_FORMAT_R16G16B16A16_UNORM, VK_FORMAT_R8G8_SNORM,
         VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8A8_SNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_A2B10G10R10_UNORM_PACK32 };
      unsigned missing = 0;
      for (unsigned i = 0; i < sizeof(vf) / sizeof(vf[0]); i++) {
         VkFormatProperties3 p3 = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3 };
         VkFormatProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &p3 };
         fp2(t.pd, vf[i], &p2);
         if (!(p3.bufferFeatures & VK_FORMAT_FEATURE_2_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR) ||
             !(p2.formatProperties.bufferFeatures & VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR)) {
            missing++; printf("RTBUILD format %d lacks the AS vertex buffer bit\n", vf[i]);
         }
      }
      checks++; VKT_CHECK(missing == 0, "%u vertex formats lack the AS vertex buffer bit", missing);
   }
#define GET(v, n) v = (void *)t.gipa(t.inst, n); VKT_CHECK(v, "no %s", n); if (!v) return vkt_done(&t, "rtbuild", 1)
   GET(CreateAS, "vkCreateAccelerationStructureKHR");
   GET(BuildSizes, "vkGetAccelerationStructureBuildSizesKHR");
   GET(CmdBuild, "vkCmdBuildAccelerationStructuresKHR");
   GET(ASAddr, "vkGetAccelerationStructureDeviceAddressKHR");
   GET(CmdCopy, "vkCmdCopyAccelerationStructureKHR");
   GET(CmdSerialize, "vkCmdCopyAccelerationStructureToMemoryKHR");
   GET(CmdDeserialize, "vkCmdCopyMemoryToAccelerationStructureKHR");
   GET(CmdWriteProps, "vkCmdWriteAccelerationStructuresPropertiesKHR");

   const VkBufferUsageFlags in_use = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
   /* Triangles: a grid of NT per geometry, geometry 1 shifted up in z, indexed */
   struct vkt_buf vb = vkt_buffer_bda(&t, 2 * NT * 36, in_use);
   struct vkt_buf ib = vkt_buffer_bda(&t, 2 * NT * 3 * 4, in_use);
   float *v = vb.map; uint32_t *ix = ib.map;
   for (int g = 0; g < 2; g++)
      for (int i = 0; i < NT; i++) {
         float x = (float)(i % 8), y = (float)(i / 8), z = 3.0f * g + 0.1f * (i % 5);
         float *p = v + (g * NT + i) * 9;
         p[0] = x; p[1] = y; p[2] = z; p[3] = x + 1; p[4] = y; p[5] = z; p[6] = x; p[7] = y + 1; p[8] = z;
         for (int k = 0; k < 3; k++) ix[(g * NT + i) * 3 + k] = i * 3 + k;
      }
   VkAccelerationStructureGeometryKHR tg[2];
   for (int g = 0; g < 2; g++) {
      tg[g] = (VkAccelerationStructureGeometryKHR){ .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
         .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR, .flags = g ? 0 : VK_GEOMETRY_OPAQUE_BIT_KHR };
      tg[g].geometry.triangles = (VkAccelerationStructureGeometryTrianglesDataKHR){
         .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
         .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT, .vertexStride = 12, .maxVertex = NT * 3 - 1,
         .indexType = VK_INDEX_TYPE_UINT32 };
      tg[g].geometry.triangles.vertexData.deviceAddress = vkt_bda(&t, &vb) + g * NT * 36;
      tg[g].geometry.triangles.indexData.deviceAddress = vkt_bda(&t, &ib) + g * NT * 12;
   }
   const uint32_t tcounts[2] = { NT, NT };
   struct as blas = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, tg, tcounts, 2);

   /* AABBs */
   struct vkt_buf ab = vkt_buffer_bda(&t, NA * 24, in_use);
   float *a = ab.map;
   for (int i = 0; i < NA; i++) {
      float x = 2.0f * i;
      a[i * 6 + 0] = x; a[i * 6 + 1] = -1; a[i * 6 + 2] = 0; a[i * 6 + 3] = x + 1; a[i * 6 + 4] = 1; a[i * 6 + 5] = 0.5f;
   }
   VkAccelerationStructureGeometryKHR ag = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_AABBS_KHR };
   ag.geometry.aabbs = (VkAccelerationStructureGeometryAabbsDataKHR){
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR, .stride = 24 };
   ag.geometry.aabbs.data.deviceAddress = vkt_bda(&t, &ab);
   const uint32_t acount = NA;
   struct as aabbs = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, &ag, &acount, 1);

   /* TLAS: 3 instances, translated and one scaled, mask 0x0f on the last */
   struct vkt_buf instb = vkt_buffer_bda(&t, 3 * sizeof(VkAccelerationStructureInstanceKHR), in_use);
   VkAccelerationStructureInstanceKHR *ins = instb.map;
   for (int i = 0; i < 3; i++) {
      VkTransformMatrixKHR m = { { { 1, 0, 0, 10.0f * i }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } };
      if (i == 2) { m.matrix[0][0] = 2; m.matrix[1][1] = 0.5f; }
      ins[i] = (VkAccelerationStructureInstanceKHR){ .transform = m, .instanceCustomIndex = 100 + i,
         .mask = i == 2 ? 0x0f : 0xff, .instanceShaderBindingTableRecordOffset = i,
         .accelerationStructureReference = i == 1 ? aabbs.addr : blas.addr };
   }
   VkAccelerationStructureGeometryKHR ig = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR };
   ig.geometry.instances = (VkAccelerationStructureGeometryInstancesDataKHR){
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR };
   ig.geometry.instances.data.deviceAddress = vkt_bda(&t, &instb);
   const uint32_t icount = 3;
   struct as tlas = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, &ig, &icount, 1);
   checks += 3;

   /* Copy the triangle BLAS; serialize and deserialize the TLAS */
   struct as blas2 = make_as(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, blas.buf.size);
   struct vkt_buf ser = vkt_buffer_bda(&t, tlas.buf.size + 4096, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct as tlas2 = make_as(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, tlas.buf.size);
   VkCommandBuffer cb = vkt_begin(&t);
   VkCopyAccelerationStructureInfoKHR ci = { .sType = VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR,
      .src = blas.h, .dst = blas2.h, .mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_CLONE_KHR };
   CmdCopy(cb, &ci);
   VkCopyAccelerationStructureToMemoryInfoKHR si = { .sType = VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_TO_MEMORY_INFO_KHR,
      .src = tlas.h, .mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_SERIALIZE_KHR };
   si.dst.deviceAddress = vkt_bda(&t, &ser);
   CmdSerialize(cb, &si);
   vkt_submit(&t, cb);
   cb = vkt_begin(&t);
   VkCopyMemoryToAccelerationStructureInfoKHR di = { .sType = VK_STRUCTURE_TYPE_COPY_MEMORY_TO_ACCELERATION_STRUCTURE_INFO_KHR,
      .dst = tlas2.h, .mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_DESERIALIZE_KHR };
   di.src.deviceAddress = vkt_bda(&t, &ser);
   CmdDeserialize(cb, &di);
   vkt_submit(&t, cb);
   checks += 2;

   /* Property queries: compacted size and serialization size of the
    * triangle BLAS and the TLAS, bottom-level pointers of the TLAS
    */
   const VkQueryType qt[3] = { VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR,
                               VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_SIZE_KHR,
                               VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_BOTTOM_LEVEL_POINTERS_KHR };
   VkQueryPool qp[3];
   VkAccelerationStructureKHR qas[2] = { blas.h, tlas.h };
   cb = vkt_begin(&t);
   for (int i = 0; i < 3; i++) {
      VkQueryPoolCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = qt[i], .queryCount = 2 };
      VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &qp[i]));
      t.vkCmdResetQueryPool(cb, qp[i], 0, 2);
      CmdWriteProps(cb, 2, qas, qt[i], qp[i], 0);
   }
   vkt_submit(&t, cb);
   checks++;

   /* Ray queries through the TLAS */
   const uint32_t RW = 74, RH = 24, RN = RW * RH;
   const float RX0 = -0.87f, RY0 = -1.79f, RSTEP = 0.5f;
   struct vkt_buf rout = vkt_buffer(&t, RN * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   {
      VkDescriptorSetLayoutBinding lb[2] = {
         { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, .descriptorCount = 1,
           .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT },
         { .binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1,
           .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT } };
      VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = lb };
      VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
      VkPushConstantRange pcr = { .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = 20 };
      VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                          .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
      VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));
      VkComputePipelineCreateInfo cci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl,
         .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                    .module = vkt_shader(&t, "rayquery.comp"), .pName = "main" } };
      VkPipeline pipe; VKR(t.vkCreateComputePipelines(t.dev, VK_NULL_HANDLE, 1, &cci, NULL, &pipe));
      VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
      VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
      VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
      VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp,
                                           .descriptorSetCount = 1, .pSetLayouts = &dsl };
      VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
      VkWriteDescriptorSetAccelerationStructureKHR wa = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
                                                          .accelerationStructureCount = 1, .pAccelerationStructures = &tlas.h };
      VkDescriptorBufferInfo bi = { rout.b, 0, VK_WHOLE_SIZE };
      VkWriteDescriptorSet w[2] = {
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .pNext = &wa, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
           .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR },
         { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1,
           .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi } };
      t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);
      struct { uint32_t n, w; float x0, y0, step; } pc = { RN, RW, RX0, RY0, RSTEP };
      cb = vkt_begin(&t);
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
      t.vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
      t.vkCmdDispatch(cb, (RN + 63) / 64, 1, 1);
      vkt_submit(&t, cb);
      checks++;
   }

   if (t.gpu) {
      check("blas-triangles", blas.buf.map, blas.addr, 0, 2 * NT, &checks);
      check("blas-aabbs", aabbs.buf.map, aabbs.addr, 3, NA, &checks);
      check("tlas", tlas.buf.map, tlas.addr, 2, 3, &checks);
      check("blas-copy", blas2.buf.map, blas2.addr, 0, 2 * NT, &checks);
      check("tlas-deserialized", tlas2.buf.map, tlas2.addr, 2, 3, &checks);

      /* property queries against the headers */
      const struct hdr *hb = blas.buf.map, *ht = tlas.buf.map;
      const uint64_t want[3][2] = { { hb->compacted, ht->compacted }, { hb->serialization, ht->serialization },
                                    { hb->instances * 8ull, ht->instances * 8ull } };
      for (int i = 0; i < 3; i++) {
         uint64_t r[2] = { 0, 0 };
         VkResult qr = t.vkGetQueryPoolResults(t.dev, qp[i], 0, 2, sizeof(r), r, 8,
                                               VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
         printf("RTBUILD query %d: %llu %llu (header %llu %llu) rc %d\n", qt[i], (unsigned long long)r[0],
                (unsigned long long)r[1], (unsigned long long)want[i][0], (unsigned long long)want[i][1], qr);
         checks++;
         VKT_CHECK(qr == VK_SUCCESS && r[0] == want[i][0] && r[1] == want[i][1], "query type %d", qt[i]);
      }

      /* triangle flags: geometry 0 opaque */
      const struct hdr *h = blas.buf.map;
      const struct tri *tr = (const void *)((const uint8_t *)blas.buf.map + h->leaf_off);
      int opaque_ok = 1;
      for (int i = 0; i < 2 * NT; i++) {
         int g = tr[i].geom & 0xffffff, op = !!(tr[i].geom & 0x80000000u);
         if (op != (g == 0)) opaque_ok = 0;
      }
      checks++;
      VKT_CHECK(opaque_ok, "triangle opaque flags");

      /* instance nodes */
      const struct hdr *th = tlas.buf.map;
      const struct inst *in = (const void *)((const uint8_t *)tlas.buf.map + th->leaf_off);
      for (int i = 0; i < 3; i++) {
         const struct inst *n = &in[i];
         int k = n->id;
         if (k < 0 || k > 2) { VKT_CHECK(0, "instance id %d", k); continue; }
         float err = 0;
         /* wto * otw (as 4x4 affine) == identity */
         for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) {
               float s = 0;
               for (int j = 0; j < 3; j++) s += n->wto[r][j] * (c < 3 ? n->otw[j][c] : n->otw[j][3]);
               if (c == 3) s += n->wto[r][3];
               err = fmaxf(err, fabsf(s - (r == c ? 1.0f : 0.0f)));
            }
         uint64_t want = k == 1 ? aabbs.addr : blas.addr;
         printf("RTBUILD instance %d: bvh %llx custom %u mask %x sbt %u flags %x inverse error %g\n", k,
                (unsigned long long)n->bvh, n->custom_mask & 0xffffff, n->custom_mask >> 24,
                n->sbt_flags & 0xffffff, n->sbt_flags >> 24, err);
         checks += 3;
         VKT_CHECK(n->bvh == want, "instance %d bvh %llx != %llx", k, (unsigned long long)n->bvh, (unsigned long long)want);
         VKT_CHECK((n->custom_mask & 0xffffff) == (uint32_t)(100 + k) && (n->custom_mask >> 24) == (k == 2 ? 0x0fu : 0xffu),
                   "instance %d custom/mask %x", k, n->custom_mask);
         VKT_CHECK(err < 1e-5f, "instance %d inverse error %g", k, err);
      }

      /* serialized data: UUIDs nonzero, sizes, instance list */
      const uint8_t *s = ser.map;
      const uint64_t *sz = (const void *)(s + 32);
      const uint64_t *list = (const void *)(s + 56);
      int uuid_nonzero = 0;
      for (int i = 0; i < 32; i++) uuid_nonzero |= s[i];
      printf("RTBUILD serialized: size %llu deserialization %llu instances %llu list %llx %llx %llx\n",
             (unsigned long long)sz[0], (unsigned long long)sz[1], (unsigned long long)sz[2],
             (unsigned long long)list[0], (unsigned long long)list[1], (unsigned long long)list[2]);
      checks += 3;
      VKT_CHECK(uuid_nonzero, "serialized UUIDs are zero");
      VKT_CHECK(sz[0] == th->serialization && sz[1] == th->compacted && sz[2] == 3, "serialized sizes");
      int lok = 1;
      for (int i = 0; i < 3; i++) lok &= list[i] == in[i].bvh;
      VKT_CHECK(lok, "serialized instance list");

      /* ray queries: brute force over the instances (axis-aligned
       * transforms: object z = world z, the ray stays along -z)
       */
      const uint32_t *ro = rout.map;
      int rq_bad = 0, rq_hits = 0, rq_aabb = 0;
      for (uint32_t r = 0; r < RN; r++) {
         const float wx = RX0 + (float)(r % RW) * RSTEP, wy = RY0 + (float)(r / RW) * RSTEP;
         float best = 100.0f; uint32_t type = 0, custom = 0, primgeom = 0;
         for (int k = 0; k < 3; k++) {
            const VkTransformMatrixKHR *m = &ins[k].transform;
            const float ox = (wx - m->matrix[0][3]) / m->matrix[0][0], oy = (wy - m->matrix[1][3]) / m->matrix[1][1];
            if (k == 1) {
               for (int pi = 0; pi < NA; pi++) {
                  if (ox >= 2.0f * pi && ox <= 2.0f * pi + 1 && oy >= -1 && oy <= 1 && 9.5f < best) {
                     best = 9.5f; type = 2; custom = 100 + k; primgeom = pi;
                  }
               }
               continue;
            }
            for (int g = 0; g < 2; g++)
               for (int pi = 0; pi < NT; pi++) {
                  const float *q = v + (g * NT + pi) * 9;
                  const float u = ox - q[0], w2 = oy - q[1];
                  const float tt = 10.0f - q[2];
                  if (u >= 0 && w2 >= 0 && u + w2 <= 1 && tt < best) {
                     best = tt; type = 1; custom = 100 + k; primgeom = pi | g << 16;
                  }
               }
         }
         float gt; memcpy(&gt, &ro[r * 4 + 1], 4);
         const int ok = ro[r * 4] == type && (!type || (fabsf(gt - best) < 1e-4f && ro[r * 4 + 2] == custom &&
                                                         ro[r * 4 + 3] == primgeom));
         if (type) rq_hits++;
         if (type == 2) rq_aabb++;
         if (!ok && rq_bad++ < 8)
            printf("RTBUILD ray %u (%g %g): got type %u t %g custom %u prim/geom %x, want type %u t %g custom %u prim/geom %x\n",
                   r, wx, wy, ro[r * 4], gt, ro[r * 4 + 2], ro[r * 4 + 3], type, best, custom, primgeom);
      }
      printf("RTBUILD ray query: %u rays, %d hits (%d AABB), %d wrong\n", RN, rq_hits, rq_aabb, rq_bad);
      checks++;
      VKT_CHECK(rq_bad == 0, "ray query: %d of %u rays wrong", rq_bad, RN);
   }
   return vkt_done(&t, "rtbuild", checks);
}
