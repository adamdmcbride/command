// SPDX-License-Identifier: MIT
// Included inside PageDevice. A diagnostic presentation path for a 24-bit
// local X server without DRI3. Keep the original GPU swapchain and copy each
// finished image to the *caller's* drawable. No window lookup or input hooks.
struct Preview {
    PreviewTarget target{};
    VkSwapchainKHR chain{};
    VkExtent2D size{};
    std::vector<VkImage> images;
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    void *mapped{};
    VkCommandPool pool{};
    VkQueryPool timings{};
    std::vector<double> copies;
    // Single-queue readback waits for completion before the next use.
    // Pre-record one copy per image, with no per-frame pool reset.
    std::vector<VkCommandBuffer> commands;
    std::vector<xcb_void_cookie_t> cookies;
    bool batch = false;
#ifdef COMMAND_X11_SHM
    xcb_shm_seg_t segment{};
    xcb_gcontext_t gc{};
    uint32_t *shared=nullptr;
    size_t length=0;
#endif
    int16_t x = 0, y = 0;
    bool rgba = false, matched = false;
    unsigned frames = 0;
} preview;
unsigned previewFrames = 0, previewMatched = 0;
bool previewFailed = false;
bool previewError(const char *reason, int64_t code = 0) {
    if (!previewFailed) {
        record("preview_error=%s code=%lld", reason, (long long)code);
        previewFailed = true;
        ++failures;
    }
    // A diagnostic error must not block the application's synchronization.
    return false;
}

