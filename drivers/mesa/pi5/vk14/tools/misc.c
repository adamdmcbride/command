/* Small API checks for extensions without shader work:
 * calibrated timestamps (device domain = CLOCK_MONOTONIC), trinary min/max shader.
 *   misc ICD SPV_DIR
 */
#include "vkt.h"
#include <time.h>
#include <sys/mman.h>
int main(int argc, char **argv)
{
   struct vkt t;
   const char *exts[] = { "VK_KHR_calibrated_timestamps", "VK_EXT_pageable_device_local_memory", "VK_EXT_memory_priority",
                          "VK_EXT_map_memory_placed", "VK_KHR_map_memory2" };
   VkPhysicalDeviceMapMemoryPlacedFeaturesEXT mp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAP_MEMORY_PLACED_FEATURES_EXT,
      .memoryMapPlaced = VK_TRUE, .memoryUnmapReserve = VK_TRUE };
   vkt_init(&t, argc, argv, &mp, exts, 5);
   int checks = 0;
   PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR domains =
      (PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR)t.gipa(t.inst, "vkGetPhysicalDeviceCalibrateableTimeDomainsKHR");
   PFN_vkGetCalibratedTimestampsKHR cal = (PFN_vkGetCalibratedTimestampsKHR)t.gipa(t.inst, "vkGetCalibratedTimestampsKHR");
   uint32_t n = 8; VkTimeDomainKHR d[8];
   VKR(domains(t.pd, &n, d));
   int has_dev = 0, has_mono = 0;
   for (uint32_t i = 0; i < n; i++) { has_dev |= d[i] == VK_TIME_DOMAIN_DEVICE_KHR; has_mono |= d[i] == VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR; }
   checks++; VKT_CHECK(has_dev && has_mono, "domains device=%d monotonic=%d", has_dev, has_mono);
   VkCalibratedTimestampInfoKHR ci[2] = {
      { .sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, .timeDomain = VK_TIME_DOMAIN_DEVICE_KHR },
      { .sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR, .timeDomain = VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR } };
   uint64_t ts[2], dev;
   VKR(cal(t.dev, 2, ci, ts, &dev));
   double period = t.props.limits.timestampPeriod;
   double diff = (double)ts[0] * period - (double)ts[1];
   checks++; VKT_CHECK(diff > -1e6 && diff < 1e6, "device %llu * %.1f vs monotonic %llu (diff %.0f ns)", (unsigned long long)ts[0], period, (unsigned long long)ts[1], diff);
   checks++; VKT_CHECK(dev < 1000000, "max deviation %llu ns", (unsigned long long)dev);
   PFN_vkSetDeviceMemoryPriorityEXT prio = (PFN_vkSetDeviceMemoryPriorityEXT)t.gipa(t.inst, "vkSetDeviceMemoryPriorityEXT");
   struct vkt_buf b = vkt_buffer(&t, 4096, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
   checks++; VKT_CHECK(prio != NULL, "vkSetDeviceMemoryPriorityEXT missing");
   if (prio) prio(t.dev, b.m, 0.25f);
   struct vkt_compute c = vkt_compute(&t, "trinary.comp", &b, 1);
   if (t.gpu) {
      float *f = b.map;
      for (int i = 0; i < 48; i++) f[i] = (float)((i * 37) % 11) - 5.0f;
      vkt_dispatch(&t, &c, 1, NULL, 0);
      for (int i = 0; i < 16; i++) {
         float a = (float)((i * 37) % 11) - 5.0f, x = (float)(((i + 16) * 37) % 11) - 5.0f, y = (float)(((i + 32) * 37) % 11) - 5.0f;
         float mn = a < x ? a : x; mn = mn < y ? mn : y;
         float mx = a > x ? a : x; mx = mx > y ? mx : y;
         float md = a + x + y - mn - mx;
         checks++; VKT_CHECK(f[64 + i * 4] == mn && f[65 + i * 4] == mx && f[66 + i * 4] == md, "trinary %d: %g %g %g", i, f[64 + i * 4], f[65 + i * 4], f[66 + i * 4]);
      }
   }
   /* VK_EXT_map_memory_placed: map at a reserved address, unmap keeping the reservation. */
   {
      PFN_vkMapMemory2KHR map2 = (PFN_vkMapMemory2KHR)t.gipa(t.inst, "vkMapMemory2KHR");
      PFN_vkUnmapMemory2KHR unmap2 = (PFN_vkUnmapMemory2KHR)t.gipa(t.inst, "vkUnmapMemory2KHR");
      VkPhysicalDeviceMapMemoryPlacedPropertiesEXT mpp = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAP_MEMORY_PLACED_PROPERTIES_EXT };
      VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &mpp };
      t.vkGetPhysicalDeviceProperties2(t.pd, &p2);
      size_t align = mpp.minPlacedMemoryMapAlignment;
      checks++; VKT_CHECK(align >= 4096 && (align & (align - 1)) == 0, "minPlacedMemoryMapAlignment %zu", align);
      size_t size = align * 3;
      VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = size,
         .memoryTypeIndex = vkt_memtype(&t, ~0u, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) };
      VkDeviceMemory m; VKR(t.vkAllocateMemory(t.dev, &mai, NULL, &m));
      void *want = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      VkMemoryMapPlacedInfoEXT pi = { .sType = VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT, .pPlacedAddress = want };
      VkMemoryMapInfoKHR mi = { .sType = VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR, .pNext = &pi, .flags = VK_MEMORY_MAP_PLACED_BIT_EXT,
                                .memory = m, .offset = 0, .size = VK_WHOLE_SIZE };
      void *got = NULL;
      VKR(map2(t.dev, &mi, &got));
      checks++; VKT_CHECK(got == want, "placed map at %p, wanted %p", got, want);
      ((volatile uint32_t *)got)[0] = 0x1234abcd;
      checks++; VKT_CHECK(((volatile uint32_t *)got)[0] == 0x1234abcd, "placed map not writable");
      VkMemoryUnmapInfoKHR ui = { .sType = VK_STRUCTURE_TYPE_MEMORY_UNMAP_INFO_KHR, .flags = VK_MEMORY_UNMAP_RESERVE_BIT_EXT, .memory = m };
      VKR(unmap2(t.dev, &ui));
      /* The range must still be reserved: a hinted map elsewhere must not land on it. */
      void *again = mmap(want, align, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
      checks++; VKT_CHECK(again == MAP_FAILED, "reserved range was released");
      if (again != MAP_FAILED) munmap(again, align);
      VKR(map2(t.dev, &mi, &got));
      checks++; VKT_CHECK(got == want && ((volatile uint32_t *)got)[0] == 0x1234abcd, "re-map lost data");
      VkMemoryUnmapInfoKHR u0 = { .sType = VK_STRUCTURE_TYPE_MEMORY_UNMAP_INFO_KHR, .memory = m };
      VKR(unmap2(t.dev, &u0));
      t.vkFreeMemory(t.dev, m, NULL);
      munmap(want, size);
   }
   return vkt_done(&t, "misc", checks);
}
