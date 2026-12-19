/* VK_EXT_shader_long_vector check: vectors of 1, 5, 8, 16, 64 (OpTypeVectorIdEXT),
 * 1024 components and a specialization-constant size; arithmetic, conversion,
 * construct/extract/insert (constant and dynamic index), shuffle, OpSelect,
 * phi, function parameters, OpBitcast across widths, OpDot/Length/Distance/
 * Reflect, Any/All, integer dot, a subgroup reduction and AllEqual, a
 * specialization constant op, and long vectors in storage buffer, uniform
 * buffer, push constant, workgroup and function memory.
 *   longvec ICD SPV_DIR     (VKT_GPU=1 dispatches and checks)
 */
#include "vkt.h"
#include <math.h>

/* Byte offsets of the storage buffer members (tools/shaders/longvec.spvasm). */
enum { O_A = 0, O_B = 32, O_IA = 64, O_IB = 128, O_OUTF = 192, O_OUTI = 384,
       O_SF = 640, O_SI = 672, O_V5 = 704, O_V1 = 724, O_C2 = 736, O_C = 768,
       O_IN64 = 800, O_OUT64 = 1056, O_END = 1312 };

static int near(float a, float b)
{
   return fabsf(a - b) <= 1e-4f * fmaxf(1.0f, fabsf(b));
}

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceShaderLongVectorFeaturesEXT lvf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_LONG_VECTOR_FEATURES_EXT,
      .longVector = VK_TRUE };
   VkPhysicalDeviceShaderReplicatedCompositesFeaturesEXT rcf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_REPLICATED_COMPOSITES_FEATURES_EXT,
      .pNext = &lvf, .shaderReplicatedComposites = VK_TRUE };
   const char *ext[] = { "VK_EXT_shader_long_vector", "VK_EXT_shader_replicated_composites" };
   vkt_init(&t, argc, argv, &rcf, ext, 2);
   int checks = 0;

   /* keep a messenger for the device's lifetime: SPIR-V and compile errors */
   PFN_vkCreateDebugUtilsMessengerEXT cdm =
      (PFN_vkCreateDebugUtilsMessengerEXT)t.gipa(t.inst, "vkCreateDebugUtilsMessengerEXT");
   VkDebugUtilsMessengerCreateInfoEXT dmi = { .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
      .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
      .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,
      .pfnUserCallback = vkt_debug_cb };
   VkDebugUtilsMessengerEXT messenger;
   if (cdm)
      cdm(t.inst, &dmi, NULL, &messenger);

   /* the feature and the limit as reported */
   VkPhysicalDeviceShaderLongVectorFeaturesEXT qf = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_LONG_VECTOR_FEATURES_EXT };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &qf };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   VkPhysicalDeviceShaderLongVectorPropertiesEXT qp = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_LONG_VECTOR_PROPERTIES_EXT };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &qp };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   checks += 2;
   VKT_CHECK(qf.longVector == VK_TRUE, "longVector feature: %u", qf.longVector);
   VKT_CHECK(qp.maxVectorComponents >= 1024, "maxVectorComponents: %u", qp.maxVectorComponents);

   struct vkt_buf sb = vkt_buffer(&t, 2048, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   struct vkt_buf ub = vkt_buffer(&t, 256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
   unsigned char *m = sb.map;
   memset(m, 0, 2048);
   float *A = (float *)(m + O_A), *B = (float *)(m + O_B), *U = ub.map;
   int32_t *IA = (int32_t *)(m + O_IA), *IB = (int32_t *)(m + O_IB);
   uint32_t *IN64 = (uint32_t *)(m + O_IN64);
   struct { float P[8]; int32_t PI[16]; } push;
   for (int i = 0; i < 8; i++) {
      A[i] = i + 1;
      B[i] = 0.5f * i - 1;
      U[i] = 10.0f * i;
      push.P[i] = i - 4;
   }
   for (int i = 0; i < 16; i++) {
      IA[i] = i == 0 ? 2 : i == 1 ? 6 : 3 * i - 7;
      IB[i] = 20 - 2 * i;
      push.PI[i] = i * i;
   }
   for (int i = 0; i < 64; i++)
      IN64[i] = 7 * i + 1;

   struct vkt_buf bufs[2] = { sb, ub };
   const VkDescriptorType types[2] = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER };
   struct vkt_compute c = vkt_compute_types(&t, "longvec.comp", bufs, 2, types);
   checks++;
   vkt_dispatch(&t, &c, 1, &push, sizeof(push));

   if (t.gpu) {
      float (*OUTF)[8] = (float (*)[8])(m + O_OUTF);
      int32_t (*OUTI)[16] = (int32_t (*)[16])(m + O_OUTI);
      float *SF = (float *)(m + O_SF), *V5 = (float *)(m + O_V5), *V1 = (float *)(m + O_V1);
      int32_t *SI = (int32_t *)(m + O_SI), *C = (int32_t *)(m + O_C);
      uint32_t *C2 = (uint32_t *)(m + O_C2), *OUT64 = (uint32_t *)(m + O_OUT64);

      float dot_ab = 0, len2 = 0, dist2 = 0;
      int32_t idot = 0;
      for (int i = 0; i < 8; i++) {
         dot_ab += A[i] * B[i];
         len2 += A[i] * A[i];
         dist2 += (A[i] - B[i]) * (A[i] - B[i]);
      }
      for (int i = 0; i < 16; i++)
         idot += IA[i] * IB[i];

      const float shuf[8] = { B[7], A[0], B[6], A[1], B[5], A[2], B[4], A[3] };
      for (int i = 0; i < 8; i++) {
         float ins = i == 5 ? 42.0f : i == 2 ? 7.0f : A[i];
         float mx = fmaxf(B[i], push.P[i]) + U[i];
         uint32_t ab; memcpy(&ab, &A[i], 4);
         uint32_t c2 = (((ab & 0xffff) * 2) & 0xffff) | ((((ab >> 16) * 2) & 0xffff) << 16);
         int32_t cv = (int32_t)(3.0f * B[i]) + 2 * (i + 1);
         checks += 8;
         VKT_CHECK(OUTF[0][i] == A[i] + 2 * B[i], "call a + 2b [%d]: %g", i, OUTF[0][i]);
         VKT_CHECK(OUTF[1][i] == mx, "max + ubo + push [%d]: %g want %g", i, OUTF[1][i], mx);
         VKT_CHECK(OUTF[2][i] == shuf[i], "shuffle [%d]: %g want %g", i, OUTF[2][i], shuf[i]);
         VKT_CHECK(OUTF[3][i] == ins, "insert [%d]: %g want %g", i, OUTF[3][i], ins);
         VKT_CHECK(OUTF[4][i] == A[i] * A[i], "spec-size vector [%d]: %g", i, OUTF[4][i]);
         VKT_CHECK(near(OUTF[5][i], A[i] - 2 * dot_ab * B[i]), "reflect/phi [%d]: %g want %g", i,
                   OUTF[5][i], A[i] - 2 * dot_ab * B[i]);
         VKT_CHECK(C2[i] == c2, "bitcast 16-bit halves [%d]: %08x want %08x", i, C2[i], c2);
         VKT_CHECK(C[i] == cv, "convert + spec op [%d]: %d want %d", i, C[i], cv);
      }
      for (int i = 0; i < 16; i++) {
         int32_t fn = i == 3 ? 99 : i == 2 ? 77 : IB[i];
         int32_t shv = (i == 2 ? 1000 : (IA[i] ^ IB[i])) + push.PI[i];
         checks += 4;
         VKT_CHECK(OUTI[0][i] == IA[i] * IB[i] + IA[i], "imul iadd [%d]: %d", i, OUTI[0][i]);
         VKT_CHECK(OUTI[1][i] == (IA[i] < IB[i] ? IA[i] : IB[i]), "select [%d]: %d", i, OUTI[1][i]);
         VKT_CHECK(OUTI[2][i] == fn, "function array [%d]: %d want %d", i, OUTI[2][i], fn);
         VKT_CHECK(OUTI[3][i] == shv, "shared [%d]: %d want %d", i, OUTI[3][i], shv);
      }
      checks += 12;
      VKT_CHECK(near(SF[0], dot_ab), "dot: %g want %g", SF[0], dot_ab);
      VKT_CHECK(SF[1] == A[6], "extract dynamic: %g", SF[1]);
      VKT_CHECK(near(SF[2], sqrtf(len2)), "length: %g want %g", SF[2], sqrtf(len2));
      VKT_CHECK(SF[3] == 0.0f, "any: %g", SF[3]);
      VKT_CHECK(SF[4] == 1.0f, "all: %g", SF[4]);
      VKT_CHECK(SF[5] == A[7], "extract: %g", SF[5]);
      VKT_CHECK(SF[6] == 2304.0f, "dot of 1024 x 1.5: %g", SF[6]);
      VKT_CHECK(near(SF[7], sqrtf(dist2)), "distance: %g want %g", SF[7], sqrtf(dist2));
      VKT_CHECK(SI[0] == idot, "sdot: %d want %d", SI[0], idot);
      VKT_CHECK(SI[1] == idot + 5, "sdot acc: %d want %d", SI[1], idot + 5);
      VKT_CHECK(SI[2] == IA[4], "subgroup reduce: %d want %d", SI[2], IA[4]);
      VKT_CHECK(SI[3] == 1, "subgroup all equal: %d", SI[3]);
      const float v5[5] = { 1, 4, 9, 1, 0.25f };
      for (int i = 0; i < 5; i++) {
         checks++;
         VKT_CHECK(V5[i] == v5[i], "vec5 [%d]: %g want %g", i, V5[i], v5[i]);
      }
      checks++;
      VKT_CHECK(V1[0] == 2 * A[3], "vec1: %g", V1[0]);
      for (int i = 0; i < 64; i++) {
         uint32_t want = i == 63 ? 7 : 2 * IN64[i];
         checks++;
         VKT_CHECK(OUT64[i] == want, "vec64 [%d]: %u want %u", i, OUT64[i], want);
      }
   }
   return vkt_done(&t, "longvec", checks);
}
