/* vkvideo-probe: checks the Vulkan Video decode surface of one ICD, loaded directly.
 *   vkvideo-probe /path/libvulkan_broadcom.so
 * Prints queue families, H.265 Main/Main10 capabilities and formats, then creates a
 * device with the decode queue, a session, session parameters (one SPS/PPS), records
 * BeginVideoCoding/ControlVideoCoding(RESET)/EndVideoCoding and submits it.
 * Ends with "PROBE OK" or "PROBE FAIL <step>". */
#define VK_NO_PROTOTYPES
#define VK_ENABLE_BETA_EXTENSIONS
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PFN_vkGetInstanceProcAddr gipa;
static VkInstance inst;
static VkDevice dev;
#define IP(name) PFN_##name name = (PFN_##name)gipa(inst, #name)
#define FAIL(step) do { printf("PROBE FAIL %s\n", step); return 1; } while (0)
#define CHECK(r, step) do { VkResult _r = (r); if (_r != VK_SUCCESS) { printf("PROBE FAIL %s (%d)\n", step, _r); return 1; } } while (0)

static void profile(VkVideoProfileInfoKHR *p, VkVideoDecodeH265ProfileInfoKHR *h, int ten) {
   *h = VkVideoDecodeH265ProfileInfoKHR{ VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PROFILE_INFO_KHR, NULL,
         ten ? STD_VIDEO_H265_PROFILE_IDC_MAIN_10 : STD_VIDEO_H265_PROFILE_IDC_MAIN };
   *p = VkVideoProfileInfoKHR{ VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR, h,
         VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR, VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR,
         ten ? VK_VIDEO_COMPONENT_BIT_DEPTH_10_BIT_KHR : VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR,
         ten ? VK_VIDEO_COMPONENT_BIT_DEPTH_10_BIT_KHR : VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR };
}