#ifdef COMMAND_X11_SHM
static bool checkedPreview(xcb_connection_t *x,xcb_void_cookie_t cookie) {
    auto *error=xcb_request_check(x,cookie);
    if(!error)return !xcb_connection_has_error(x);
    std::free(error);
    return false;
}
bool attachPreview(Preview &s) {
    auto *x=s.target.connection;
    auto *v=xcb_shm_query_version_reply(x,xcb_shm_query_version(x),nullptr);
    if(!v)return false;
    const bool capable=v->major_version>1 || (v->major_version==1 && v->minor_version>=2);
    std::free(v);
    if(!capable)return false;
    int fd=memfd_create("command-preview",MFD_CLOEXEC);
    if(fd<0)return false;
    size_t bytes=size_t(s.size.width)*s.size.height*4;
    if(ftruncate(fd,off_t(bytes))){::close(fd);return false;}
    auto *mapping=mmap(nullptr,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(mapping==MAP_FAILED){::close(fd);return false;}
    auto seg=xcb_generate_id(x);
    // XCB consumes the fd. Only the server gets a read-only attachment.
    if(!checkedPreview(x,xcb_shm_attach_fd_checked(x,seg,fd,1))){
        munmap(mapping,bytes);
        return false;
    }
    auto gc=xcb_generate_id(x);
    if(!checkedPreview(x,xcb_create_gc_checked(x,gc,s.target.window,0,nullptr))){
        checkedPreview(x,xcb_shm_detach_checked(x,seg));
        munmap(mapping,bytes);
        return false;
    }
    s.segment=seg;s.gc=gc;s.shared=static_cast<uint32_t*>(mapping);s.length=bytes;
    return true;
}
#endif

void releasePreview(VkDevice d) {

    auto &s = preview;
    if (s.chain)
        record("preview_close frames=%u", s.frames);
#ifdef COMMAND_X11_SHM
    if(s.shared){
        auto *x=s.target.connection;
        auto freeGC=xcb_free_gc_checked(x,s.gc);
        auto detach=xcb_shm_detach_checked(x,s.segment);
        bool ok=checkedPreview(x,freeGC);
        ok=checkedPreview(x,detach)&&ok;
        if(munmap(s.shared,s.length)||!ok)previewError("preview_shm_release");
        record("preview_shm_closed frames=%u",s.frames);
    }
#endif
    if (s.pool) DEV(DestroyCommandPool)(d, s.pool, nullptr);
    if (s.timings) {
        DEV(DestroyQueryPool)(d,s.timings,nullptr);
        if(!s.copies.empty()){
            auto &v=s.copies;
            double total=0;
            for(double ms:v)total+=ms;
            std::sort(v.begin(),v.end());
            record("detail_copy frames=%u mean_ms=%.6f p50_ms=%.6f p95_ms=%.6f",
                   unsigned(v.size()),total/v.size(),v[v.size()/2],v[(v.size()*95-1)/100]);
        }
    }
    if (s.mapped) DEV(UnmapMemory)(d, s.memory);
    if (s.buffer) DEV(DestroyBuffer)(d, s.buffer, nullptr);
    if (s.memory) DEV(FreeMemory)(d, s.memory, nullptr);
    s = {};
}

bool preparePreview(VkDevice d, const VkSwapchainCreateInfoKHR &ci, VkSwapchainKHR chain) {
    releasePreview(d);
    auto &s = preview;
    s.target = previewTarget;
    s.chain = chain;
    s.size = ci.imageExtent;
    s.rgba = ci.imageFormat == VK_FORMAT_R8G8B8A8_UNORM || ci.imageFormat == VK_FORMAT_R8G8B8A8_SRGB;
    if (!s.target.connection || !s.target.window || s.target.surface != ci.surface ||
        !s.size.width || !s.size.height || s.size.width > 4096 || s.size.height > 4096 ||
        !(ci.imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) || ci.imageArrayLayers != 1 ||
        (ci.flags & VK_SWAPCHAIN_CREATE_PROTECTED_BIT_KHR) ||
        (!s.rgba && ci.imageFormat != VK_FORMAT_B8G8R8A8_UNORM && ci.imageFormat != VK_FORMAT_B8G8R8A8_SRGB))
        return previewError("preview_format", ci.imageFormat);
    auto *x = s.target.connection;
    auto *geo = xcb_get_geometry_reply(x, xcb_get_geometry(x, s.target.window), nullptr);
    if (!geo) return previewError("preview_geometry");
    bool usable = geo->depth == 24 && geo->width && geo->height;
    s.matched = geo->width == s.size.width && geo->height == s.size.height;
    // A headless swapchain may briefly have a different extent during
    // startup or resize. Preserve pixel scale and let X clip to the drawable.
    s.x = int16_t((int(geo->width) - int(s.size.width)) / 2);
    s.y = int16_t((int(geo->height) - int(s.size.height)) / 2);
    record("preview_window w=%u h=%u depth=%u image=%ux%u format=%u", unsigned(geo->width),
           unsigned(geo->height), unsigned(geo->depth), s.size.width, s.size.height, unsigned(ci.imageFormat));
    std::free(geo);
    if (!usable) return previewError("preview_size");
    uint32_t n = 0;
    if (DEV(GetSwapchainImagesKHR)(d, chain, &n, nullptr) || !n) return previewError("preview_images");
    s.images.resize(n);
    if (DEV(GetSwapchainImagesKHR)(d, chain, &n, s.images.data())) return previewError("preview_images");
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = VkDeviceSize(s.size.width) * s.size.height * 4;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (DEV(CreateBuffer)(d, &bi, nullptr, &s.buffer)) return previewError("preview_buffer");
    VkMemoryRequirements mr{};
    DEV(GetBufferMemoryRequirements)(d, s.buffer, &mr);
    if (!allocate(mr, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, s.memory) ||
        DEV(BindBufferMemory)(d, s.buffer, s.memory, 0) ||
        DEV(MapMemory)(d, s.memory, 0, bi.size, 0, &s.mapped)) return previewError("preview_memory");
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.queueFamilyIndex = family;
    if (DEV(CreateCommandPool)(d, &pi, nullptr, &s.pool)) return previewError("preview_pool");
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = s.pool;
    ai.commandBufferCount = n;
    s.commands.resize(n);
    if(gpu_time::pool && gpu_time::detail){
        VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qp.queryType=VK_QUERY_TYPE_TIMESTAMP;
        qp.queryCount=2*n;
        if(DEV(CreateQueryPool)(d,&qp,nullptr,&s.timings))return previewError("preview_timer");
    }
    if (DEV(AllocateCommandBuffers)(d, &ai, s.commands.data())) return previewError("preview_command");
    for (uint32_t i = 0; i < n; ++i)
        if (!recordPreview(s, i)) return false;
#ifdef COMMAND_X11_SHM
    if(want("COMMAND_QUERY_PREVIEW_SHM") && s.matched){
        bool attached=attachPreview(s);
        record("preview_shm attached=%u size=%zu rgba=%u",unsigned(attached),s.length,unsigned(s.rgba));
    }
#endif
    s.batch = want("COMMAND_QUERY_PREVIEW_BATCH");
    record("preview_copies=%u batched=%u", n, unsigned(s.batch));
    return true;
}

bool recordPreview(Preview &s, uint32_t index) {
    auto cb = s.commands[index];
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (DEV(BeginCommandBuffer)(cb, &begin)) return previewError("preview_begin");
    if(s.timings){
        gpu_time::reset(cb,s.timings,2*index,2);
        gpu_time::stamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,s.timings,2*index);
    }
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.image = s.images[index];
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    DEV(CmdPipelineBarrier)(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            0, 0, nullptr, 0, nullptr, 1, &b);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {s.size.width, s.size.height, 1};
    DEV(CmdCopyImageToBuffer)(cb, b.image, b.newLayout, s.buffer, 1, &region);
    std::swap(b.oldLayout, b.newLayout);
    b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.dstAccessMask = 0;
    VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    DEV(CmdPipelineBarrier)(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                            0, 1, &host, 0, nullptr, 1, &b);
    if(s.timings)
        gpu_time::stamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,s.timings,2*index+1);
    if (DEV(EndCommandBuffer)(cb)) return previewError("preview_end");
    return true;
}

