// SPDX-License-Identifier: MIT
// Experimental small-heap profile for single-queue, immutable mip uploads.
// The CPU stages original bytes. GPU blits perform filtering and conversion.
bool initialize = want("COMMAND_QUERY_INITIALIZE_IMAGES");
uint32_t cleared = 0;
// Make discarded color storage deterministic before first shader use.
// Never modify a transition from a defined layout or an ownership transfer.
// Use a local copy of the image barrier and restore its destination scope.
bool initializeImage(VkCommandBuffer cb, VkPipelineStageFlags from, VkPipelineStageFlags to,
                     VkDependencyFlags deps, VkImageMemoryBarrier &b) {
    if (!initialize || deps || b.pNext || b.oldLayout != VK_IMAGE_LAYOUT_UNDEFINED ||
        b.newLayout != VK_IMAGE_LAYOUT_GENERAL || b.srcQueueFamilyIndex != VK_QUEUE_FAMILY_IGNORED ||
        b.dstQueueFamilyIndex != VK_QUEUE_FAMILY_IGNORED ||
        b.subresourceRange.aspectMask != VK_IMAGE_ASPECT_COLOR_BIT ||
        !(b.dstAccessMask & (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)))
        return false;
    auto it = images.find(b.image);
    if (it == images.end())
        return false;
    const auto &ci = it->second;
    constexpr auto usage =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    if (ci.flags || ci.pNext || (ci.usage & usage) != usage || ci.samples != VK_SAMPLE_COUNT_1_BIT)
        return false;
    auto temp = b;
    temp.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    DEV(CmdPipelineBarrier)(cb, from, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &temp);
    const VkClearColorValue zero{};
    DEV(CmdClearColorImage)(cb, b.image, b.newLayout, &zero, 1, &b.subresourceRange);
    temp.oldLayout = b.newLayout;
    temp.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    temp.dstAccessMask = b.dstAccessMask | VK_ACCESS_SHADER_READ_BIT;
    DEV(CmdPipelineBarrier)(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, to, 0, 0, nullptr, 0, nullptr, 1, &temp);
    cleared++;
    return true;
}
bool compact = want("COMMAND_QUERY_SMALL_HEAP");
struct Reduced {
    VkExtent3D original;
    uint32_t levels, drop;
};
struct Stream {
    VkDeviceSize bytes;
    VkDeviceMemory memory{};
    void *mapped{};
    std::unique_ptr<unsigned char[]> shadow;
};
std::map<VkImage, Reduced> reduced;
std::map<VkBuffer, Stream> streams;
std::map<VkDeviceMemory, VkBuffer> streamMemory;
std::map<VkImage, VkDeviceMemory> backing;
std::map<VkDeviceMemory, VkDeviceSize> reservations;
std::map<VkCommandBuffer, uint32_t> shrink;
std::map<VkImage, bool> initial;
bool sawBatch = false;
uint32_t copies = 0;
static constexpr VkDeviceSize scratchBytes = 32ull << 20;
static bool eligible(const VkImageCreateInfo &i) {
    constexpr auto both =
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    return i.imageType == VK_IMAGE_TYPE_2D && i.arrayLayers == 1 && i.mipLevels >= 1 && !i.flags &&
           !i.pNext && i.samples == VK_SAMPLE_COUNT_1_BIT && i.tiling == VK_IMAGE_TILING_OPTIMAL &&
           (i.usage & ~VK_IMAGE_USAGE_STORAGE_BIT) == both && i.initialLayout == VK_IMAGE_LAYOUT_UNDEFINED &&
           (i.format == VK_FORMAT_R8G8B8A8_UNORM || i.format == VK_FORMAT_R8G8B8A8_SRGB ||
            i.format == VK_FORMAT_R16_UNORM);
}
static VkExtent3D mip(VkExtent3D e, uint32_t n) {
    return {std::max(e.width >> n, 1u), std::max(e.height >> n, 1u), 1};
}
static VkDeviceSize footprint(VkExtent3D e, VkFormat f) {
    return VkDeviceSize(e.width) * e.height * (f == VK_FORMAT_R16_UNORM ? 2 : 4);
}
static uint32_t resize(VkImageCreateInfo &ci) {
    uint32_t n = 0;
    while (ci.mipLevels > 1 && std::max(ci.extent.width, ci.extent.height) > 128) {
        ci.extent = mip(ci.extent, 1);
        ci.mipLevels--;
        n++;
    }
    return n;
}
void request(VkImage image, VkMemoryRequirements &req) {
    std::lock_guard<std::mutex> guard(lock);
    pendingImage = false;
    if (!compact || !images.count(image))
        return;
    auto &ci = images.at(image);
    if (!eligible(ci))
        return;
    pendingImage = true;
    if (!reduced.count(image))
        return;
    // Keep a complete, non-overlapping virtual footprint for host uploads.
    auto size = footprint(reduced.at(image).original, ci.format);
    req.size = std::max(req.size, (size + req.alignment - 1) & ~(req.alignment - 1));
}
VkResult reserve(const VkMemoryAllocateInfo &info, const VkAllocationCallbacks *a, VkDeviceMemory *out) {
    auto small = info;
    small.allocationSize = 4096;
    auto r = DEV(AllocateMemory)(active->device, &small, a, out);
    if (!r) {
        std::lock_guard<std::mutex> guard(lock);
        reservations[*out] = info.allocationSize;
    }
    return r;
}
bool materialize(VkBindImageMemoryInfo &b) {
    if (!reservations.count(b.memory))
        return true;
    if (!images.count(b.image) || b.pNext || backing.count(b.image))
        return fail("sparse_binding_shape");
    VkMemoryRequirements r;
    DEV(GetImageMemoryRequirements)(active->device, b.image, &r);
    auto size = reservations.at(b.memory);
    if (b.memoryOffset > size || r.size > size - b.memoryOffset)
        return fail("suballocation_range");
    VkDeviceMemory mem{};
    if (!allocate(r, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, mem))
        return fail("image_allocation", r.size);
    backing[b.image] = mem;
    b.memory = mem;
    b.memoryOffset = 0;
    return true;
}
bool clampRange(VkImage image, VkImageSubresourceRange &r) {
    if (!reduced.count(image))
        return true;
    auto n = images.at(image).mipLevels;
    if (r.baseMipLevel >= n)
        return false;
    r.levelCount = std::min(r.levelCount, n - r.baseMipLevel);
    return true;
}
void barriers(VkCommandBuffer cb, VkPipelineStageFlags from, VkPipelineStageFlags to, VkDependencyFlags flags,
              std::vector<VkImageMemoryBarrier> &out, uint32_t n, const VkImageMemoryBarrier *src) {
    std::lock_guard<std::mutex> guard(lock);
    for (uint32_t i = 0; i < n; i++) {
        auto b = src[i];
        if (!clampRange(b.image, b.subresourceRange))
            continue;
        if (initializeImage(cb, from, to, flags, b))
            continue;
        if (sawBatch && images.count(b.image) && eligible(images.at(b.image)) &&
            b.oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && b.newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
            if (initial[b.image]) {
                fail("duplicate_initial_layout");
                return;
            }
            initial[b.image] = true;
            // Complete this transition in the private upload command.
            continue;
        }
        out.push_back(b);
    }
}
bool copy(Stream &src, VkImage image, VkImageLayout layout, const VkBufferImageCopy &region) {
    if (!src.shadow || !src.mapped || !images.count(image) || !initial[image] || region.bufferRowLength ||
        region.bufferImageHeight || region.imageOffset.x || region.imageOffset.y || region.imageOffset.z ||
        region.imageSubresource.mipLevel || region.imageSubresource.layerCount != 1 ||
        layout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        return fail("stream_shape");
    auto ci = images.at(image);
    auto e = region.imageExtent;
    auto size = footprint(e, ci.format);
    auto expected = reduced.count(image) ? reduced.at(image).original : ci.extent;
    if (e.width != expected.width || e.height != expected.height || e.depth != 1 || size > scratchBytes ||
        size > src.bytes || region.bufferOffset > src.bytes - size)
        return fail("stream_size", size);
    auto d = active->device;
    VkQueue queue{};
    DEV(GetDeviceQueue)(d, family, 0, &queue);
    if (!queue || DEV(QueueWaitIdle)(queue))
        return fail("stream_wait");
    std::memcpy(src.mapped, src.shadow.get() + region.bufferOffset, size);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pi.queueFamilyIndex = family;
    if (DEV(CreateCommandPool)(d, &pi, nullptr, &cmdPool))
        return fail("stream_pool");
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = cmdPool;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb{};
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (DEV(AllocateCommandBuffers)(d, &ai, &cb) || DEV(BeginCommandBuffer)(cb, &begin))
        return fail("stream_record");
    VkImageMemoryBarrier tr{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    tr.srcQueueFamilyIndex = tr.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    tr.newLayout = layout;
    tr.image = image;
    tr.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, ci.mipLevels, 0, 1};
    tr.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    auto barrier = [&] {
        DEV(CmdPipelineBarrier)(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
                                0, nullptr, 0, nullptr, 1, &tr);
    };
    barrier();
    VkImage scratch{};
    VkDeviceMemory mem{};
    if (reduced.count(image)) {
        auto desc = ci;
        desc.extent = e;
        desc.mipLevels = 1;
        desc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        desc.queueFamilyIndexCount = 0;
        desc.pQueueFamilyIndices = nullptr;
        desc.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (DEV(CreateImage)(d, &desc, nullptr, &scratch))
            return fail("source_image");
        VkMemoryRequirements r;
        DEV(GetImageMemoryRequirements)(d, scratch, &r);
        if (!allocate(r, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, mem) ||
            DEV(BindImageMemory)(d, scratch, mem, 0))
            return fail("source_memory");
        tr.image = scratch;
        tr.subresourceRange.levelCount = 1;
        barrier();
    }
    auto c = region;
    c.bufferOffset = 0;
    DEV(CmdCopyBufferToImage)(cb, streamMemory.at(src.memory), tr.image, layout, 1, &c);
    if (scratch) {
        tr.oldLayout = layout;
        tr.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        tr.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        tr.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier();
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = c.imageSubresource;
        blit.srcOffsets[1] = {int32_t(e.width), int32_t(e.height), 1};
        blit.dstOffsets[1] = {int32_t(ci.extent.width), int32_t(ci.extent.height), 1};
        DEV(CmdBlitImage)(cb, scratch, tr.newLayout, image, layout, 1, &blit, VK_FILTER_LINEAR);
    }
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cb;
    if (DEV(EndCommandBuffer)(cb) || DEV(QueueSubmit)(queue, 1, &submit, VK_NULL_HANDLE) ||
        DEV(QueueWaitIdle)(queue))
        return fail("stream_submit");
    DEV(DestroyCommandPool)(d, cmdPool, nullptr);
    cmdPool = {};
    if (scratch) {
        DEV(DestroyImage)(d, scratch, nullptr);
        DEV(FreeMemory)(d, mem, nullptr);
    }
    initial.erase(image);
    copies++;
    return true;
}
