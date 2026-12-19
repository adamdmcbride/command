/* VK_EXT_external_memory_host check. Without kernel userptr BOs
 * (DRM_V3D_PARAM_SUPPORTS_USERPTR, v3dv_userptr.h) the extension must stay
 * hidden and host allocations must report not importable. With them:
 * a page-aligned malloc'd range is imported (type from
 * vkGetMemoryHostPointerPropertiesEXT), the GPU copies a device buffer into it
 * and out of it with vkCmdCopyBuffer, and flush/invalidate make both
 * directions visible.
 *   hostptr ICD SPV_DIR       (VKT_GPU=1 submits and checks)
 */
#include <stdlib.h>
#include "vkt.h"

#define N (64 * 1024)

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   PFN_vkEnumerateDeviceExtensionProperties edep =
      (PFN_vkEnumerateDeviceExtensionProperties)t.gipa(t.inst, "vkEnumerateDeviceExtensionProperties");
   PFN_vkGetPhysicalDeviceExternalBufferProperties gebp =
      (PFN_vkGetPhysicalDeviceExternalBufferProperties)t.gipa(t.inst, "vkGetPhysicalDeviceExternalBufferProperties");
   uint32_t n = 0; edep(t.pd, NULL, &n, NULL);
   VkExtensionProperties *ep = calloc(n, sizeof(*ep)); edep(t.pd, NULL, &n, ep);
   int has = 0;
   for (uint32_t i = 0; i < n; i++) has |= !strcmp(ep[i].extensionName, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME);
   VkPhysicalDeviceExternalBufferInfo bi = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO,
      .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT };
   VkExternalBufferProperties bp = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES };
   gebp(t.pd, &bi, &bp);
   const int importable = !!(bp.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT);
   VKT_CHECK(importable == has, "importable %d but extension %d", importable, has); checks++;
   printf("HOSTPTR extension=%d importable=%d\n", has, importable);
   if (!has) { printf("HOSTPTR not exposed: kernel has no userptr BOs\n"); return vkt_done(&t, "hostptr", checks); }

   /* a second device with the extension enabled */
   const char *exts[] = { VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME };
   t.vkDestroyDevice(t.dev, NULL);
   vkt_init(&t, argc, argv, NULL, exts, 1);
   PFN_vkGetMemoryHostPointerPropertiesEXT ghpp =
      (PFN_vkGetMemoryHostPointerPropertiesEXT)t.gipa(t.inst, "vkGetMemoryHostPointerPropertiesEXT");
   PFN_vkFlushMappedMemoryRanges flush = (PFN_vkFlushMappedMemoryRanges)t.gipa(t.inst, "vkFlushMappedMemoryRanges");
   PFN_vkInvalidateMappedMemoryRanges inval = (PFN_vkInvalidateMappedMemoryRanges)t.gipa(t.inst, "vkInvalidateMappedMemoryRanges");
   uint32_t *host = aligned_alloc(4096, N);
   for (uint32_t i = 0; i < N / 4; i++) host[i] = 0xa5000000u ^ (i * 2654435761u);
   VkMemoryHostPointerPropertiesEXT hp = { .sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT };
   VKR(ghpp(t.dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, host, &hp));
   VKT_CHECK(hp.memoryTypeBits, "no memory type for host pointers"); checks++;
   uint32_t type = __builtin_ctz(hp.memoryTypeBits);

   VkExternalMemoryBufferCreateInfo ebci = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
                                             .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT };
   VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = &ebci, .size = N,
                              .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT };
   VkBuffer hb; VKR(t.vkCreateBuffer(t.dev, &bci, NULL, &hb));
   VkImportMemoryHostPointerInfoEXT imp = { .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
      .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, .pHostPointer = host };
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &imp, .allocationSize = N, .memoryTypeIndex = type };
   VkDeviceMemory hm; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &hm));
   VKR(t.vkBindBufferMemory(t.dev, hb, hm, 0));
   void *p = NULL; VKR(t.vkMapMemory(t.dev, hm, 0, VK_WHOLE_SIZE, 0, &p));
   VKT_CHECK(p == host, "map %p is not the host pointer %p", p, (void *)host); checks++;

   struct vkt_buf dev = vkt_buffer(&t, N, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
   VkMappedMemoryRange r = { .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = hm, .size = VK_WHOLE_SIZE };
   VKR(flush(t.dev, 1, &r));
   /* host -> device, then device (inverted by the CPU) -> host */
   VkCommandBuffer cb = vkt_begin(&t);
   VkBufferCopy c = { 0, 0, N };
   t.vkCmdCopyBuffer(cb, hb, dev.b, 1, &c);
   vkt_submit(&t, cb);
   if (t.gpu) {
      int bad = 0;
      for (uint32_t i = 0; i < N / 4; i++) bad += ((uint32_t *)dev.map)[i] != host[i];
      VKT_CHECK(!bad, "host->device: %d words wrong", bad); checks++;
      for (uint32_t i = 0; i < N / 4; i++) ((uint32_t *)dev.map)[i] = ~host[i];
   }
   memset(host, 0, N);
   VKR(flush(t.dev, 1, &r));
   cb = vkt_begin(&t);
   t.vkCmdCopyBuffer(cb, dev.b, hb, 1, &c);
   vkt_submit(&t, cb);
   VKR(inval(t.dev, 1, &r));
   if (t.gpu) {
      int bad = 0;
      for (uint32_t i = 0; i < N / 4; i++) bad += host[i] != ~(0xa5000000u ^ (i * 2654435761u));
      VKT_CHECK(!bad, "device->host: %d words wrong", bad); checks++;
   }
   return vkt_done(&t, "hostptr", checks);
}
