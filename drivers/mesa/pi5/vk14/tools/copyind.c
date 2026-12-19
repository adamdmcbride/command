/* VK_KHR_copy_memory_indirect check: vkCmdCopyMemoryIndirectKHR with three
 * commands read from a buffer (stride 32): 4 bytes, 0 bytes, 70000 bytes
 * (more than one pass of the copy grid), then a barrier and a check of the
 * destination (VKT_GPU=1).   copyind ICD SPV_DIR
 */
#include "vkt.h"

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceCopyMemoryIndirectFeaturesKHR cf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COPY_MEMORY_INDIRECT_FEATURES_KHR,
                                                        .indirectMemoryCopy = VK_TRUE };
   const char *ext[] = { "VK_KHR_copy_memory_indirect" };
   vkt_init(&t, argc, argv, &cf, ext, 1);
   int checks = 0;

   VkPhysicalDeviceCopyMemoryIndirectFeaturesKHR qf = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COPY_MEMORY_INDIRECT_FEATURES_KHR };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &qf };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   checks++; VKT_CHECK(qf.indirectMemoryCopy, "indirectMemoryCopy %d", qf.indirectMemoryCopy);

   const uint32_t N = 70000 / 4;
   struct vkt_buf src = vkt_buffer_bda(&t, 80000, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   struct vkt_buf dst = vkt_buffer_bda(&t, 80000, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   struct vkt_buf cmd = vkt_buffer_bda(&t, 256, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
   uint32_t *s = src.map, *d = dst.map;
   for (uint32_t i = 0; i < 20000; i++) { s[i] = 0x10000000u + i * 7; d[i] = 0xeeeeeeee; }
   const uint64_t sa = vkt_bda(&t, &src), da = vkt_bda(&t, &dst);
   uint64_t *c = cmd.map;
   /* stride 32: {src, dst, size} */
   c[0] = sa + 8;  c[1] = da + 4;      c[2] = 4;
   c[4] = sa;      c[5] = da;          c[6] = 0;
   c[8] = sa + 400; c[9] = da + 4000;  c[10] = 70000;
   VkCopyMemoryIndirectInfoKHR info = { .sType = VK_STRUCTURE_TYPE_COPY_MEMORY_INDIRECT_INFO_KHR, .copyCount = 3,
      .copyAddressRange = { .address = vkt_bda(&t, &cmd), .size = 96, .stride = 32 } };

   VkCommandBuffer cb = vkt_begin(&t);
   t.vkCmdCopyMemoryIndirectKHR(cb, &info);
   VkMemoryBarrier2 mb = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_COPY_INDIRECT_BIT_KHR, .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT };
   VkDependencyInfo di = { .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb };
   t.vkCmdPipelineBarrier2(cb, &di);
   vkt_submit(&t, cb);
   checks++;

   if (t.gpu) {
      int bad = 0;
      for (uint32_t i = 0; i < 20000; i++) {
         uint32_t e = 0xeeeeeeee;
         if (i == 1) e = s[2];
         if (i >= 1000 && i < 1000 + N) e = s[100 + (i - 1000)];
         if (d[i] != e) { if (bad < 5) printf("dst[%u] = %#x expected %#x\n", i, d[i], e); bad++; }
      }
      checks++; VKT_CHECK(bad == 0, "%d wrong words", bad);
   }
   return vkt_done(&t, "copyind", checks);
}
