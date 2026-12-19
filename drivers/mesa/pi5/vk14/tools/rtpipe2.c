/* VK_KHR_ray_tracing_pipeline recursion, nested callables, pipeline
 * libraries and capture/replay (patch 0051). A BLAS of two triangles
 * (z 0 below x + y = 8, z 1 above it, x and y 0..8); rays down -z from a
 * grid. rtpipe2.rchit traces a second ray 2 to the right up to level 3
 * (misses at any level: rtpipe2.rmiss) and combines its payload with its
 * own hit (built-ins read before and after the trace); raygen then calls
 * callable 0, which calls callable 1. Pipelines:
 *   P3  maxPipelineRayRecursionDepth 3
 *   P2  depth 2: the level-2 chit's trace is past the depth and does nothing
 *   PL  raygen linked with a library of miss, hit and both callables
 *   PR  replayed from the capture handles of PC (P3 with capture/replay)
 * and, for the code size and compile time, raygen/miss/chit at depth 1
 * (inline kernel) and 2, 3, 8, 31 (scheduler). Every pipeline is created
 * (the whole kernel through the V3D compiler) and every trace recorded;
 * under VKT_GPU=1 the CPU checks every pixel of P3, P2, PL and PR.
 *   rtpipe2 ICD SPV_DIR    (VKT_GPU=1 submits and checks; sets V3DV_RT=1)
 */
#include "vkt.h"

/* the summary lines on stderr too (the shim shows it with SHOWERR=1) */
#define SAY(...) do { printf(__VA_ARGS__); fprintf(stderr, __VA_ARGS__); } while (0)

static PFN_vkCreateAccelerationStructureKHR CreateAS;
static PFN_vkGetAccelerationStructureBuildSizesKHR BuildSizes;
static PFN_vkCmdBuildAccelerationStructuresKHR CmdBuild;
static PFN_vkGetAccelerationStructureDeviceAddressKHR ASAddr;
static PFN_vkCreateRayTracingPipelinesKHR CreateRTP;
static PFN_vkGetRayTracingShaderGroupHandlesKHR GroupHandles;
static PFN_vkGetRayTracingCaptureReplayShaderGroupHandlesKHR CaptureHandles;
static PFN_vkGetRayTracingShaderGroupStackSizeKHR GroupStack;
static PFN_vkCmdTraceRaysKHR CmdTrace;
static PFN_vkGetPipelineExecutablePropertiesKHR ExeProps;
static PFN_vkGetPipelineExecutableStatisticsKHR ExeStats;

struct as { VkAccelerationStructureKHR h; struct vkt_buf buf; uint64_t addr; };

static struct as build(struct vkt *t, VkAccelerationStructureTypeKHR type, const VkAccelerationStructureGeometryKHR *g,
                       uint32_t count)
{
   VkAccelerationStructureBuildGeometryInfoKHR bi = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
      .type = type, .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, .geometryCount = 1, .pGeometries = g };
   VkAccelerationStructureBuildSizesInfoKHR sz = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
   BuildSizes(t->dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi, &count, &sz);
   struct as a;
   a.buf = vkt_buffer_bda(t, sz.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
   VkAccelerationStructureCreateInfoKHR ci = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
      .buffer = a.buf.b, .size = sz.accelerationStructureSize, .type = type };
   VKR(CreateAS(t->dev, &ci, NULL, &a.h));
   VkAccelerationStructureDeviceAddressInfoKHR ai = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
      .accelerationStructure = a.h };
   a.addr = ASAddr(t->dev, &ai);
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

static VkRayTracingShaderGroupCreateInfoKHR group(VkRayTracingShaderGroupTypeKHR type, uint32_t general, uint32_t chit)
{
   return (VkRayTracingShaderGroupCreateInfoKHR){ .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
      .type = type, .generalShader = general, .closestHitShader = chit, .anyHitShader = VK_SHADER_UNUSED_KHR,
      .intersectionShader = VK_SHADER_UNUSED_KHR };
}

