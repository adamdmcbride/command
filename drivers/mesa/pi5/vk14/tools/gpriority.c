/* VK_KHR_global_priority after perf 0006 (kernel DRM_IOCTL_V3D_SET_PRIORITY):
 * the queue family lists the levels the kernel allows (MEDIUM only on a kernel
 * without the ioctl), MEDIUM always creates a device, every
 * listed level creates a device or gives VK_ERROR_NOT_PERMITTED, and a level
 * outside the enum is refused.
 *   gpriority ICD SPV_DIR   (no GPU work besides vkDeviceWaitIdle)
 */
#include "vkt.h"

static VkResult make(struct vkt *t, const VkQueueGlobalPriority *p, uint32_t n)
{
   float prio = 1;
   VkDeviceQueueGlobalPriorityCreateInfo gp[2];
   VkDeviceQueueCreateInfo qci[2];
   for (uint32_t i = 0; i < n; i++) {
      gp[i] = (VkDeviceQueueGlobalPriorityCreateInfo){ .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO,
                                                       .globalPriority = p[i] };
      qci[i] = (VkDeviceQueueCreateInfo){ .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .pNext = &gp[i],
                                          .queueCount = 1, .pQueuePriorities = &prio };
   }
   const char *ext[] = { "VK_KHR_global_priority" };
   VkDeviceCreateInfo dci = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = n,
                              .pQueueCreateInfos = qci, .enabledExtensionCount = 1, .ppEnabledExtensionNames = ext };
   VkDevice d;
   VkResult r = t->vkCreateDevice(t->pd, &dci, NULL, &d);
   if (r == VK_SUCCESS) {
      r = t->vkDeviceWaitIdle(d);
      t->vkDestroyDevice(d, NULL);
   }
   return r;
}

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkQueueFamilyGlobalPriorityProperties gpp = { .sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_GLOBAL_PRIORITY_PROPERTIES };
   VkQueueFamilyProperties2 qf = { .sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2, .pNext = &gpp };
   uint32_t n = 1;
   t.vkGetPhysicalDeviceQueueFamilyProperties2(t.pd, &n, &qf);
   printf("GPRIORITY levels:");
   int has_medium = 0;
   for (uint32_t i = 0; i < gpp.priorityCount; i++) {
      printf(" %d", gpp.priorities[i]);
      has_medium |= gpp.priorities[i] == VK_QUEUE_GLOBAL_PRIORITY_MEDIUM;
      if (i) { checks++; VKT_CHECK(gpp.priorities[i] > gpp.priorities[i - 1], "levels not ascending"); }
   }
   printf("\n");
   /* the M5 shim has no priority ioctl: exactly MEDIUM */
   if (!t.gpu) {
      checks++; VKT_CHECK(gpp.priorityCount == 1, "expected MEDIUM only, got %u levels", gpp.priorityCount);
   }
   checks++; VKT_CHECK(gpp.priorityCount >= 1 && gpp.priorityCount <= 4 && has_medium, "MEDIUM missing or count %u", gpp.priorityCount);
   for (uint32_t i = 0; i < gpp.priorityCount; i++) {
      VkResult r = make(&t, &gpp.priorities[i], 1);
      printf("GPRIORITY level %d -> %d\n", gpp.priorities[i], r);
      checks++;
      if (gpp.priorities[i] <= VK_QUEUE_GLOBAL_PRIORITY_MEDIUM)
         VKT_CHECK(r == VK_SUCCESS, "level %d gave %d", gpp.priorities[i], r);
      else
         VKT_CHECK(r == VK_SUCCESS || r == VK_ERROR_NOT_PERMITTED, "level %d gave %d", gpp.priorities[i], r);
   }
   /* a level outside the enum is refused, not accepted */
   VkQueueGlobalPriority bad = (VkQueueGlobalPriority)0x7ff;
   VkResult r = make(&t, &bad, 1);
   checks++; VKT_CHECK(r != VK_SUCCESS, "level 0x7ff accepted");
   return vkt_done(&t, "gpriority", checks);
}
