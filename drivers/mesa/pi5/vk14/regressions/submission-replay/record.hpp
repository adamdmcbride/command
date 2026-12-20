// SPDX-License-Identifier: MIT
// Included by the off-device runtime client inside its anonymous namespace.
// Exercise the real CSD handle collector with two separate non-BDA allocations.
void record_sample(const vkt &t, VkPipeline pipeline, VkPipelineLayout layout,
                   VkDescriptorSetLayout set, VkDescriptorType type, bool sampled, bool texel,
                   bool read, bool high, bool uab, bool partial) {
#define CALL(fn) load<PFN_##fn>(t, #fn)
    require(std::ifstream("/dev/dri").fail(), "no render devices expected");
    printf("RES_BEGIN sampled=%d texel=%d read=%d high=%d uab=%d partial=%d\n",
           sampled, texel, read, high, uab, partial);
    auto allocate = [&](VkMemoryRequirements req) {
        auto m = init<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        require(req.memoryTypeBits != 0, "memory type");
        m.allocationSize = req.size;
        m.memoryTypeIndex = __builtin_ctz(req.memoryTypeBits);
        VkDeviceMemory mem{};
        VK(CALL(vkAllocateMemory)(t.dev, &m, nullptr, &mem));
        return mem;
    };
    VkMemoryRequirements req{};
    VkDeviceMemory pixels{};
    VkImage image{};
    VkImageView view{};
    VkBuffer input{};
    VkBufferView bv{};
    VkSampler sampler{};
    const VkImageSubresourceRange sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (texel) {
        auto ci = init<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        ci.size = 256;
        ci.usage = sampled ? VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT : VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT;
        VK(CALL(vkCreateBuffer)(t.dev, &ci, nullptr, &input));
        CALL(vkGetBufferMemoryRequirements)(t.dev, input, &req);
        pixels = allocate(req);
        VK(CALL(vkBindBufferMemory)(t.dev, input, pixels, 0));
        auto buf = init<VkBufferViewCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO);
        buf.buffer = input;
        buf.range = 256;
        buf.format = sampled ? VK_FORMAT_R8G8B8A8_SINT : VK_FORMAT_R32_SINT;
        VK(CALL(vkCreateBufferView)(t.dev, &buf, nullptr, &bv));
    } else {
        auto img = init<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        img.imageType = VK_IMAGE_TYPE_2D;
        img.format = sampled ? VK_FORMAT_R8G8B8A8_SINT : VK_FORMAT_R32_SINT;
        img.extent = {16, 16, 1};
        img.mipLevels = img.arrayLayers = 1;
        img.samples = VK_SAMPLE_COUNT_1_BIT;
        img.usage = sampled ? VK_IMAGE_USAGE_SAMPLED_BIT : VK_IMAGE_USAGE_STORAGE_BIT;
        VK(CALL(vkCreateImage)(t.dev, &img, nullptr, &image));
        CALL(vkGetImageMemoryRequirements)(t.dev, image, &req);
        pixels = allocate(req);
        VK(CALL(vkBindImageMemory)(t.dev, image, pixels, 0));
        auto vi = init<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        vi.image = image;
        vi.format = img.format;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.subresourceRange = sub;
        VK(CALL(vkCreateImageView)(t.dev, &vi, nullptr, &view));
        auto si = init<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        si.borderColor = VK_BORDER_COLOR_INT_TRANSPARENT_BLACK;
        VK(CALL(vkCreateSampler)(t.dev, &si, nullptr, &sampler));
    }
    auto bi = init<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    bi.size = 16;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer buffer{};
    VK(CALL(vkCreateBuffer)(t.dev, &bi, nullptr, &buffer));
    CALL(vkGetBufferMemoryRequirements)(t.dev, buffer, &req);
    auto data = allocate(req);
    VK(CALL(vkBindBufferMemory)(t.dev, buffer, data, 0));
    VkDescriptorPoolSize sizes[] = {{type, 3}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
    std::array<VkBufferView,3> views{bv,bv,bv};
    auto pool_info = init<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    if (uab) pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    pool_info.maxSets = 1;
    pool_info.pPoolSizes = sizes;
    pool_info.poolSizeCount = 2;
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
    VkWriteDescriptorSet writes[2]{};
    for (unsigned b = 0; b < 2; ++b) {
        auto &w = writes[b];
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = descriptors;
        w.dstBinding = b;
        w.descriptorCount = sizes[b].descriptorCount;
        w.descriptorType = sizes[b].type;
        if (b == 1) w.pBufferInfo = &out;
        else if (texel) w.pTexelBufferView = views.data(); else w.pImageInfo = in.data();
    }
    CALL(vkUpdateDescriptorSets)(t.dev, 2, writes, 0, nullptr);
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
    barrier.subresourceRange = sub;
    if (!texel) CALL(vkCmdPipelineBarrier)(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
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
    CALL(vkDestroyBufferView)(t.dev, bv, nullptr);
    CALL(vkDestroyBuffer)(t.dev, input, nullptr);
    CALL(vkDestroySampler)(t.dev, sampler, nullptr);
    CALL(vkDestroyImageView)(t.dev, view, nullptr);
    CALL(vkDestroyImage)(t.dev, image, nullptr);
    CALL(vkDestroyBuffer)(t.dev, buffer, nullptr);
    CALL(vkFreeMemory)(t.dev, data, nullptr);
    CALL(vkFreeMemory)(t.dev, pixels, nullptr);
    puts("RES_END");
#undef CALL
}