/* CPU reference of one ray at level (rtpipe2.rchit, rtpipe2.rmiss) */
#define CUSTOM 7u
static uint32_t ref_trace(float px, float py, uint32_t level, uint32_t depth)
{
   if (!(px > 0 && py > 0 && px < 8 && py < 8))
      return 50000u + level;
   const uint32_t prim = px + py < 8 ? 0 : 1, t = prim ? 9 : 10;
   const uint32_t here = level * 1000u + prim * 100u + t;
   if (level >= 3)
      return here;
   const uint32_t q = level + 1 <= depth ? ref_trace(px + 2.0f, py, level + 1, depth) : 77777u;
   return q * 3u + here + prim * 7u + t + CUSTOM;
}

static int create(struct vkt *t, const char *name, const VkRayTracingPipelineCreateInfoKHR *ci, VkPipeline *p)
{
   VkPipelineCreationFeedback fb = { 0 };
   VkPipelineCreationFeedbackCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO,
      .pNext = ci->pNext, .pPipelineCreationFeedback = &fb };
   VkRayTracingPipelineCreateInfoKHR c = *ci;
   c.pNext = &fci;
   *p = VK_NULL_HANDLE;
   VkResult r = CreateRTP(t->dev, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &c, NULL, p);
   SAY("RTPIPE2 create %s: rc %d, %.1f ms", name, r, fb.duration / 1e6);
   /* the kernel's QPU code (library pipelines have none) */
   VkPipelineInfoKHR pi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR, .pipeline = *p };
   uint32_t ne = 0;
   if (r == VK_SUCCESS && ExeProps && !(ci->flags & VK_PIPELINE_CREATE_LIBRARY_BIT_KHR) &&
       ExeProps(t->dev, &pi, &ne, NULL) == VK_SUCCESS && ne) {
      VkPipelineExecutableInfoKHR ei = { .sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR, .pipeline = *p };
      VkPipelineExecutableStatisticKHR st[32];
      uint32_t ns = 32;
      for (uint32_t i = 0; i < ns; i++)
         st[i] = (VkPipelineExecutableStatisticKHR){ .sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR };
      if (ExeStats(t->dev, &ei, &ns, st) >= 0) {
         for (uint32_t i = 0; i < ns; i++)
            if (st[i].format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR &&
                (strstr(st[i].name, "nstr") || strstr(st[i].name, "pill") || strstr(st[i].name, "ill") ||
                 strstr(st[i].name, "hread")))
               SAY(", %s %llu", st[i].name, (unsigned long long)st[i].value.u64);
      }
   }
   SAY("\n");
   VKT_CHECK(r == VK_SUCCESS && *p, "create %s rc %d", name, r);
   return r == VK_SUCCESS;
}

int main(int argc, char **argv)
{
   setenv("V3DV_RT", "1", 1);
   struct vkt t;
   VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pef = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR };
   VkPhysicalDeviceRayTracingPipelineFeaturesKHR rtf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR, .pNext = &pef };
   VkPhysicalDeviceAccelerationStructureFeaturesKHR asf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rtf };
   const char *ext[] = { "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations",
                         "VK_KHR_ray_tracing_pipeline", "VK_KHR_pipeline_library",
                         "VK_KHR_pipeline_executable_properties" };
   vkt_init(&t, argc, argv, &asf, ext, 5);
   int checks = 0;
