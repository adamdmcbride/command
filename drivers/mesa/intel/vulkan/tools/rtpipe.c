/* VK_KHR_ray_tracing_pipeline (from the Pi lane, claude/pi5-vk14 tools; HasVK copy): a TLAS of a triangle BLAS and
 * an AABB BLAS, a pipeline of raygen, 2 miss groups, a triangle hit group
 * (closest hit) and a procedural hit group (intersection, any hit that
 * ignores every third box, closest hit), a callable with a shader record
 * called from raygen. The SBT lives in a device-address buffer filled
 * from vkGetRayTracingShaderGroupHandlesKHR. A W x H grid of rays (down
 * -z) is traced three times: vkCmdTraceRaysKHR, vkCmdTraceRaysIndirectKHR
 * and vkCmdTraceRaysIndirect2KHR, each into its own part of the output;
 * under VKT_GPU=1 the CPU checks every pixel (hit kind, t, custom index,
 * primitive, attributes, instance, miss shader, callable result, launch
 * id and size). Without a GPU (shim) it creates the pipeline (the whole
 * kernel through the V3D compiler) and records the traces.
 *   rtpipe ICD SPV_DIR    (VKT_GPU=1 submits and checks; sets HASVK_RT_PIPELINE=1)
 */
#include "vkt.h"
#include <math.h>

#define NT 64 /* triangles: lower-left halves of an 8x8 grid of unit cells */
#define NA 16 /* boxes */

static PFN_vkCreateAccelerationStructureKHR CreateAS;
static PFN_vkGetAccelerationStructureBuildSizesKHR BuildSizes;
static PFN_vkCmdBuildAccelerationStructuresKHR CmdBuild;
static PFN_vkGetAccelerationStructureDeviceAddressKHR ASAddr;
static PFN_vkCreateRayTracingPipelinesKHR CreateRTP;
static PFN_vkGetRayTracingShaderGroupHandlesKHR GroupHandles;
static PFN_vkGetRayTracingShaderGroupStackSizeKHR GroupStack;
static PFN_vkCmdTraceRaysKHR CmdTrace;
static PFN_vkCmdTraceRaysIndirectKHR CmdTraceIndirect;
static PFN_vkCmdTraceRaysIndirect2KHR CmdTraceIndirect2;
static PFN_vkCmdSetRayTracingPipelineStackSizeKHR CmdStackSize;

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
                       uint32_t count)
{
   VkAccelerationStructureBuildGeometryInfoKHR bi = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
      .type = type, .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, .geometryCount = 1, .pGeometries = g };
   VkAccelerationStructureBuildSizesInfoKHR sz = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
   BuildSizes(t->dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi, &count, &sz);
   struct as a = make_as(t, type, sz.accelerationStructureSize);
   struct vkt_buf scratch = vkt_buffer_bda(t, sz.buildScratchSize + 256, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   bi.dstAccelerationStructure = a.h;
   bi.scratchData.deviceAddress = (vkt_bda(t, &scratch) + 255) & ~255ull;
   VkAccelerationStructureBuildRangeInfoKHR r = { .primitiveCount = count };
   const VkAccelerationStructureBuildRangeInfoKHR *pr = &r;
   VkCommandBuffer cb = vkt_begin(t);
   CmdBuild(cb, 1, &bi, &pr);
   vkt_submit(t, cb);
   return a;
}

static VkPipelineShaderStageCreateInfo stage(struct vkt *t, VkShaderStageFlagBits s, const char *name)
{
   return (VkPipelineShaderStageCreateInfo){ .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .stage = s, .module = vkt_shader(t, name), .pName = "main" };
}

static VkRayTracingShaderGroupCreateInfoKHR group(VkRayTracingShaderGroupTypeKHR type, uint32_t general,
                                                  uint32_t chit, uint32_t ahit, uint32_t isec)
{
   return (VkRayTracingShaderGroupCreateInfoKHR){ .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
      .type = type, .generalShader = general, .closestHitShader = chit, .anyHitShader = ahit,
      .intersectionShader = isec };
}

int main(int argc, char **argv)
{
   setenv("HASVK_RT_PIPELINE", "1", 1);
   struct vkt t;
   VkPhysicalDeviceRayTracingMaintenance1FeaturesKHR m1f = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_MAINTENANCE_1_FEATURES_KHR };
   VkPhysicalDeviceRayTracingPipelineFeaturesKHR rtf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR, .pNext = &m1f };
   VkPhysicalDeviceAccelerationStructureFeaturesKHR asf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rtf };
   const char *ext[] = { "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations",
                         "VK_KHR_ray_tracing_pipeline", "VK_KHR_ray_tracing_maintenance1" };
   vkt_init(&t, argc, argv, &asf, ext, 4);
   int checks = 0;
