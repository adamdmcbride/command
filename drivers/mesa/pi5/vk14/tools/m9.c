/* VK_KHR_maintenance9 check:
 *  - maintenance9 feature, defaultVertexAttributeValue = (0,0,0,1)
 *  - a vertex shader reading float and uint inputs with no vertex
 *    attributes gets (0,0,0,1) (pixels, VKT_GPU=1)
 *  - queue family ownership transfer property
 *  - VK_QUERY_POOL_CREATE_RESET_BIT_KHR: a new pool reads unavailable (0)
 *  - a device with no queues
 *   m9 ICD SPV_DIR
 */
#include "vkt.h"
#define W 32

int main(int argc, char **argv)
{
   struct vkt t;
   VkPhysicalDeviceMaintenance9FeaturesKHR en9 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR,
                                                   .maintenance9 = VK_TRUE };
   const char *ext[] = { "VK_KHR_maintenance9" };
   vkt_init(&t, argc, argv, &en9, ext, 1);
   int checks = 0;

   VkPhysicalDeviceMaintenance9FeaturesKHR f9 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR };
   VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f9 };
   t.vkGetPhysicalDeviceFeatures2(t.pd, &f2);
   checks++; VKT_CHECK(f9.maintenance9, "maintenance9 %d", f9.maintenance9);
   VkPhysicalDeviceMaintenance9PropertiesKHR p9 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_PROPERTIES_KHR };
   VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p9 };
   t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
   checks++; VKT_CHECK(p9.defaultVertexAttributeValue == VK_DEFAULT_VERTEX_ATTRIBUTE_VALUE_ZERO_ZERO_ZERO_ONE_KHR,
                       "defaultVertexAttributeValue %d", p9.defaultVertexAttributeValue);

   VkQueueFamilyOwnershipTransferPropertiesKHR ot = { .sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_OWNERSHIP_TRANSFER_PROPERTIES_KHR,
                                                      .optimalImageTransferToQueueFamilies = 0xdead };
   VkQueueFamilyProperties2 qf = { .sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2, .pNext = &ot };
   uint32_t nq = 1;
   t.vkGetPhysicalDeviceQueueFamilyProperties2(t.pd, &nq, &qf);
   checks++; VKT_CHECK(ot.optimalImageTransferToQueueFamilies == 1, "optimalImageTransferToQueueFamilies %#x",
                       ot.optimalImageTransferToQueueFamilies);

   /* queries created reset: results read back as unavailable */
   const VkQueryType types[2] = { VK_QUERY_TYPE_OCCLUSION, VK_QUERY_TYPE_TIMESTAMP };
   /* Timestamp availability is a syncobj, which the no-device shim always
    * reports signalled: that pool is only checked on the GPU. */
   for (int q = 0; q < (t.gpu ? 2 : 1); q++) {
      VkQueryPoolCreateInfo qci = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                    .flags = VK_QUERY_POOL_CREATE_RESET_BIT_KHR, .queryType = types[q], .queryCount = 40 };
      VkQueryPool pool; VKR(t.vkCreateQueryPool(t.dev, &qci, NULL, &pool));
      uint64_t r[80]; memset(r, 0xff, sizeof(r));
      VkResult res = t.vkGetQueryPoolResults(t.dev, pool, 0, 40, sizeof(r), r, 16,
                                             VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
      int bad = 0;
      for (int i = 0; i < 40; i++) bad += r[2 * i + 1] != 0;
      checks++; VKT_CHECK(res == VK_NOT_READY && bad == 0, "query type %d: result %d, %d available", types[q], res, bad);
   }

   /* a device without queues */
   {
      VkPhysicalDeviceMaintenance9FeaturesKHR e9 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_9_FEATURES_KHR,
                                                     .maintenance9 = VK_TRUE };
      VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &e9,
                                 .enabledExtensionCount = 1, .ppEnabledExtensionNames = ext };
      VkDevice d; VkResult r = t.vkCreateDevice(t.pd, &dci, NULL, &d);
      checks++; VKT_CHECK(r == VK_SUCCESS, "no-queue device %d", r);
      if (r == VK_SUCCESS) t.vkDestroyDevice(d, NULL);
   }

   const VkFormat fmt = VK_FORMAT_R32G32B32A32_UINT;
   VkPipelineLayout l = vkt_empty_layout(&t);
   VkPipeline p = vkt_graphics(&t, "m9.vert", "passu4.frag", VK_PRIMITIVE_TOPOLOGY_POINT_LIST, fmt, l);
   struct vkt_target tg = vkt_target(&t, W, 1, fmt, 16);
   VkClearColorValue clear = { .uint32 = { 9, 9, 9, 9 } };
   VkCommandBuffer cb = vkt_begin(&t);
   vkt_begin_render(&t, cb, &tg, &clear);
   t.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
   t.vkCmdDraw(cb, 16, 1, 0, 0);
   vkt_end_render(&t, cb, &tg);
   vkt_submit(&t, cb);
   checks++;
   if (t.gpu) {
      const uint32_t *px = tg.rb.map;
      for (uint32_t x = 0; x < W; x++) {
         const uint32_t *q = &px[x * 4];
         uint32_t e[4] = { 9, 9, 9, 9 };
         if (x < 16) { e[0] = 0; e[1] = 0x3f800000; e[2] = 1; e[3] = 0; }
         checks++;
         VKT_CHECK(!memcmp(q, e, 16), "pixel %u = %#x %#x %#x %#x", x, q[0], q[1], q[2], q[3]);
      }
   }
   return vkt_done(&t, "m9", checks);
}