#define GET(v, n) v = (void *)t.gipa(t.inst, n); VKT_CHECK(v, "no %s", n); if (!v) return vkt_done(&t, "rtpipe2", 1)
   GET(CreateAS, "vkCreateAccelerationStructureKHR");
   GET(BuildSizes, "vkGetAccelerationStructureBuildSizesKHR");
   GET(CmdBuild, "vkCmdBuildAccelerationStructuresKHR");
   GET(ASAddr, "vkGetAccelerationStructureDeviceAddressKHR");
   GET(CreateRTP, "vkCreateRayTracingPipelinesKHR");
   GET(GroupHandles, "vkGetRayTracingShaderGroupHandlesKHR");
   GET(CaptureHandles, "vkGetRayTracingCaptureReplayShaderGroupHandlesKHR");
   GET(GroupStack, "vkGetRayTracingShaderGroupStackSizeKHR");
   GET(CmdTrace, "vkCmdTraceRaysKHR");
   GET(ExeProps, "vkGetPipelineExecutablePropertiesKHR");
   GET(ExeStats, "vkGetPipelineExecutableStatisticsKHR");

   VkPhysicalDeviceRayTracingPipelinePropertiesKHR rtp = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &rtp };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   SAY("RTPIPE2 recursion %u capture/replay %u mixed %u replay handle size %u\n", rtp.maxRayRecursionDepth,
          rtf.rayTracingPipelineShaderGroupHandleCaptureReplay, rtf.rayTracingPipelineShaderGroupHandleCaptureReplayMixed,
          rtp.shaderGroupHandleCaptureReplaySize);
   checks++;
   VKT_CHECK(rtp.maxRayRecursionDepth >= 8 && rtf.rayTracingPipelineShaderGroupHandleCaptureReplay &&
             rtp.shaderGroupHandleCaptureReplaySize == 32, "recursion / capture-replay properties");

   /* BLAS: two triangles, z 0 below x + y = 8 and z 1 above it */
   const VkBufferUsageFlags in_use = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
   struct vkt_buf vb = vkt_buffer_bda(&t, 2 * 36, in_use);
   const float tri[18] = { 0, 0, 0, 8, 0, 0, 0, 8, 0, 8, 0, 1, 8, 8, 1, 0, 8, 1 };
   memcpy(vb.map, tri, sizeof(tri));
   VkAccelerationStructureGeometryKHR tg = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR, .flags = VK_GEOMETRY_OPAQUE_BIT_KHR };
   tg.geometry.triangles = (VkAccelerationStructureGeometryTrianglesDataKHR){
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
      .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT, .vertexStride = 12, .maxVertex = 5,
      .indexType = VK_INDEX_TYPE_NONE_KHR };
   tg.geometry.triangles.vertexData.deviceAddress = vkt_bda(&t, &vb);
   struct as blas = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, &tg, 2);

   struct vkt_buf instb = vkt_buffer_bda(&t, sizeof(VkAccelerationStructureInstanceKHR), in_use);
   VkAccelerationStructureInstanceKHR *ins = instb.map;
   VkTransformMatrixKHR m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } } };
   ins[0] = (VkAccelerationStructureInstanceKHR){ .transform = m, .instanceCustomIndex = CUSTOM, .mask = 0xff,
      .accelerationStructureReference = blas.addr };
   VkAccelerationStructureGeometryKHR ig = { .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR };
   ig.geometry.instances = (VkAccelerationStructureGeometryInstancesDataKHR){
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR };
   ig.geometry.instances.data.deviceAddress = vkt_bda(&t, &instb);
   struct as tlas = build(&t, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, &ig, 1);
   checks++;

   /* layout: the TLAS for raygen and chit, the output, push constants */
   const VkShaderStageFlags rgen = VK_SHADER_STAGE_RAYGEN_BIT_KHR;
   VkDescriptorSetLayoutBinding lb[2] = {
      { .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, .descriptorCount = 1,
        .stageFlags = rgen | VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR },
      { .binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = rgen } };
   VkDescriptorSetLayoutCreateInfo lci = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = lb };
   VkDescriptorSetLayout dsl; VKR(t.vkCreateDescriptorSetLayout(t.dev, &lci, NULL, &dsl));
   VkPushConstantRange pcr = { .stageFlags = rgen, .size = 16 };
   VkPipelineLayoutCreateInfo plci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl,
                                       .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr };
   VkPipelineLayout pl; VKR(t.vkCreatePipelineLayout(t.dev, &plci, NULL, &pl));

   /* stages and groups (group order: raygen, miss, hit, callable 0, 1) */
   enum { S_RGEN, S_MISS, S_CHIT, S_CALLA, S_CALLB, NS };
   VkPipelineShaderStageCreateInfo st[NS] = {
      stage(&t, VK_SHADER_STAGE_RAYGEN_BIT_KHR, "rtpipe2.rgen"),
      stage(&t, VK_SHADER_STAGE_MISS_BIT_KHR, "rtpipe2.rmiss"),
      stage(&t, VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, "rtpipe2.rchit"),
      stage(&t, VK_SHADER_STAGE_CALLABLE_BIT_KHR, "rtpipe2a.rcall"),
      stage(&t, VK_SHADER_STAGE_CALLABLE_BIT_KHR, "rtpipe2b.rcall") };
   const uint32_t U = VK_SHADER_UNUSED_KHR;
   const VkRayTracingShaderGroupTypeKHR GEN = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR;
   enum { G_RGEN, G_MISS, G_HIT, G_CALLA, G_CALLB, NG };
   VkRayTracingShaderGroupCreateInfoKHR gr[NG] = {
      group(GEN, S_RGEN, U), group(GEN, S_MISS, U),
      group(VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR, U, S_CHIT),
      group(GEN, S_CALLA, U), group(GEN, S_CALLB, U) };
   const VkPipelineCreateFlags stats = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR;
   VkRayTracingPipelineCreateInfoKHR rci = { .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
      .flags = stats, .stageCount = NS, .pStages = st, .groupCount = NG, .pGroups = gr,
      .maxPipelineRayRecursionDepth = 3, .layout = pl };

   enum { P3, P2, PL, PR, NP };
   VkPipeline pipe[NP] = { 0 };
   int ok = 1;
   ok &= create(&t, "P3 (depth 3)", &rci, &pipe[P3]);
   VkRayTracingPipelineCreateInfoKHR c2 = rci;
   c2.maxPipelineRayRecursionDepth = 2;
   ok &= create(&t, "P2 (depth 2)", &c2, &pipe[P2]);
   checks += 2;

   /* library of miss, hit and the callables; raygen linked with it */
   VkRayTracingPipelineInterfaceCreateInfoKHR iface = { .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_INTERFACE_CREATE_INFO_KHR,
      .maxPipelineRayPayloadSize = 8, .maxPipelineRayHitAttributeSize = 8 };
   VkPipelineShaderStageCreateInfo lst[4] = { st[S_MISS], st[S_CHIT], st[S_CALLA], st[S_CALLB] };
   VkRayTracingShaderGroupCreateInfoKHR lgr[4] = {
      group(GEN, 0, U), group(VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR, U, 1),
      group(GEN, 2, U), group(GEN, 3, U) };
   VkRayTracingPipelineCreateInfoKHR lci2 = { .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
      .flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR, .stageCount = 4, .pStages = lst, .groupCount = 4, .pGroups = lgr,
      .maxPipelineRayRecursionDepth = 3, .pLibraryInterface = &iface, .layout = pl };
   VkPipeline lib = VK_NULL_HANDLE;
   ok &= create(&t, "library", &lci2, &lib);
   VkPipelineLibraryCreateInfoKHR link = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR,
      .libraryCount = 1, .pLibraries = &lib };
   VkRayTracingPipelineCreateInfoKHR lk = { .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
      .flags = stats, .stageCount = 1, .pStages = st, .groupCount = 1, .pGroups = gr,
      .maxPipelineRayRecursionDepth = 3, .pLibraryInfo = &link, .pLibraryInterface = &iface, .layout = pl };
   ok &= create(&t, "PL (linked)", &lk, &pipe[PL]);
   checks += 2;

   /* capture/replay: PC with capture handles, PR created with them */
   VkRayTracingPipelineCreateInfoKHR cc = rci;
   cc.flags |= VK_PIPELINE_CREATE_RAY_TRACING_SHADER_GROUP_HANDLE_CAPTURE_REPLAY_BIT_KHR;
   VkPipeline pc_pipe = VK_NULL_HANDLE;
   ok &= create(&t, "PC (capture)", &cc, &pc_pipe);
   uint8_t cap[NG * 32] = { 0 }, hpc[NG * 32] = { 0 }, hpr[NG * 32] = { 0 };
   if (pc_pipe) {
      VKR(CaptureHandles(t.dev, pc_pipe, 0, NG, sizeof(cap), cap));
      VKR(GroupHandles(t.dev, pc_pipe, 0, NG, sizeof(hpc), hpc));
   }
   VkRayTracingShaderGroupCreateInfoKHR rgr[NG];
   for (int i = 0; i < NG; i++) {
      rgr[i] = gr[i];
      rgr[i].pShaderGroupCaptureReplayHandle = cap + i * 32;
   }
   VkRayTracingPipelineCreateInfoKHR rc = cc;
   rc.pGroups = rgr;
   ok &= create(&t, "PR (replay)", &rc, &pipe[PR]);
   if (pipe[PR])
      VKR(GroupHandles(t.dev, pipe[PR], 0, NG, sizeof(hpr), hpr));
   SAY("RTPIPE2 capture/replay handles:");
   for (int i = 0; i < NG; i++) {
      uint32_t a, b2, c;
      memcpy(&a, cap + i * 32, 4); memcpy(&b2, hpc + i * 32, 4); memcpy(&c, hpr + i * 32, 4);
      SAY(" %u/%u/%u", a, b2, c);
   }
   SAY("\n");
   checks += 2;
   VKT_CHECK(pipe[PR] && !memcmp(hpr, hpc, sizeof(hpc)) && !memcmp(cap, hpc, sizeof(hpc)),
             "replayed handles differ from the captured ones");
   /* handles only need to be distinct within a pipeline (a binding table uses the bound
    * pipeline's handles), so a pipeline that is not a library gets the same handles for the same
    * create info, before or after a replay: its kernel, which compares them, stays cacheable
    */
   VkPipeline after = VK_NULL_HANDLE, again = VK_NULL_HANDLE;
   uint8_t haf[NG * 32] = { 0 }, hag[NG * 32] = { 0 };
   ok &= create(&t, "after replay", &c2, &after);
   ok &= create(&t, "after replay, again", &c2, &again);
   if (after)
      VKR(GroupHandles(t.dev, after, 0, NG, sizeof(haf), haf));
   if (again)
      VKR(GroupHandles(t.dev, again, 0, NG, sizeof(hag), hag));
   checks++;
   VKT_CHECK(after && again && !memcmp(haf, hag, sizeof(haf)), "the same create info gave different handles");
   if (again)
      t.vkDestroyPipeline(t.dev, again, NULL);

   /* handles: distinct within each pipeline; stack sizes */
   uint8_t handles[NP][NG * 32];
   for (int p = 0; p < NP; p++) {
      memset(handles[p], 0, sizeof(handles[p]));
      if (!pipe[p])
         continue;
      VKR(GroupHandles(t.dev, pipe[p], 0, NG, sizeof(handles[p]), handles[p]));
      int distinct = 1;
      for (int i = 0; i < NG; i++)
         for (int j = 0; j < i; j++)
            if (!memcmp(handles[p] + i * 32, handles[p] + j * 32, 32)) distinct = 0;
      checks++;
      VKT_CHECK(distinct, "pipeline %d: group handles not distinct", p);
   }
   if (pipe[P3])
      SAY("RTPIPE2 stack (P3): raygen %llu miss %llu chit %llu callable0 %llu callable1 %llu\n",
             (unsigned long long)GroupStack(t.dev, pipe[P3], G_RGEN, VK_SHADER_GROUP_SHADER_GENERAL_KHR),
             (unsigned long long)GroupStack(t.dev, pipe[P3], G_MISS, VK_SHADER_GROUP_SHADER_GENERAL_KHR),
             (unsigned long long)GroupStack(t.dev, pipe[P3], G_HIT, VK_SHADER_GROUP_SHADER_CLOSEST_HIT_KHR),
             (unsigned long long)GroupStack(t.dev, pipe[P3], G_CALLA, VK_SHADER_GROUP_SHADER_GENERAL_KHR),
             (unsigned long long)GroupStack(t.dev, pipe[P3], G_CALLB, VK_SHADER_GROUP_SHADER_GENERAL_KHR));

   /* code size and compile time against the depth: raygen, miss, chit */
   {
      VkRayTracingPipelineCreateInfoKHR m = rci;
      m.stageCount = 3;
      m.groupCount = 3;
      const uint32_t depths[] = { 1, 2, 3, 8, 31 };
      for (unsigned i = 0; i < sizeof(depths) / sizeof(depths[0]); i++) {
         char name[64];
         snprintf(name, sizeof(name), "measure depth %u (%s)", depths[i], depths[i] == 1 ? "inline" : "scheduler");
         m.maxPipelineRayRecursionDepth = depths[i];
         VkPipeline p;
         ok &= create(&t, name, &m, &p);
         if (p)
            t.vkDestroyPipeline(t.dev, p, NULL);
         checks++;
      }
   }

   /* SBTs (one per traced pipeline): raygen 0, miss 64, hit 128,
    * callables 192 (k 11) and 256 (k 5)
    */
   enum { R_RGEN = 0, R_MISS = 64, R_HIT = 128, R_CALL = 192, SBT_SIZE = 320 };
   const uint32_t KA = 11, KB = 5;
   struct vkt_buf sbt = vkt_buffer_bda(&t, NP * SBT_SIZE + 64, VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR);
   const uint64_t sbt_base = (vkt_bda(&t, &sbt) + 63) & ~63ull;
   uint8_t *sm = (uint8_t *)sbt.map + (sbt_base - vkt_bda(&t, &sbt));
   memset(sm, 0, NP * SBT_SIZE);
   for (int p = 0; p < NP; p++) {
      /* PR runs with the binding table of PC's handles */
      const uint8_t *h = p == PR ? hpc : handles[p];
      uint8_t *s = sm + p * SBT_SIZE;
      memcpy(s + R_RGEN, h + G_RGEN * 32, 32);
      memcpy(s + R_MISS, h + G_MISS * 32, 32);
      memcpy(s + R_HIT, h + G_HIT * 32, 32);
      memcpy(s + R_CALL, h + G_CALLA * 32, 32);
      memcpy(s + R_CALL + 32, &KA, 4);
      memcpy(s + R_CALL + 64, h + G_CALLB * 32, 32);
      memcpy(s + R_CALL + 96, &KB, 4);
   }

   const uint32_t W = 24, H = 20, N = W * H;
   const float X0 = -1.75f, Y0 = -0.875f, STEP = 0.5f;
   struct vkt_buf out = vkt_buffer(&t, NP * N * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   memset(out.map, 0xee, NP * N * 16);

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
   for (int p = 0; p < NP; p++) {
      if (!pipe[p])
         continue;
      const uint64_t s = sbt_base + p * SBT_SIZE;
      const VkStridedDeviceAddressRegionKHR rg = { s + R_RGEN, 64, 64 }, ms = { s + R_MISS, 64, 64 },
                                            ht = { s + R_HIT, 64, 64 }, cl = { s + R_CALL, 64, 128 };
      t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pipe[p]);
      t.vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pl, 0, 1, &ds, 0, NULL);
      struct { uint32_t base; float x0, y0, step; } pc = { p * N, X0, Y0, STEP };
      t.vkCmdPushConstants(cb, pl, rgen, 0, sizeof(pc), &pc);
      CmdTrace(cb, &rg, &ms, &ht, &cl, W, H, 1);
   }
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      static const char *names[NP] = { "P3 depth 3", "P2 depth 2", "PL linked", "PR replayed" };
      const uint32_t *o = out.map;
      for (int p = 0; p < NP; p++) {
         int bad = 0, levels[4] = { 0 };
         for (uint32_t i = 0; i < N; i++) {
            const uint32_t x = i % W, y = i / W;
            const float px = X0 + (float)x * STEP, py = Y0 + (float)y * STEP;
            const uint32_t want = ref_trace(px, py, 1, p == P2 ? 2 : 3);
            const uint32_t call = ((i + 1) * 3u + KB) * 5u + KA;
            /* the deepest level that hit */
            int lv = 0;
            for (int l = 0; l < 3 && px + 2.0f * l > 0 && px + 2.0f * l < 8 && py > 0 && py < 8; l++)
               lv = l + 1;
            levels[lv]++;
            const uint32_t *r = o + (p * N + i) * 4;
            if (!(r[0] == want && r[1] == call && r[2] == i && r[3] == 0x5a5au) && bad++ < 8)
               SAY("RTPIPE2 %s pixel %u (%g %g): got %u call %u id %u %x; want %u call %u\n", names[p], i, px, py,
                      r[0], r[1], r[2], r[3], want, call);
         }
         SAY("RTPIPE2 %s: %u pixels (deepest hit level 0/1/2/3: %d/%d/%d/%d), %d wrong\n", names[p], N, levels[0],
                levels[1], levels[2], levels[3], bad);
         checks++;
         VKT_CHECK(bad == 0 && levels[3] > 0 && levels[2] > 0, "%s: %d of %u pixels wrong", names[p], bad, N);
      }
   }
   (void)ok;
   return vkt_done(&t, "rtpipe2", checks);
}