#define GET(v, n) v = (void *)t.gipa(t.inst, n); VKT_CHECK(v, "no %s", n); if (!v) return vkt_done(&t, "rtpipe", 1)
   GET(CreateAS, "vkCreateAccelerationStructureKHR");
   GET(BuildSizes, "vkGetAccelerationStructureBuildSizesKHR");
   GET(CmdBuild, "vkCmdBuildAccelerationStructuresKHR");
   GET(ASAddr, "vkGetAccelerationStructureDeviceAddressKHR");
   GET(CreateRTP, "vkCreateRayTracingPipelinesKHR");
   GET(GroupHandles, "vkGetRayTracingShaderGroupHandlesKHR");
   GET(GroupStack, "vkGetRayTracingShaderGroupStackSizeKHR");
   GET(CmdTrace, "vkCmdTraceRaysKHR");
   GET(CmdTraceIndirect, "vkCmdTraceRaysIndirectKHR");
   GET(CmdTraceIndirect2, "vkCmdTraceRaysIndirect2KHR");
   GET(CmdStackSize, "vkCmdSetRayTracingPipelineStackSizeKHR");

   /* features and properties */
   checks += 2;
   printf("RTPIPE features: pipeline %u indirect %u culling %u capture %u maintenance1 %u indirect2 %u\n",
          rtf.rayTracingPipeline, rtf.rayTracingPipelineTraceRaysIndirect, rtf.rayTraversalPrimitiveCulling,
          rtf.rayTracingPipelineShaderGroupHandleCaptureReplay, m1f.rayTracingMaintenance1,
          m1f.rayTracingPipelineTraceRaysIndirect2);
   VKT_CHECK(rtf.rayTracingPipeline && rtf.rayTracingPipelineTraceRaysIndirect && m1f.rayTracingPipelineTraceRaysIndirect2,
             "ray tracing pipeline features");
   VkPhysicalDeviceRayTracingPipelinePropertiesKHR rtp = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &rtp };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   printf("RTPIPE properties: handle %u recursion %u stride %u base align %u handle align %u attribs %u invocations %u\n",
          rtp.shaderGroupHandleSize, rtp.maxRayRecursionDepth, rtp.maxShaderGroupStride, rtp.shaderGroupBaseAlignment,
          rtp.shaderGroupHandleAlignment, rtp.maxRayHitAttributeSize, rtp.maxRayDispatchInvocationCount);
   VKT_CHECK(rtp.shaderGroupHandleSize == 32 && rtp.maxRayRecursionDepth >= 1 && rtp.shaderGroupBaseAlignment == 64 &&
             rtp.shaderGroupHandleAlignment == 32 && rtp.maxRayHitAttributeSize >= 32, "ray tracing properties");

   const VkBufferUsageFlags in_use = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
   /* triangles: cell (i % 8, i / 8), z = 0.1 * (i % 5), opaque */
   struct vkt_buf vb = vkt_buffer_bda(&t, NT * 36, in_use);
   float *v = vb.map;
   for (int i = 0; i < NT; i++) {
      float x = (float)(i % 8), y = (float)(i / 8), z = 0.1f * (i % 5);
      float *q = v + i * 9;
      q[0] = x; q[1] = y; q[2] = z; q[3] = x + 1; q[4] = y; q[5] = z; q[6] = x; q[7] = y + 1; q[8] = z;
   }
   VkAccelerationStructureGeometryKHR tg = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR, .flags = VK_GEOMETRY_OPAQUE_BIT_KHR };
   tg.geometry.triangles = (VkAccelerationStructureGeometryTrianglesDataKHR){
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
      .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT, .vertexStride = 12, .maxVertex = NT * 3 - 1,
      .indexType = VK_INDEX_TYPE_NONE_KHR };
   tg.geometry.triangles.vertexData.deviceAddress = vkt_bda(&t, &vb);
   struct as blas = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, &tg, NT);

   /* boxes x 2p..2p+1, y -1..1, z 0..0.5, not opaque (any hit runs) */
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
   struct as aabbs = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, &ag, NA);

   /* TLAS: triangles at x 0 (hit group 0), boxes at x + 20 (hit group 1) */
   struct vkt_buf instb = vkt_buffer_bda(&t, 2 * sizeof(VkAccelerationStructureInstanceKHR), in_use);
   VkAccelerationStructureInstanceKHR *ins = instb.map;
   for (int i = 0; i < 2; i++) {
      VkTransformMatrixKHR m = { { { 1, 0, 0, 20.0f * i }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } };
      ins[i] = (VkAccelerationStructureInstanceKHR){ .transform = m, .instanceCustomIndex = 100 + i, .mask = 0xff,
         .instanceShaderBindingTableRecordOffset = i, .accelerationStructureReference = i ? aabbs.addr : blas.addr };
   }
   VkAccelerationStructureGeometryKHR ig = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR };
   ig.geometry.instances = (VkAccelerationStructureGeometryInstancesDataKHR){
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR };
   ig.geometry.instances.data.deviceAddress = vkt_bda(&t, &instb);
   struct as tlas = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, &ig, 2);
   checks += 3;

   /* layout: the TLAS and the output for raygen, push constants */
   const VkShaderStageFlags rgen = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
   VkDescriptorSetLayoutBinding lb[2] = {
      { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, .descriptorCount = 1, .stageFlags = rgen },
      { .binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = rgen } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = lb };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = rgen, .size = 16 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));

   /* pipeline */
   enum { S_RGEN, S_MISS0, S_MISS1, S_CHIT, S_INT, S_AHIT, S_CALL, NS };
   VkPipelineShaderStageCreateInfo st[NS] = {
      stage(&t, VK_SHADER_STAGE_RAYGEN_BIT_KHR, "rtpipe.rgen"),
      stage(&t, VK_SHADER_STAGE_MISS_BIT_KHR, "rtpipe0.rmiss"),
      stage(&t, VK_SHADER_STAGE_MISS_BIT_KHR, "rtpipe1.rmiss"),
      stage(&t, VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, "rtpipe.rchit"),
      stage(&t, VK_SHADER_STAGE_INTERSECTION_BIT_KHR, "rtpipe.rint"),
      stage(&t, VK_SHADER_STAGE_ANY_HIT_BIT_KHR, "rtpipe.rahit"),
      stage(&t, VK_SHADER_STAGE_CALLABLE_BIT_KHR, "rtpipe.rcall") };
   const uint32_t U = VK_SHADER_UNUSED_KHR;
   enum { G_RGEN, G_MISS0, G_MISS1, G_TRI, G_PROC, G_CALL, NG };
   VkRayTracingShaderGroupCreateInfoKHR gr[NG] = {
      group(VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR, S_RGEN, U, U, U),
      group(VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR, S_MISS0, U, U, U),
      group(VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR, S_MISS1, U, U, U),
      group(VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR, U, S_CHIT, U, U),
      group(VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR, U, S_CHIT, S_AHIT, S_INT),
      group(VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR, S_CALL, U, U, U) };
   VkRayTracingPipelineCreateInfoKHR rci = { .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
      .stageCount = NS, .pStages = st, .groupCount = NG, .pGroups = gr, .maxPipelineRayRecursionDepth = 1, .layout = pl };
   VkPipeline pipe = VK_NULL_HANDLE;
   VkResult pr = CreateRTP(t.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &rci, NULL, &pipe);
   printf("RTPIPE create: rc %d\n", pr);
   checks++;
   VKT_CHECK(pr == VK_SUCCESS && pipe, "vkCreateRayTracingPipelinesKHR rc %d", pr);
   if (pr != VK_SUCCESS)
      return vkt_done(&t, "rtpipe", checks);

   /* the same stages as a library pipeline (VK_KHR_pipeline_library, patch
    * 0051; rtpipe2 links one)
    */
   VkRayTracingPipelineCreateInfoKHR lib = rci;
   lib.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
   VkPipeline libp = VK_NULL_HANDLE;
   VkResult lr = CreateRTP(t.dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &lib, NULL, &libp);
   checks++;
   VKT_CHECK(lr == VK_SUCCESS && libp, "library pipeline rc %d", lr);
   if (libp)
      t.vkDestroyPipeline(t.dev, libp, NULL);

   uint8_t handles[NG * 32];
   VKR(GroupHandles(t.dev, pipe, 0, NG, sizeof(handles), handles));
   int distinct = 1;
   for (int i = 0; i < NG; i++)
      for (int j = 0; j < i; j++)
         if (!memcmp(handles + i * 32, handles + j * 32, 32)) distinct = 0;
   printf("RTPIPE handles:");
   for (int i = 0; i < NG; i++) { uint32_t h; memcpy(&h, handles + i * 32, 4); printf(" %u", h); }
   printf("; stack raygen %llu chit %llu isec %llu ahit %llu callable %llu\n",
          (unsigned long long)GroupStack(t.dev, pipe, G_RGEN, VK_SHADER_GROUP_SHADER_GENERAL_KHR),
          (unsigned long long)GroupStack(t.dev, pipe, G_TRI, VK_SHADER_GROUP_SHADER_CLOSEST_HIT_KHR),
          (unsigned long long)GroupStack(t.dev, pipe, G_PROC, VK_SHADER_GROUP_SHADER_INTERSECTION_KHR),
          (unsigned long long)GroupStack(t.dev, pipe, G_PROC, VK_SHADER_GROUP_SHADER_ANY_HIT_KHR),
          (unsigned long long)GroupStack(t.dev, pipe, G_CALL, VK_SHADER_GROUP_SHADER_GENERAL_KHR));
   checks++;
   VKT_CHECK(distinct, "group handles not distinct");

   /* SBT: 64-byte records; raygen, miss x2, hit x2, callable (record k = 11) */
   enum { R_RGEN = 0, R_MISS = 64, R_HIT = 192, R_CALL = 320, SBT_SIZE = 384 };
   struct vkt_buf sbt = vkt_buffer_bda(&t, SBT_SIZE + 64, VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR);
   const uint64_t sbt_base = (vkt_bda(&t, &sbt) + 63) & ~63ull;
   uint8_t *sm = (uint8_t *)sbt.map + (sbt_base - vkt_bda(&t, &sbt));
   memset(sm, 0, SBT_SIZE);
   memcpy(sm + R_RGEN, handles + G_RGEN * 32, 32);
   memcpy(sm + R_MISS, handles + G_MISS0 * 32, 32);
   memcpy(sm + R_MISS + 64, handles + G_MISS1 * 32, 32);
   memcpy(sm + R_HIT, handles + G_TRI * 32, 32);
   memcpy(sm + R_HIT + 64, handles + G_PROC * 32, 32);
   memcpy(sm + R_CALL, handles + G_CALL * 32, 32);
   const uint32_t K = 11;
   memcpy(sm + R_CALL + 32, &K, 4);
   const VkStridedDeviceAddressRegionKHR rg = { sbt_base + R_RGEN, 64, 64 }, ms = { sbt_base + R_MISS, 64, 128 },
                                         ht = { sbt_base + R_HIT, 64, 128 }, cl = { sbt_base + R_CALL, 64, 64 };

   /* the grid, the output (3 runs x N pixels x 3 uvec4), indirect sizes */
   const uint32_t W = 110, H = 24, N = W * H, RUNS = 3;
   const float X0 = -0.87f, Y0 = -1.79f, STEP = 0.5f;
   struct vkt_buf out = vkt_buffer(&t, RUNS * N * 48, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(out.map, 0xee, RUNS * N * 48);
   struct vkt_buf ind = vkt_buffer_bda(&t, 256, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   VkTraceRaysIndirectCommandKHR *ic1 = ind.map;
   *ic1 = (VkTraceRaysIndirectCommandKHR){ W, H, 1 };
   VkTraceRaysIndirectCommand2KHR *ic2 = (void *)((uint8_t *)ind.map + 64);
   *ic2 = (VkTraceRaysIndirectCommand2KHR){
      .raygenShaderRecordAddress = rg.deviceAddress, .raygenShaderRecordSize = rg.size,
      .missShaderBindingTableAddress = ms.deviceAddress, .missShaderBindingTableSize = ms.size,
      .missShaderBindingTableStride = ms.stride,
      .hitShaderBindingTableAddress = ht.deviceAddress, .hitShaderBindingTableSize = ht.size,
      .hitShaderBindingTableStride = ht.stride,
      .callableShaderBindingTableAddress = cl.deviceAddress, .callableShaderBindingTableSize = cl.size,
      .callableShaderBindingTableStride = cl.stride, .width = W, .height = H, .depth = 1 };

   VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 } };
   VkDescriptorPoolCreateInfo dpci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps };
   VkDescriptorPool dp; VKR(t.vkCreateDescriptorPool(t.dev, &dpci, NULL, &dp));
   VkDescriptorSetAllocateInfo dsai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dp,
                                        .descriptorSetCount = 1, .pSetLayouts = &dsl };
   VkDescriptorSet ds; VKR(t.vkAllocateDescriptorSets(t.dev, &dsai, &ds));
   VkWriteDescriptorSetAccelerationStructureKHR wa = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
                                                       .accelerationStructureCount = 1, .pAccelerationStructures = &tlas.h };
   VkDescriptorBufferInfo bi = { out.b, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet w[2] = {
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .pNext = &wa, .dstSet = ds, .dstBinding = 0, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR },
      { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .dstBinding = 1, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi } };
   t.vkUpdateDescriptorSets(t.dev, 2, w, 0, NULL);

   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pipe);
   t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pl, 0, 1, &ds, 0, NULL);
   CmdStackSize(cb, 1024);
   for (uint32_t run = 0; run < RUNS; run++) {
      struct { uint32_t base; float x0, y0, step; } pc = { run * N, X0, Y0, STEP };
      t.vkCmdPushConstants(cb, pl, rgen, 0, sizeof(pc), &pc);
      if (run == 0)
         CmdTrace(cb, &rg, &ms, &ht, &cl, W, H, 1);
      else if (run == 1)
         CmdTraceIndirect(cb, &rg, &ms, &ht, &cl, vkt_bda(&t, &ind));
      else
         CmdTraceIndirect2(cb, vkt_bda(&t, &ind) + 64);
   }
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      const uint32_t *o = out.map;
      for (uint32_t run = 0; run < RUNS; run++) {
         int bad = 0, tri = 0, box = 0, ignored = 0;
         uint32_t facing = 0;
         for (uint32_t i = 0; i < N; i++) {
            const uint32_t x = i % W, y = i / W;
            const float wx = X0 + (float)x * STEP, wy = Y0 + (float)y * STEP;
            /* CPU reference */
            uint32_t kind = 0, custom = 0, prim = 0, inst = 0, miss = (x + y) & 1 ? 0xbbbb : 0xaaaa;
            float tt = 0, a0 = 0, a1 = 0;
            for (int k = 0; k < NT && !kind; k++) {
               const float *q = v + k * 9, u = wx - q[0], vv = wy - q[1];
               if (u >= 0 && vv >= 0 && u + vv <= 1) {
                  kind = 1; tt = 10.0f - q[2]; custom = 100; prim = k; inst = 0; a0 = u; a1 = vv;
               }
            }
            const float ox = wx - 20.0f;
            for (int k = 0; k < NA && !kind; k++)
               if (ox >= 2.0f * k && ox <= 2.0f * k + 1 && wy >= -1 && wy <= 1) {
                  if (k % 3 == 1) { ignored++; break; }
                  kind = 2; tt = 9.5f; custom = 101; prim = k; inst = 1; a0 = (float)k; a1 = 7.0f;
               }
            const uint32_t *r = o + (run * N + i) * 12;
            float gt, g0, g1;
            memcpy(&gt, &r[1], 4); memcpy(&g0, &r[4], 4); memcpy(&g1, &r[5], 4);
            int ok;
            if (!kind) {
               ok = r[0] == 0 && r[7] == miss;
            } else {
               const int hk_ok = kind == 2 ? r[0] == 5 : (r[0] == 0xfe || r[0] == 0xff);
               if (kind == 1) { if (!facing) facing = r[0]; tri++; } else box++;
               ok = hk_ok && (kind != 1 || r[0] == facing) && fabsf(gt - tt) < 1e-4f && r[2] == custom &&
                    r[3] == prim && fabsf(g0 - a0) < 1e-4f && fabsf(g1 - a1) < 1e-4f && r[6] == inst && r[7] == 0x1234;
            }
            ok = ok && r[8] == i * 3 + K && r[9] == (W | H << 16) && r[10] == (x | y << 16) && r[11] == 1;
            if (!ok && bad++ < 8)
               printf("RTPIPE run %u pixel %u (%g %g): got %x t %g custom %u prim %u attr %g %g inst %u %x call %u size %x id %x %u;"
                      " want kind %u t %g custom %u prim %u attr %g %g inst %u miss %x call %u\n",
                      run, i, wx, wy, r[0], gt, r[2], r[3], g0, g1, r[6], r[7], r[8], r[9], r[10], r[11],
                      kind, tt, custom, prim, a0, a1, inst, miss, i * 3 + K);
         }
         printf("RTPIPE run %u (%s): %u pixels, %d triangle hits (hit kind %x), %d box hits, %d ignored, %d wrong\n", run,
                run == 0 ? "direct" : run == 1 ? "indirect" : "indirect2", N, tri, facing, box, ignored, bad);
         checks++;
         VKT_CHECK(bad == 0 && tri > 0 && box > 0 && ignored > 0, "run %u: %d of %u pixels wrong", run, bad, N);
      }
   }
   return vkt_done(&t, "rtpipe", checks);
}