int main(int argc, char **argv) {
   if (argc < 2) { fprintf(stderr, "usage: %s icd.so\n", argv[0]); return 2; }
   void *so = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
   if (!so) { printf("PROBE FAIL dlopen %s\n", dlerror()); return 1; }
   gipa = (PFN_vkGetInstanceProcAddr)dlsym(so, "vk_icdGetInstanceProcAddr");
   if (!gipa) FAIL("gipa");
   IP(vkCreateInstance);
   VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "vkvideo-probe", 1, NULL, 0, VK_API_VERSION_1_3 };
   VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &ai, 0, NULL, 0, NULL };
   CHECK(vkCreateInstance(&ici, NULL, &inst), "instance");
   IP(vkEnumeratePhysicalDevices); IP(vkGetPhysicalDeviceQueueFamilyProperties2);
   IP(vkEnumerateDeviceExtensionProperties); IP(vkGetPhysicalDeviceVideoCapabilitiesKHR);
   IP(vkGetPhysicalDeviceVideoFormatPropertiesKHR); IP(vkCreateDevice); IP(vkGetDeviceProcAddr);
   uint32_t n = 1; VkPhysicalDevice pd;
   vkEnumeratePhysicalDevices(inst, &n, &pd);
   if (!n) FAIL("no device");

   uint32_t ne = 0; vkEnumerateDeviceExtensionProperties(pd, NULL, &ne, NULL);
   VkExtensionProperties *ex = (VkExtensionProperties *)calloc(ne, sizeof(*ex)); vkEnumerateDeviceExtensionProperties(pd, NULL, &ne, ex);
   int have = 0;
   for (uint32_t i = 0; i < ne; i++)
      if (strstr(ex[i].extensionName, "video")) { printf("EXT %s %u\n", ex[i].extensionName, ex[i].specVersion); have++; }
   if (have < 3) FAIL("video extensions missing");

   uint32_t nq = 0; vkGetPhysicalDeviceQueueFamilyProperties2(pd, &nq, NULL);
   VkQueueFamilyProperties2 qf[8]; VkQueueFamilyVideoPropertiesKHR qv[8]; VkQueueFamilyQueryResultStatusPropertiesKHR qs[8];
   if (nq > 8) nq = 8;
   for (uint32_t i = 0; i < nq; i++) {
      qs[i] = VkQueueFamilyQueryResultStatusPropertiesKHR{ VK_STRUCTURE_TYPE_QUEUE_FAMILY_QUERY_RESULT_STATUS_PROPERTIES_KHR };
      qv[i] = VkQueueFamilyVideoPropertiesKHR{ VK_STRUCTURE_TYPE_QUEUE_FAMILY_VIDEO_PROPERTIES_KHR, &qs[i] };
      qf[i] = VkQueueFamilyProperties2{ VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2, &qv[i] };
   }
   vkGetPhysicalDeviceQueueFamilyProperties2(pd, &nq, qf);
   int vfam = -1;
   for (uint32_t i = 0; i < nq; i++) {
      printf("QUEUE %u flags=0x%x count=%u videoOps=0x%x status=%u\n", i, qf[i].queueFamilyProperties.queueFlags,
             qf[i].queueFamilyProperties.queueCount, qv[i].videoCodecOperations, qs[i].queryResultStatusSupport);
      if (qf[i].queueFamilyProperties.queueFlags & VK_QUEUE_VIDEO_DECODE_BIT_KHR) vfam = i;
   }
   if (vfam < 0) FAIL("no decode queue");

   for (int ten = 0; ten < 2; ten++) {
      VkVideoProfileInfoKHR p; VkVideoDecodeH265ProfileInfoKHR h; profile(&p, &h, ten);
      VkVideoDecodeH265CapabilitiesKHR hc = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_CAPABILITIES_KHR };
      VkVideoDecodeCapabilitiesKHR dc = { VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR, &hc };
      VkVideoCapabilitiesKHR c = { VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR, &dc };
      VkResult r = vkGetPhysicalDeviceVideoCapabilitiesKHR(pd, &p, &c);
      printf("CAPS %s r=%d flags=0x%x dec=0x%x max=%ux%u min=%ux%u dpb=%u refs=%u level=%d std=%s\n", ten ? "main10" : "main", r,
             c.flags, dc.flags, c.maxCodedExtent.width, c.maxCodedExtent.height, c.minCodedExtent.width, c.minCodedExtent.height,
             c.maxDpbSlots, c.maxActiveReferencePictures, hc.maxLevelIdc, c.stdHeaderVersion.extensionName);
      if (r != VK_SUCCESS) FAIL("caps");
      VkVideoProfileListInfoKHR pl = { VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR, NULL, 1, &p };
      /* Output, DPB-only, and both (DPB_AND_OUTPUT_COINCIDE). */
      VkImageUsageFlags us[3] = { VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR, VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR,
                                  VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR | VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR };
      static const char *const uname[3] = { "dst", "dpb", "dpb+dst" };
      for (int u = 0; u < 3; u++) {
         VkPhysicalDeviceVideoFormatInfoKHR fi = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_FORMAT_INFO_KHR, &pl, us[u] };
         uint32_t nf = 0; r = vkGetPhysicalDeviceVideoFormatPropertiesKHR(pd, &fi, &nf, NULL);
         VkVideoFormatPropertiesKHR fp[4]; for (int i = 0; i < 4; i++) fp[i] = VkVideoFormatPropertiesKHR{ VK_STRUCTURE_TYPE_VIDEO_FORMAT_PROPERTIES_KHR };
         if (nf > 4) nf = 4;
         if (r == VK_SUCCESS) r = vkGetPhysicalDeviceVideoFormatPropertiesKHR(pd, &fi, &nf, fp);
         for (uint32_t i = 0; i < nf; i++)
            printf("FORMAT %s %s format=%d usage=0x%x flags=0x%x tiling=%d\n", ten ? "main10" : "main", uname[u],
                   fp[i].format, fp[i].imageUsageFlags, fp[i].imageCreateFlags, fp[i].imageTiling);
         if (r != VK_SUCCESS || !nf) FAIL("formats");
      }
   }

   float prio = 1.0f;
   VkDeviceQueueCreateInfo qci[2] = {
      { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio },
      { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, (uint32_t)vfam, 1, &prio } };
   const char *dexts[] = { "VK_KHR_video_queue", "VK_KHR_video_decode_queue", "VK_KHR_video_decode_h265" };
   VkPhysicalDeviceSynchronization2Features s2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES, NULL, VK_TRUE };
   VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &s2, 0, 2, qci, 0, NULL, 3, dexts, NULL };
   CHECK(vkCreateDevice(pd, &dci, NULL, &dev), "device");