// All producers must be on the presenting queue. Preserve the original
// presentation waits. Each copy completes before the actual present call.
bool displayPreview(VkQueue q, const VkPresentInfoKHR &info) {
    auto &s = preview;
    auto d = active->device;
    if (info.swapchainCount != 1 || info.pSwapchains[0] != s.chain ||
        info.pImageIndices[0] >= s.images.size()) return previewError("preview_chain");
    VkQueue expected{};
    DEV(GetDeviceQueue)(d, family, 0, &expected);
    if (!expected || q != expected) return previewError("preview_queue");
    if (meter) copyStart = Clock::now();
    auto cb = s.commands[info.pImageIndices[0]];
    VkSubmitInfo send{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    send.commandBufferCount = 1;
    send.pCommandBuffers = &cb;
    if (DEV(QueueSubmit)(q, 1, &send, VK_NULL_HANDLE) || DEV(QueueWaitIdle)(q))
        return previewError("preview_copy");
    if (meter) copyEnd = Clock::now();
    if(s.timings && presents.load()>=64 && dispatches.load()!=lastDispatch){
        uint64_t ticks[2]{};
        if(DEV(GetQueryPoolResults)(d,s.timings,2*info.pImageIndices[0],2,sizeof(ticks),
                                    ticks,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT))
            return previewError("preview_ticks");
        s.copies.push_back(double((ticks[1]-ticks[0])&gpu_time::mask)*gpu_time::period/1e6);
    }

    auto *x = s.target.connection;
    auto *pixels = static_cast<uint8_t *>(s.mapped);
#ifdef COMMAND_X11_SHM
    if(s.shared){
        preview_pixels::copy(s.shared,static_cast<const uint32_t*>(s.mapped),s.length/4,s.rgba);
        // A checked round trip finishes the server read before this one
        // segment can be reused. The application keeps its presentation waits.
        auto put=xcb_shm_put_image_checked(x,s.target.window,s.gc,s.size.width,s.size.height,0,0,
             s.size.width,s.size.height,s.x,s.y,24,XCB_IMAGE_FORMAT_Z_PIXMAP,0,s.segment,0);
        if(!checkedPreview(x,put))return previewError("preview_shm_put");
    }else
#endif
    if(!putPreview(s,x,pixels))return false;
    ++previewFrames;
    if (s.matched) ++previewMatched;
    if (++s.frames == 1 || s.frames % 64 == 0) record("preview frames=%u", s.frames);
    return true;
}

bool putPreview(Preview &s,xcb_connection_t *x,uint8_t *pixels) {
    uint32_t pitch = 4 * s.size.width;
    if (s.rgba)
        for (uint32_t i = 0; i < pitch * s.size.height; i += 4) std::swap(pixels[i], pixels[i + 2]);
    auto gc = xcb_generate_id(x);
    auto checked = [&](xcb_void_cookie_t cookie) {
        auto *error = xcb_request_check(x, cookie);
        if (!error) return xcb_connection_has_error(x) == 0;
        std::free(error);
        return false;
    };
    // All requests stay checked. Queue them in order before waiting so
    // the first check can cover the entire sequence in one round trip.
    s.cookies.clear();
    auto enqueue = [&](xcb_void_cookie_t cookie) {
        if (!s.batch) return checked(cookie);
        s.cookies.push_back(cookie);
        return true;
    };
    if (!enqueue(xcb_create_gc_checked(x, gc, s.target.window, 0, nullptr))) return previewError("preview_gc");
    const uint32_t words = xcb_get_maximum_request_length(x);
    const uint32_t rows = words > 16 ? std::min(1u << 26, words - 16) * 4 / pitch : 0;
    if (!rows) {
        xcb_free_gc(x, gc);
        for (auto cookie : s.cookies) checked(cookie);
        return previewError("preview_row");
    }
    bool ok = true;
    for (uint32_t y = 0; y < s.size.height && ok; y += rows) {
        uint32_t h = std::min(rows, s.size.height - y);
        ok = enqueue(xcb_put_image_checked(x, XCB_IMAGE_FORMAT_Z_PIXMAP, s.target.window, gc,
                                           s.size.width, h, s.x, int16_t(int(y) + s.y), 0, 24, h * pitch, pixels + pitch * y));
    }
    if (!enqueue(xcb_free_gc_checked(x, gc))) ok = false;
    for (auto cookie : s.cookies)
        if (!checked(cookie)) ok = false;
    if (!ok) return previewError("preview_present");
    return true;
}
