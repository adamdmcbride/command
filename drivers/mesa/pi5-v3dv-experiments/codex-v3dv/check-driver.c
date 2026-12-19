/* Offscreen Vulkan regression. ISC license. Build steps in README.md. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vulkan/vulkan.h>
#define VK(call)                                                               \
  do {                                                                         \
    VkResult r = (call);                                                       \
    if (r != VK_SUCCESS) {                                                     \
      fprintf(stderr, "%s: %d at %d\n", #call, r, __LINE__);                   \
      exit(1);                                                                 \
    }                                                                          \
  } while (0)
enum { W = 32, H = 8, REPLAYS = 4 };
static VkDevice dev;
static VkPhysicalDeviceMemoryProperties types;
static VkDeviceMemory memories[9];
static VkBuffer buffers[9];
static uint32_t nmem, nbuf;
static VkBool32 address_allocation;
static VkDeviceMemory allocate(VkMemoryRequirements req,
                               VkMemoryPropertyFlags flags) {
  for (uint32_t t = 0; t < types.memoryTypeCount; t++) {
    if (!(req.memoryTypeBits & (1u << t)) ||
        (types.memoryTypes[t].propertyFlags & flags) != flags)
      continue;
    VkMemoryAllocateInfo info = {.sType =
                                     VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                 .allocationSize = req.size,
                                 .memoryTypeIndex = t};
    VkMemoryAllocateFlagsInfo flags_info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
        .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    if (address_allocation)
      info.pNext = &flags_info;
    VkDeviceMemory m;
    VK(vkAllocateMemory(dev, &info, NULL, &m));
    memories[nmem++] = m;
    return m;
  }
  fprintf(stderr, "required memory type missing\n");
  exit(1);
}
static VkBuffer host_buffer(size_t len, VkBufferUsageFlags usage, void **map) {
  VkBuffer buf;
  VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                           .size = len,
                           .usage = usage,
                           .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  VK(vkCreateBuffer(dev, &bi, NULL, &buf));
  buffers[nbuf++] = buf;
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(dev, buf, &req);
  VkDeviceMemory m = allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  VK(vkBindBufferMemory(dev, buf, m, 0));
  VK(vkMapMemory(dev, m, 0, len, 0, map));
  return buf;
}
static VkShaderModule load_shader(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    perror(path);
    exit(1);
  }
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  rewind(f);
  uint32_t *words = malloc(n);
  if (!words || fread(words, 1, n, f) != (size_t)n)
    exit(1);
  fclose(f);
  VkShaderModuleCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = n,
      .pCode = words};
  VkShaderModule shader;
  VK(vkCreateShaderModule(dev, &info, NULL, &shader));
  free(words);
  return shader;
}
static uint64_t ns(clockid_t clock_id) {
  struct timespec t;
  if (clock_gettime(clock_id, &t)) {
    perror("clock_gettime");
    exit(1);
  }
  return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec;
}
int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  const char *route = argc >= 3 ? argv[2] : "ext";
  VkBool32 with_bda = !strcmp(route, "bda"),
           secondary = !strcmp(route, "secondary");
  int route_profile = argc >= 2 && !strcmp(argv[1], "batch");
  int record_profile = argc >= 2 && strcmp(argv[1], "record") == 0;
  int submit_profile = argc >= 2 && strcmp(argv[1], "submit") == 0;
  if (argc > 3 || (argc > 1 && !record_profile && !submit_profile &&
                   !route_profile && strcmp(argv[1], "check")))
    return 2;
  int replays = submit_profile ? 192 : REPLAYS;
  uint64_t record_cpu = 0, submit_cpu = 0, full_cpu = 0;

  VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                           .pApplicationName = "Codex Pi driver probe",
                           .apiVersion = VK_API_VERSION_1_2};
  VkInstance instance;
  VkInstanceCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                             .pApplicationInfo = &app};
  VK(vkCreateInstance(&ii, NULL, &instance));
  uint32_t n = 1;
  VkPhysicalDevice pd;
  VK(vkEnumeratePhysicalDevices(instance, &n, &pd));
  if (n != 1)
    return 2;
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(pd, &props);
  if (strncmp(props.deviceName, "V3D", 3)) {
    fprintf(stderr, "unexpected device %s\n", props.deviceName);
    return 2;
  }
  vkGetPhysicalDeviceMemoryProperties(pd, &types);
  uint32_t families = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(pd, &families, NULL);
  VkQueueFamilyProperties *qp = calloc(families, sizeof(*qp));
  vkGetPhysicalDeviceQueueFamilyProperties(pd, &families, qp);
  uint32_t family = 0;
  while (family < families && !(qp[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
    family++;
  free(qp);
  if (family == families)
    return 2;
  float priority = 1;
  VkDeviceQueueCreateInfo qi = {.sType =
                                    VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                .queueFamilyIndex = family,
                                .queueCount = 1,
                                .pQueuePriorities = &priority};
  const char *ext = VK_EXT_MULTI_DRAW_EXTENSION_NAME;
  VkPhysicalDeviceMultiDrawFeaturesEXT multi = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTI_DRAW_FEATURES_EXT,
      .multiDraw = VK_TRUE};
  VkPhysicalDeviceFeatures capabilities;
  vkGetPhysicalDeviceFeatures(pd, &capabilities);
  VkPhysicalDeviceFeatures enabled = {.multiDrawIndirect =
                                          capabilities.multiDrawIndirect};
  VkPhysicalDeviceBufferDeviceAddressFeatures address = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
      .bufferDeviceAddress = with_bda};
  if (with_bda)
    multi.pNext = &address;
  VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                           .pNext = &multi,
                           .pEnabledFeatures = &enabled,
                           .queueCreateInfoCount = 1,
                           .pQueueCreateInfos = &qi,
                           .enabledExtensionCount = 1,
                           .ppEnabledExtensionNames = &ext};
  VK(vkCreateDevice(pd, &di, NULL, &dev));
  VkQueue queue;
  vkGetDeviceQueue(dev, family, 0, &queue);
  PFN_vkCmdDrawMultiEXT draw_multi =
      (PFN_vkCmdDrawMultiEXT)vkGetDeviceProcAddr(dev, "vkCmdDrawMultiEXT");
  if (!draw_multi)
    return 2;

  VkDeviceSize stride = props.limits.minUniformBufferOffsetAlignment;
  if (stride < 16)
    stride = 16;
  uint8_t *colors, *pixels;
  VkBuffer ubo = host_buffer(4 * stride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                             (void **)&colors);
  VkBuffer out = host_buffer(W * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             (void **)&pixels);
  uint32_t *indices;
  VkBuffer ib =
      host_buffer(24 * sizeof(*indices), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                  (void **)&indices);
  for (int i = 0; i < 24; i++)
    indices[i] = i;
  uint8_t *ind_data;
  VkBuffer indirect =
      host_buffer(2 * sizeof(VkDrawIndexedIndirectCommand),
                  VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, (void **)&ind_data);
  if (!strcmp(route, "indirect-indexed")) {
    VkDrawIndexedIndirectCommand cmd[2] = {{6, 1, 0, 0, 0}, {6, 1, 18, 0, 0}};
    memcpy(ind_data, cmd, sizeof(cmd));
  } else {
    VkDrawIndirectCommand cmd[2] = {{6, 1, 0, 0}, {6, 1, 18, 0}};
    memcpy(ind_data, cmd, sizeof(cmd));
  }
  VkDeviceAddress *late_pointer;
  VkBuffer address_ubo = host_buffer(16, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                     (void **)&late_pointer);
  const float inputs[4][4] = {
      {1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 0, 0}, {0, 0, 1, 0}};
  for (int i = 0; i < 4; i++)
    memcpy(colors + stride * i, inputs[i], 16);
  VkImageCreateInfo im = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                          .imageType = VK_IMAGE_TYPE_2D,
                          .format = VK_FORMAT_R8G8B8A8_UNORM,
                          .extent = {W, H, 1},
                          .mipLevels = 1,
                          .arrayLayers = 1,
                          .samples = VK_SAMPLE_COUNT_1_BIT,
                          .tiling = VK_IMAGE_TILING_OPTIMAL,
                          .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                   VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                          .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  VkImage image;
  VK(vkCreateImage(dev, &im, NULL, &image));
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(dev, image, &req);
  VK(vkBindImageMemory(dev, image, allocate(req, 0), 0));
  VkImageViewCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = im.format,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  VkImageView view;
  VK(vkCreateImageView(dev, &vi, NULL, &view));
  VkAttachmentDescription att = {
      .format = im.format,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
  VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub = {.pipelineBindPoint =
                                  VK_PIPELINE_BIND_POINT_GRAPHICS,
                              .colorAttachmentCount = 1,
                              .pColorAttachments = &ref};
  VkSubpassDependency dep = {
      .srcSubpass = 0,
      .dstSubpass = VK_SUBPASS_EXTERNAL,
      .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
      .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
  VkRenderPassCreateInfo ri = {.sType =
                                   VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                               .attachmentCount = 1,
                               .pAttachments = &att,
                               .subpassCount = 1,
                               .pSubpasses = &sub,
                               .dependencyCount = 1,
                               .pDependencies = &dep};
  VkRenderPass pass;
  VK(vkCreateRenderPass(dev, &ri, NULL, &pass));
  VkFramebufferCreateInfo fi = {.sType =
                                    VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                .renderPass = pass,
                                .attachmentCount = 1,
                                .pAttachments = &view,
                                .width = W,
                                .height = H,
                                .layers = 1};
  VkFramebuffer frame;
  VK(vkCreateFramebuffer(dev, &fi, NULL, &frame));

  VkDescriptorSetLayoutBinding bindings[3] = {
      {.binding = 0,
       .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
       .descriptorCount = 1,
       .stageFlags = VK_SHADER_STAGE_VERTEX_BIT},
      {.binding = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
       .descriptorCount = 1,
       .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
      {.binding = 2,
       .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
       .descriptorCount = 1,
       .stageFlags = VK_SHADER_STAGE_VERTEX_BIT}};
  VkDescriptorSetLayoutCreateInfo li = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 3,
      .pBindings = bindings};
  VkDescriptorSetLayout layout;
  VK(vkCreateDescriptorSetLayout(dev, &li, NULL, &layout));
  VkDescriptorPoolSize size[2] = {
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2},
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1}};
  VkDescriptorPoolCreateInfo poi = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 2,
      .pPoolSizes = size};
  VkDescriptorPool pool;
  VK(vkCreateDescriptorPool(dev, &poi, NULL, &pool));
  VkDescriptorSetAllocateInfo sai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = pool,
      .descriptorSetCount = 1,
      .pSetLayouts = &layout};
  VkDescriptorSet set;
  VK(vkAllocateDescriptorSets(dev, &sai, &set));
  VkDescriptorBufferInfo bu = {ubo, 0, 16};
  VkWriteDescriptorSet writes[2];
  for (uint32_t i = 0; i < 2; i++)
    writes[i] = (VkWriteDescriptorSet){
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set,
        .dstBinding = i,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
        .pBufferInfo = &bu};
  vkUpdateDescriptorSets(dev, 2, writes, 0, NULL);
  VkDescriptorBufferInfo pointer_info = {address_ubo, 0, 16};
  VkWriteDescriptorSet pointer_write = {
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstSet = set,
      .dstBinding = 2,
      .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
      .descriptorCount = 1,
      .pBufferInfo = &pointer_info};
  vkUpdateDescriptorSets(dev, 1, &pointer_write, 0, NULL);
  VkPipelineLayoutCreateInfo pli = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &layout};
  VkPipelineLayout pl;
  VK(vkCreatePipelineLayout(dev, &pli, NULL, &pl));
  VkPipelineShaderStageCreateInfo stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_VERTEX_BIT,
       .module =
           load_shader(with_bda ? "check-bda.vert.spv" : "check.vert.spv"),
       .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
       .module = load_shader("check.frag.spv"),
       .pName = "main"}};
  VkPipelineVertexInputStateCreateInfo vertex = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo input = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
  VkViewport viewport = {0, 0, W, H, 0, 1};
  VkRect2D scissor = {{0, 0}, {W, H}};
  VkPipelineViewportStateCreateInfo vp = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .pViewports = &viewport,
      .scissorCount = 1,
      .pScissors = &scissor};
  VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode = VK_POLYGON_MODE_FILL,
      .cullMode = VK_CULL_MODE_NONE,
      .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
      .lineWidth = 1};
  VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState chan = {.colorWriteMask = 0xf};
  VkPipelineColorBlendStateCreateInfo blend = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &chan};
  VkGraphicsPipelineCreateInfo pi = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 2,
      .pStages = stages,
      .pVertexInputState = &vertex,
      .pInputAssemblyState = &input,
      .pViewportState = &vp,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pColorBlendState = &blend,
      .layout = pl,
      .renderPass = pass};
  VkPipeline pipeline;
  VK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, NULL, &pipeline));
  VkCommandPoolCreateInfo ci = {.sType =
                                    VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                .queueFamilyIndex = family};
  VkCommandPool cp;
  VK(vkCreateCommandPool(dev, &ci, NULL, &cp));
  VkCommandBufferAllocateInfo cai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = cp,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1};
  VkCommandBuffer cb;
  VK(vkAllocateCommandBuffers(dev, &cai, &cb));
  VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT};
  VK(vkBeginCommandBuffer(cb, &begin));
  VkClearValue clear = {.color = {{0, 0, 0, 0}}};
  VkRenderPassBeginInfo rb = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                              .renderPass = pass,
                              .framebuffer = frame,
                              .renderArea = scissor,
                              .clearValueCount = 1,
                              .pClearValues = &clear};
  VkCommandBuffer primary = cb;
  vkCmdBeginRenderPass(primary, &rb,
                       secondary ? VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS
                                 : VK_SUBPASS_CONTENTS_INLINE);
  if (secondary) {
    cai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    VK(vkAllocateCommandBuffers(dev, &cai, &cb));
    VkCommandBufferInheritanceInfo inherit = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO,
        .renderPass = pass,
        .framebuffer = frame};
    VkCommandBufferBeginInfo secondary_begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT |
                 VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT,
        .pInheritanceInfo = &inherit};
    VK(vkBeginCommandBuffer(cb, &secondary_begin));
  }
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  uint32_t offsets[2] = {0, 2 * stride};
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set,
                          2, offsets);
  VkMultiDrawInfoEXT draws[2] = {{0, 6}, {18, 6}};
  VkMultiDrawIndexedInfoEXT idraws[2] = {{0, 6, 0}, {18, 6, 0}};
  PFN_vkCmdDrawMultiIndexedEXT multi_indexed =
      (PFN_vkCmdDrawMultiIndexedEXT)vkGetDeviceProcAddr(
          dev, "vkCmdDrawMultiIndexedEXT");
  vkCmdBindIndexBuffer(cb, ib, 0, VK_INDEX_TYPE_UINT32);
  uint64_t batch_start = ns(CLOCK_THREAD_CPUTIME_ID);
  for (int k = 0; k < (route_profile ? 512 : 1); k++) {
    if (!strcmp(route, "indirect") || !strcmp(route, "indirect-indexed")) {
      int indexed = !strcmp(route, "indirect-indexed");
      uint32_t step = indexed ? sizeof(VkDrawIndexedIndirectCommand)
                              : sizeof(VkDrawIndirectCommand);
      uint32_t per_call = enabled.multiDrawIndirect ? 2 : 1;
      for (uint32_t i = 0; i < 2; i += per_call) {
        if (indexed)
          vkCmdDrawIndexedIndirect(cb, indirect, i * step, per_call, step);
        else
          vkCmdDrawIndirect(cb, indirect, i * step, per_call, step);
      }
    } else if (!strcmp(route, "ext-indexed"))
      multi_indexed(cb, 2, idraws, 1, 0, sizeof(idraws[0]), NULL);
    else if (!strcmp(route, "indexed")) {
      vkCmdDrawIndexed(cb, 6, 1, 0, 0, 0);
      vkCmdDrawIndexed(cb, 6, 1, 18, 0, 0);
    } else if (!strcmp(route, "direct")) {
      vkCmdDraw(cb, 6, 1, 0, 0);
      vkCmdDraw(cb, 6, 1, 18, 0);
    } else if (!strcmp(route, "instanced"))
      vkCmdDraw(cb, 6, 2, 0, 0);
    else if (!strcmp(route, "ext") || secondary || with_bda ||
             !strcmp(route, "ordered"))
      draw_multi(cb, 2, draws, 1, 0, sizeof(draws[0]));
    else {
      fprintf(stderr, "unknown route %s\n", route);
      return 2;
    }
  }
  uint64_t batch_time = ns(CLOCK_THREAD_CPUTIME_ID) - batch_start;
  if (record_profile) {
    uint64_t start = ns(CLOCK_THREAD_CPUTIME_ID);
    for (uint32_t i = 0; i < 1536; i++) {
      offsets[0] = (i % 2) * stride;
      vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1,
                              &set, 2, offsets);
      vkCmdDraw(cb, 6, 1, 6, 0);
    }
    record_cpu = ns(CLOCK_THREAD_CPUTIME_ID) - start;
  }
  offsets[0] = stride;
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set,
                          2, offsets);
  vkCmdDraw(cb, 6, 1, 6, 0);
  offsets[1] = 3 * stride;
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set,
                          2, offsets);
  vkCmdDraw(cb, 6, 1, 12, 0);
  if (secondary) {
    VK(vkEndCommandBuffer(cb));
    vkCmdExecuteCommands(primary, 1, &cb);
    cb = primary;
  }
  vkCmdEndRenderPass(cb);
  VkBufferImageCopy copy = {
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {W, H, 1}};
  vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, out,
                         1, &copy);
  VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                          .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, NULL, 0,
                       NULL);
  VK(vkEndCommandBuffer(cb));
  if (with_bda) {
    float *value;
    address_allocation = VK_TRUE;
    VkBuffer late = host_buffer(16,
                                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                (void **)&value);
    address_allocation = VK_FALSE;
    memset(value, 0, 16);
    value[2] = 1.0f;
    VkBufferDeviceAddressInfo addr = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = late};
    *late_pointer = vkGetBufferDeviceAddress(dev, &addr);
    if (!*late_pointer)
      return 2;
  }
  VkSemaphoreCreateInfo sci = {.sType =
                                   VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  VkSemaphore signals[4];
  for (int i = 0; i < 4; i++)
    VK(vkCreateSemaphore(dev, &sci, NULL, &signals[i]));
  VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence;
  VK(vkCreateFence(dev, &fci, NULL, &fence));
  VkPipelineStageFlags waits[3] = {VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                   VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                   VK_PIPELINE_STAGE_ALL_COMMANDS_BIT};
  VkSubmitInfo submits[3] = {{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                              .commandBufferCount = 1,
                              .pCommandBuffers = &cb,
                              .signalSemaphoreCount = 3,
                              .pSignalSemaphores = signals},
                             {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                              .waitSemaphoreCount = 3,
                              .pWaitSemaphores = signals,
                              .pWaitDstStageMask = waits}};
  uint32_t submission_count = 2;
  if (!strcmp(route, "ordered")) {
    submits[1].commandBufferCount = 1;
    submits[1].pCommandBuffers = &cb;
    submits[1].signalSemaphoreCount = 1;
    submits[1].pSignalSemaphores = &signals[3];
    submits[2] = (VkSubmitInfo){.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                                .waitSemaphoreCount = 1,
                                .pWaitSemaphores = &signals[3],
                                .pWaitDstStageMask = waits};
    submission_count = 3;
    replays = 64;
  }
  uint8_t expected[4][4] = {
      {255, 0, 0, 255}, {0, 255, 0, 255}, {0, 255, 255, 255}, {255, 0, 0, 255}};
  if (with_bda)
    for (int i = 0; i < 4; i++)
      expected[i][2] = 255;
  for (int r = 0; r < replays; r++) {
    memset(pixels, 0xd5, W * H * 4);
    uint64_t process_start = ns(CLOCK_PROCESS_CPUTIME_ID),
             submit_start = ns(CLOCK_THREAD_CPUTIME_ID);
    VK(vkQueueSubmit(queue, submission_count, submits, fence));
    submit_cpu += ns(CLOCK_THREAD_CPUTIME_ID) - submit_start;
    VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, 5000000000ull));
    full_cpu += ns(CLOCK_PROCESS_CPUTIME_ID) - process_start;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (memcmp(&pixels[(y * W + x) * 4], expected[x / (W / 4)], 4)) {
          fprintf(stderr, "replay %d x%d y%d actual %02x %02x %02x %02x\n", r,
                  x, y, pixels[(y * W + x) * 4], pixels[(y * W + x) * 4 + 1],
                  pixels[(y * W + x) * 4 + 2], pixels[(y * W + x) * 4 + 3]);
          return 1;
        }
    VK(vkResetFences(dev, 1, &fence));
  }
  VK(vkDeviceWaitIdle(dev));
  vkDestroyFence(dev, fence, NULL);
  for (int i = 0; i < 4; i++)
    vkDestroySemaphore(dev, signals[i], NULL);
  vkDestroyCommandPool(dev, cp, NULL);
  vkDestroyPipeline(dev, pipeline, NULL);
  for (int i = 0; i < 2; i++)
    vkDestroyShaderModule(dev, stages[i].module, NULL);
  vkDestroyPipelineLayout(dev, pl, NULL);
  vkDestroyDescriptorPool(dev, pool, NULL);
  vkDestroyDescriptorSetLayout(dev, layout, NULL);
  vkDestroyFramebuffer(dev, frame, NULL);
  vkDestroyRenderPass(dev, pass, NULL);
  vkDestroyImageView(dev, view, NULL);
  vkDestroyImage(dev, image, NULL);
  for (uint32_t i = 0; i < nbuf; i++)
    vkDestroyBuffer(dev, buffers[i], NULL);
  for (uint32_t i = 0; i < nmem; i++)
    vkFreeMemory(dev, memories[i], NULL);
  vkDestroyDevice(dev, NULL);
  vkDestroyInstance(instance, NULL);
  printf("route=%s multiDrawIndirect=%u batch_record_ns=%.2f\n", route,
         enabled.multiDrawIndirect,
         (double)batch_time / (route_profile ? 512 : 1));
  printf("PI_DRIVER_PIXELS_PASS device=%s replays=%d checked_rgba_bytes=%d "
         "signals=3\n",
         props.deviceName, replays, replays * W * H * 4);
  if (record_profile || submit_profile)
    printf("PROFILE record_ns_per_update_draw=%.2f submit_ns_per_pair=%.2f "
           "process_ns_per_pair_through_wait=%.2f\n",
           record_cpu / 1536.0, submit_cpu / (double)replays,
           full_cpu / (double)replays);
  return 0;
}
