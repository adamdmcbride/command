/* memoryTypeBits per buffer usage and image kind. A HOST_VISIBLE|HOST_CACHED
 * type must be offered for every buffer usage combination (except indirect,
 * which the kernel's indirect CPU job reads through its own cached mapping)
 * and for every linear image, as apps (Quake II RTX) search only those bits.
 *   memtypes ICD SPV_DIR   (no GPU work; meaningful on the Pi, where type 2 exists)
 */
#include "vkt.h"

int main(int argc, char **argv)
{
   struct vkt t;
   vkt_init(&t, argc, argv, NULL, NULL, 0);
   int checks = 0;
   VkPhysicalDeviceMemoryProperties mp;
   t.vkGetPhysicalDeviceMemoryProperties(t.pd, &mp);
   uint32_t cached = 0;
   const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
   for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
      printf("MEMTYPES type %u flags 0x%x\n", i, mp.memoryTypes[i].propertyFlags);
      if ((mp.memoryTypes[i].propertyFlags & want) == want)
         cached |= 1u << i;
   }
   /* V3DV's type 1 (cached, coherent) is for video bitstreams only; the general
    * cached type (2) needs /dev/udmabuf, which the shim lacks: nothing to check.
    */
   int general = 0;
   for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
      if ((cached >> i & 1) && !(mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
         general = 1;
   if (!general) {
      printf("MEMTYPES no general cached type (no udmabuf): checks skipped\n");
      return vkt_done(&t, "memtypes", checks);
   }
   /* the buffer usages of Vulkan 1.0-1.2 plus device address */
   static const VkBufferUsageFlags bits[] = {
      VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT,
      VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
      VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
      VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
   };
   const unsigned nb = sizeof(bits) / sizeof(bits[0]);
   unsigned missing = 0, tested = 0;
   for (unsigned m = 1; m < (1u << nb); m++) {
      VkBufferUsageFlags u = 0;
      for (unsigned j = 0; j < nb; j++)
         if (m & (1u << j)) u |= bits[j];
      VkBufferCreateInfo bci = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 4096, .usage = u };
      VkBuffer b; VKR(t.vkCreateBuffer(t.dev, &bci, NULL, &b));
      VkMemoryRequirements r; t.vkGetBufferMemoryRequirements(t.dev, b, &r);
      tested++;
      if (!(u & VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT) && !(r.memoryTypeBits & cached)) {
         if (missing++ < 5) printf("MEMTYPES buffer usage 0x%x bits 0x%x lacks cached 0x%x\n", u, r.memoryTypeBits, cached);
      }
   }
   checks++;
   VKT_CHECK(missing == 0, "%u of %u buffer usage combinations lack the cached type", missing, tested);
   printf("MEMTYPES buffers: %u combinations, %u missing the cached type 0x%x\n", tested, missing, cached);

   static const VkImageUsageFlags ib[] = {
      VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_USAGE_SAMPLED_BIT,
      VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
   };
   static const VkFormat fmts[] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_B8G8R8A8_UNORM };
   unsigned imissing = 0, itested = 0;
   for (unsigned f = 0; f < 4; f++)
   for (unsigned m = 1; m < 32; m++) {
      VkImageUsageFlags u = 0;
      for (unsigned j = 0; j < 5; j++) if (m & (1u << j)) u |= ib[j];
      VkImageFormatProperties ifp;
      if (t.vkGetPhysicalDeviceImageFormatProperties(t.pd, fmts[f], VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_LINEAR, u, 0, &ifp))
         continue;
      VkImageCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
         .format = fmts[f], .extent = { 640, 360, 1 }, .mipLevels = 1, .arrayLayers = 1,
         .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_LINEAR, .usage = u };
      VkImage im; VKR(t.vkCreateImage(t.dev, &ici, NULL, &im));
      VkMemoryRequirements r; t.vkGetImageMemoryRequirements(t.dev, im, &r);
      itested++;
      if (!(r.memoryTypeBits & cached) && imissing++ < 5)
         printf("MEMTYPES linear image fmt %d usage 0x%x bits 0x%x lacks cached 0x%x\n", fmts[f], u, r.memoryTypeBits, cached);
   }
   checks++;
   VKT_CHECK(imissing == 0, "%u of %u linear images lack the cached type", imissing, itested);
   printf("MEMTYPES linear images: %u kinds, %u missing the cached type 0x%x\n", itested, imissing, cached);
   return vkt_done(&t, "memtypes", checks);
}
