// SPDX-License-Identifier: MIT
// Included by the off-device runtime client inside its anonymous namespace.
// Exercise the real CSD handle collector with two separate non-BDA allocations.
void record_sample(const vkt &t, VkPipeline pipeline, VkPipelineLayout layout,
                   VkDescriptorSetLayout set, unsigned image_flags, unsigned filter_flags) {
#define CALL(fn) load<PFN_##fn>(t, #fn)
    require(std::ifstream("/dev/dri").fail(), "no render devices expected");
    printf("RES_BEGIN image=%u sampler=%u\n", image_flags, filter_flags);
    auto allocate = [&](VkMemoryRequirements req) {
        auto m = init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        require(req.memoryTypeBits != 0, "memory type");
        m.allocationSize = req.size;
        m.memoryTypeIndex = __builtin_ctz(req.memoryTypeBits);
        VkDeviceMemory mem{};
        VK(CALL(vkAllocateMemory)(t.dev, &m, nullptr, &mem));
        return mem;
    };
    auto img = init<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    img.imageType = VK_IMAGE_TYPE_2D;
    img.format = VK_FORMAT_R8G8B8A8_SINT;
    img.extent = {16, 16, 1};
    img.mipLevels = img.arrayLayers = 1;
    img.samples = VK_SAMPLE_COUNT_1_BIT;
    img.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImage image{};
    VK(CALL(vkCreateImage)(t.dev, &img, nullptr, &image));
    VkMemoryRequirements req{};
    CALL(vkGetImageMemoryRequirements)(t.dev, image, &req);
    auto pixels = allocate(req);
    VK(CALL(vkBindImageMemory)(t.dev, image, pixels, 0));
    auto vi = init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    vi.image = image;
    vi.format = img.format;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view{};
    VK(CALL(vkCreateImageView)(t.dev, &vi, nullptr, &view));
    VkSampler sampler{};
    auto si = init<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    si.borderColor = VK_BORDER_COLOR_INT_TRANSPARENT_BLACK;
    VK(CALL(vkCreateSampler)(t.dev, &si, nullptr, &sampler));
    auto bi = init<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bi.size = 16;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer buffer{};
    VK(CALL(vkCreateBuffer)(t.dev, &bi, nullptr, &buffer));
    CALL(vkGetBufferMemoryRequirements)(t.dev, buffer, &req);
    auto data = allocate(req);
    VK(CALL(vkBindBufferMemory)(t.dev, buffer, data, 0));
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
                                    {VK_DESCRIPTOR_TYPE_SAMPLER, 3}};
    auto pool_info = init<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pool_info.maxSets = 1;
    pool_info.pPoolSizes = sizes;
    pool_info.poolSizeCount = 3;
    VkDescriptorPool pool{};
    VK(CALL(vkCreateDescriptorPool)(t.dev, &pool_info, nullptr, &pool));
    auto ai = init<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &set;
    VkDescriptorSet descriptors{};
    VK(CALL(vkAllocateDescriptorSets)(t.dev, &ai, &descriptors));
    VkDescriptorBufferInfo out{buffer, 0, 16};
    std::array<VkDescriptorImageInfo, 3> in{};
    in.fill({sampler, view, VK_IMAGE_LAYOUT_GENERAL});
    VkWriteDescriptorSet writes[3]{};
    for (unsigned b = 0; b < 3; ++b) {
        auto &w = writes[b];
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = descriptors;
        w.dstBinding = b;
        w.descriptorCount = sizes[b].descriptorCount;
        w.descriptorType = sizes[b].type;
        if (b == 1) w.pBufferInfo = &out;
        else w.pImageInfo = in.data();
    }
    CALL(vkUpdateDescriptorSets)(t.dev, 3, writes, 0, nullptr);
    auto pi = init<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    VkCommandPool commands{};
    VK(CALL(vkCreateCommandPool)(t.dev, &pi, nullptr, &commands));
    auto ca = init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    ca.commandPool = commands;
    ca.commandBufferCount = 1;
    VkCommandBuffer cmd{};
    VK(CALL(vkAllocateCommandBuffers)(t.dev, &ca, &cmd));
    auto begin = init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    VK(CALL(vkBeginCommandBuffer)(cmd, &begin));
    auto barrier = init<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = vi.subresourceRange;
    CALL(vkCmdPipelineBarrier)(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    CALL(vkCmdBindPipeline)(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    CALL(vkCmdBindDescriptorSets)(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout,
                                  0, 1, &descriptors, 0, nullptr);
    const int params[] = {1, 0};
    CALL(vkCmdPushConstants)(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(params), params);
    CALL(vkCmdDispatch)(cmd, 1, 1, 1);
    VK(CALL(vkEndCommandBuffer)(cmd));
    VkQueue queue{};
    CALL(vkGetDeviceQueue)(t.dev, 0, 0, &queue);
    auto submit = init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    VK(CALL(vkQueueSubmit)(queue, 1, &submit, VK_NULL_HANDLE));
    VK(CALL(vkQueueWaitIdle)(queue));
    CALL(vkDestroyCommandPool)(t.dev, commands, nullptr);
    CALL(vkDestroyDescriptorPool)(t.dev, pool, nullptr);
    CALL(vkDestroySampler)(t.dev, sampler, nullptr);
    CALL(vkDestroyImageView)(t.dev, view, nullptr);
    CALL(vkDestroyImage)(t.dev, image, nullptr);
    CALL(vkDestroyBuffer)(t.dev, buffer, nullptr);
    CALL(vkFreeMemory)(t.dev, data, nullptr);
    CALL(vkFreeMemory)(t.dev, pixels, nullptr);
    puts("RES_END");
#undef CALL
}