#define DP(name) PFN_##name name = (PFN_##name)vkGetDeviceProcAddr(dev, #name); if (!name) FAIL(#name)
   DP(vkGetDeviceQueue); DP(vkCreateVideoSessionKHR); DP(vkDestroyVideoSessionKHR);
   DP(vkGetVideoSessionMemoryRequirementsKHR); DP(vkCreateVideoSessionParametersKHR);
   DP(vkDestroyVideoSessionParametersKHR); DP(vkCreateCommandPool); DP(vkAllocateCommandBuffers);
   DP(vkBeginCommandBuffer); DP(vkEndCommandBuffer); DP(vkCmdBeginVideoCodingKHR); DP(vkCmdControlVideoCodingKHR);
   DP(vkCmdEndVideoCodingKHR); DP(vkQueueSubmit); DP(vkQueueWaitIdle); DP(vkDestroyCommandPool); DP(vkDestroyDevice);
   VkQueue q; vkGetDeviceQueue(dev, vfam, 0, &q);

   VkVideoProfileInfoKHR p; VkVideoDecodeH265ProfileInfoKHR h; profile(&p, &h, 0);
   VkExtensionProperties stdv = { VK_STD_VULKAN_VIDEO_CODEC_H265_DECODE_EXTENSION_NAME, VK_STD_VULKAN_VIDEO_CODEC_H265_DECODE_SPEC_VERSION };
   VkVideoSessionCreateInfoKHR sci = { VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR, NULL, (uint32_t)vfam, 0, &p,
         VK_FORMAT_G8_B8R8_2PLANE_420_UNORM, { 1920, 1088 }, VK_FORMAT_G8_B8R8_2PLANE_420_UNORM, 17, 16, &stdv };
   VkVideoSessionKHR vs;
   CHECK(vkCreateVideoSessionKHR(dev, &sci, NULL, &vs), "session");
   uint32_t nm = 99; vkGetVideoSessionMemoryRequirementsKHR(dev, vs, &nm, NULL);
   printf("SESSION memory bindings=%u\n", nm);

   StdVideoH265ProfileTierLevel ptl = {};
   ptl.general_profile_idc = STD_VIDEO_H265_PROFILE_IDC_MAIN;
   ptl.general_level_idc = STD_VIDEO_H265_LEVEL_IDC_4_1;
   StdVideoH265DecPicBufMgr dpbm = {};
   dpbm.max_dec_pic_buffering_minus1[0] = 4;
   dpbm.max_num_reorder_pics[0] = 2;
   StdVideoH265VideoParameterSet vps = {};
   vps.pProfileTierLevel = &ptl;
   vps.pDecPicBufMgr = &dpbm;
   StdVideoH265SequenceParameterSet sps = {};
   sps.chroma_format_idc = STD_VIDEO_H265_CHROMA_FORMAT_IDC_420;
   sps.pic_width_in_luma_samples = 1920;
   sps.pic_height_in_luma_samples = 1080;
   sps.log2_max_pic_order_cnt_lsb_minus4 = 4;
   sps.log2_diff_max_min_luma_coding_block_size = 3;
   sps.log2_diff_max_min_luma_transform_block_size = 3;
   sps.pProfileTierLevel = &ptl;
   sps.pDecPicBufMgr = &dpbm;
   StdVideoH265PictureParameterSet pps = {};
   VkVideoDecodeH265SessionParametersAddInfoKHR add = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_ADD_INFO_KHR, NULL, 1, &vps, 1, &sps, 1, &pps };
   VkVideoDecodeH265SessionParametersCreateInfoKHR hpci = { VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_CREATE_INFO_KHR, NULL, 1, 1, 1, &add };
   VkVideoSessionParametersCreateInfoKHR pci = { VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR, &hpci, 0, VK_NULL_HANDLE, vs };
   VkVideoSessionParametersKHR vp;
   CHECK(vkCreateVideoSessionParametersKHR(dev, &pci, NULL, &vp), "parameters");

   /* Layered and single DPB/output images at the decoder's sizes. */
   {
      DP(vkCreateImage); DP(vkDestroyImage); DP(vkGetImageMemoryRequirements);
      static const struct { uint32_t w, h, layers; VkImageUsageFlags u; int ten; } im[] = {
         { 3840, 2160, 17, VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR, 0 },
         { 3840, 2160, 17, VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR, 1 },
         { 4096, 4096, 17, VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR, 0 },
         { 3840, 2160, 32, VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR, 0 },
         { 4096, 4096, 32, VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR, 1 },
         { 4096, 4096, 64, VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR, 1 },
         { 3840, 2160, 1, VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0 },
         { 3840, 2160, 1, VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 1 },
         { 1920, 1088, 1, VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR | VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR | VK_IMAGE_USAGE_SAMPLED_BIT, 0 },
         { 3840, 2160, 1, VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR | VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR | VK_IMAGE_USAGE_SAMPLED_BIT, 1 },
      };
      for (unsigned i = 0; i < sizeof(im) / sizeof(im[0]); i++) {
         VkVideoProfileInfoKHR ip; VkVideoDecodeH265ProfileInfoKHR ih; profile(&ip, &ih, im[i].ten);
         VkVideoProfileListInfoKHR ipl = { VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR, NULL, 1, &ip };
         VkImageCreateInfo ici = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &ipl, 0, VK_IMAGE_TYPE_2D,
            im[i].ten ? VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16 : VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
            { im[i].w, im[i].h, 1 }, 1, im[i].layers, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, im[i].u,
            VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED };
         VkImage img = VK_NULL_HANDLE;
         VkResult r = vkCreateImage(dev, &ici, NULL, &img);
         VkMemoryRequirements mr = {};
         if (r == VK_SUCCESS) { vkGetImageMemoryRequirements(dev, img, &mr); vkDestroyImage(dev, img, NULL); }
         printf("IMAGE %ux%u layers=%u usage=0x%x ten=%d r=%d size=%llu\n", im[i].w, im[i].h, im[i].layers,
                im[i].u, im[i].ten, r, (unsigned long long)mr.size);
      }
   }

   /* What a layered DPB may hold, as the CTS asks (core query, no profile). */
   {
      PFN_vkGetPhysicalDeviceImageFormatProperties gifp = (PFN_vkGetPhysicalDeviceImageFormatProperties)
         gipa(inst, "vkGetPhysicalDeviceImageFormatProperties");
      VkImageFormatProperties ifp = {};
      VkResult r = gifp(pd, VK_FORMAT_G8_B8R8_2PLANE_420_UNORM, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                        VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR, 0, &ifp);
      printf("DPBPROPS r=%d maxArrayLayers=%u maxExtent=%ux%u maxResourceSize=%llu\n", r, ifp.maxArrayLayers,
             ifp.maxExtent.width, ifp.maxExtent.height, (unsigned long long)ifp.maxResourceSize);
   }

   /* Result status queries (VK_KHR_video_queue). */
   {
      DP(vkCreateQueryPool); DP(vkDestroyQueryPool);
      VkQueryPoolCreateInfo qpi = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, &p, 0, VK_QUERY_TYPE_RESULT_STATUS_ONLY_KHR, 4, 0 };
      VkQueryPool qp = VK_NULL_HANDLE;
      VkResult r = vkCreateQueryPool(dev, &qpi, NULL, &qp);
      printf("QUERYPOOL result_status r=%d\n", r);
      if (r == VK_SUCCESS) vkDestroyQueryPool(dev, qp, NULL);
   }

   VkCommandPoolCreateInfo cpi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, 0, (uint32_t)vfam };
   VkCommandPool pool; CHECK(vkCreateCommandPool(dev, &cpi, NULL, &pool), "pool");
   VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
   VkCommandBuffer cb; CHECK(vkAllocateCommandBuffers(dev, &cai, &cb), "cmdbuf");
   VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
   CHECK(vkBeginCommandBuffer(cb, &bi), "begin");
   VkVideoBeginCodingInfoKHR bci = { VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR, NULL, 0, vs, vp, 0, NULL };
   vkCmdBeginVideoCodingKHR(cb, &bci);
   VkVideoCodingControlInfoKHR cci = { VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR, NULL, VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR };
   vkCmdControlVideoCodingKHR(cb, &cci);
   VkVideoEndCodingInfoKHR eci = { VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR };
   vkCmdEndVideoCodingKHR(cb, &eci);
   CHECK(vkEndCommandBuffer(cb), "end");
   VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 0, NULL };
   CHECK(vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE), "submit");
   CHECK(vkQueueWaitIdle(q), "wait");
   vkDestroyCommandPool(dev, pool, NULL);
   vkDestroyVideoSessionParametersKHR(dev, vp, NULL);
   vkDestroyVideoSessionKHR(dev, vs, NULL);
   vkDestroyDevice(dev, NULL);
   printf("PROBE OK\n");
   return 0;
}
