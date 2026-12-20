// SPDX-License-Identifier: MIT
// Private descriptor translation experiment. This profile assumes immutable,
// fully populated sampled arrays between uploads and one graphics queue.
thread_local bool pendingImage = false;
struct PageDevice {
    using Info = VkDescriptorImageInfo;
    static constexpr auto textures = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    static constexpr auto buffers = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    static constexpr auto outputImage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    // One immutable bank may feed several sets. Include every view in layer
    // order. A newly created view receives a new serial even on handle reuse.
    using BankKey = std::vector<uint64_t>;
    struct Field {
        VkDescriptorType type;
        uint32_t count;
        uint64_t *table{};
        std::vector<Info> views;
        std::map<uint32_t, VkDescriptorSet> slices;
        bool dirty{};
        std::vector<BankKey> resident;
    };
    using Layout = std::map<uint32_t, Field>;
    struct Set {
        VkDescriptorSetLayout layout;
        Layout fields;
    };
    struct Bound {
        VkPipelineLayout layout;
        uint32_t index;
        VkDescriptorSet set;
    };
    struct Bank {
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView view{};
        unsigned users{};
    };
    struct Table {
        VkBuffer buf{};
        VkDeviceMemory memory{};
    };
    // Single-queue profile only. Leave benchmark runs uncapped unless
    // the operator explicitly requests a minimum interval between frames.
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous{};
    unsigned period = [] {
        const char *s = std::getenv("COMMAND_QUERY_FRAME_PERIOD_MS");
        if (!s || !*s)
            return 0u;
        char *end = nullptr;
        unsigned long value = std::strtoul(s, &end, 10);
        return *end || value > 1000 ? 0u : unsigned(value);
    }();
    bool adaptive = want("COMMAND_QUERY_ADAPTIVE");
    bool ramp = adaptive && want("COMMAND_QUERY_RAMP");
#ifdef COMMAND_X11_PREVIEW
    // One wall-clock timeline per presentation. Store the rows until
    // shutdown so collecting them never opens files on the frame path.
    struct FrameCost {
        uint64_t queries;
        int64_t beforeCopy, gpuWait, desktop, sleep;
        unsigned target;
    };
    bool meter = want("COMMAND_QUERY_FRAME_COST");
    std::vector<FrameCost> frameCosts;
    Clock::time_point copyStart{}, copyEnd{};
    uint64_t lastDispatch = 0;
#ifdef COMMAND_X11_SHM
    // Keep the original application's swapchain and WSI synchronization.
    // The opt-in clock controls admission of the next frame, after success.
    using NativeRate = uint32_t (*)();
    NativeRate nativeRate = adaptive && !ramp && period == 1 &&
        !want("COMMAND_QUERY_HEADLESS") && want("COMMAND_QUERY_NATIVE_PACING") &&
        want("COMMAND_QUERY_GRAPH_PACING") ? reinterpret_cast<NativeRate>(
            dlsym(RTLD_DEFAULT, "command_studio_present_hz_v1")) : nullptr;
    command_pacing::NativePhase nativePhase;
    struct NativeReturn { int64_t ns, cpu; uint32_t hz; };
    std::vector<NativeReturn> nativeReturns;
    unsigned nativeFrames = 0, nativeOwned = 0;
#endif
#endif
    int pacingFd = adaptive ? command_pacing::descriptor() : -1;
    unsigned lastPeriod = 0;
    uint64_t intervals = 0, scheduled = 0;
    bool pacingError = false;
    unsigned frameDelay() {
        unsigned delay = period;
        if (adaptive) {
            unsigned extra = 0;
            if (!period || !command_pacing::readDelay(pacingFd, extra, ramp)) {
                if (!pacingError) {
                    record("pacing_error=missing_supervisor");
                    ++failures;
                    pacingError = true;
                }
            }
            delay = pacingError ? 1000u : period + extra;
            if (previous != Clock::time_point{} && delay != lastPeriod) {
                record("pace interval=%llu period_ms=%u", (unsigned long long)intervals, delay);
                lastPeriod = delay;
            }
        }
        return delay;
    }
    struct PostWait {
        unsigned delay = 0;
        Clock::duration slept{}, beforeFence{};
    };
    void pace(const PostWait &post, bool single = true) {
        if (!period && !adaptive)
            return;
        const auto delay = post.delay ? post.delay : frameDelay();
        bool handled = post.delay != 0;
#ifdef COMMAND_X11_SHM
        if (nativeRate && !handled) {
            auto ns = [](Clock::time_point t) {
                return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
            };
            const auto now = Clock::now();
            const uint32_t hz = single ? nativeRate() : 0;
            const auto release = nativePhase.releaseAt(ns(now), hz, delay, ns(previous));
            ++nativeFrames;
            if (meter && nativeReturns.size() < 8192) {
                timespec cpu{};
                const auto used = clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu) == 0
                    ? cpu.tv_sec * 1000000000LL + cpu.tv_nsec : -1LL;
                nativeReturns.push_back({ns(now), used, hz});
            }
            if (release) {
                ++nativeOwned;
                if (release > ns(now))
                    std::this_thread::sleep_until(now + std::chrono::nanoseconds(release - ns(now)));
                handled = true;
            }
        }
#else
        (void)single;
#endif
#ifdef COMMAND_X11_PREVIEW
        const auto ready = meter ? Clock::now() : Clock::time_point{};
#endif
        if (previous == Clock::time_point{}) {
            record("frame_period_ms=%u", period);
            if (ramp) {
                command_pacing::Controller initial(true);
                record("pace_ramp initial_ms=%u ceiling_ms=%u", initial.extra, initial.ceiling());
            }
        } else {
            if (!handled)
                std::this_thread::sleep_until(previous + std::chrono::milliseconds(delay));
            if (adaptive) {
                ++intervals;
                scheduled += delay;
            }
        }
        const auto finish = Clock::now();
#ifdef COMMAND_X11_PREVIEW
        if (meter) {
            const auto count = dispatches.load();
            if (previous != Clock::time_point{} && frameCosts.size() < 4096 &&
                copyStart >= previous && copyEnd >= copyStart && ready >= copyEnd) {
                auto us = [](Clock::duration dt) {
                    return std::chrono::duration_cast<std::chrono::microseconds>(dt).count();
                };
                frameCosts.push_back({count - lastDispatch, us(copyStart - previous),
                                      us(copyEnd - copyStart - post.beforeFence), us(ready - copyEnd - post.slept),
                                      us(finish - ready + post.slept + post.beforeFence), delay});
            }
            lastDispatch = count;
        }
#endif
        previous = finish;
    }
    uint32_t groupWidth{}, maxGroups{};
    std::unordered_set<VkShaderModule> arithmeticModules;
    // Only single-entry kernels with a fixed X dimension and explicit
    // arithmetic collectives qualify. Respect caller-selected stage flags.
    bool fullGroup(const VkShaderModuleCreateInfo &ci) const {
        if (!groupWidth) return false;
        unsigned entries = 0;
        bool arithmetic = false, fits = false;
        auto w = ci.pCode;
        size_t n = ci.codeSize / 4;
        for (size_t i = 5; i < n;) {
            uint32_t len = w[i] >> 16, op = w[i] & 65535;
            if (!len || len > n - i) return false;
            if (op == SpvOpEntryPoint) ++entries;
            if (op == SpvOpCapability && len == 2 && w[i+1] == SpvCapabilityGroupNonUniformArithmetic)
                arithmetic = true;
            if (op == SpvOpExecutionMode && len == 6 && w[i+2] == SpvExecutionModeLocalSize) {
                uint64_t count = uint64_t(w[i+3]) * w[i+4] * w[i+5];
                fits = w[i+3] % groupWidth == 0 && count > 0 && count / groupWidth <= maxGroups;
            }
            i += len;
        }
        return entries == 1 && arithmetic && fits;
    }
    // Opt-in for GPU-only intermediate images in the private single-queue
    // profile. Account for the wider allocation from creation through view
    // binding. A raw buffer copy would have a different byte footprint.
    bool wideStorage = want("COMMAND_QUERY_WIDE_STORAGE");
    std::unordered_set<VkImage> widened;
    std::mutex lock;
    std::map<VkImage, VkImageCreateInfo> images;
#include "page_stream.h"
    std::map<VkImageView, VkImageViewCreateInfo> views;
    std::map<VkSampler, uint32_t> modes;
    std::map<VkDescriptorSetLayout, Layout> layouts;
    std::map<VkDescriptorSet, Set> sets;
    std::map<VkCommandBuffer, Bound> bound;
    std::map<BankKey, Bank> banks;
    std::map<VkImageView, uint64_t> serial;
    uint64_t nextSerial{};
    void releaseBank(VkDevice d, Bank &b) {
        DEV(DestroyImageView)(d, b.view, nullptr);
        DEV(DestroyImage)(d, b.image, nullptr);
        DEV(FreeMemory)(d, b.memory, nullptr);
    }
    void retire(VkDevice d, Field &f) {
        for (auto &key : f.resident) {
            auto it = banks.find(key);
            if (it != banks.end() && !--it->second.users) {
                releaseBank(d, it->second);
                banks.erase(it);
            }
        }
        f.resident.clear();
    }
    std::vector<Table> tables;
    VkDescriptorPool pool{};
    VkCommandPool cmdPool{};
    uint32_t family = ~0u;
    std::atomic<bool> bad{false};
    bool fail(const char *what, int64_t code = 0) {
        if (!bad.exchange(true)) {
            record("page_error=%s code=%lld", what, (long long)code);
            ++failures;
        }
        return false;
    }
    bool allocate(VkMemoryRequirements mr, VkMemoryPropertyFlags need, VkDeviceMemory &mem) {
        VkPhysicalDeviceMemoryProperties props;
        INST(GetPhysicalDeviceMemoryProperties)(active->card, &props);
        for (uint32_t i = 0; i < props.memoryTypeCount; i++)
            if ((mr.memoryTypeBits & (1u << i)) && (props.memoryTypes[i].propertyFlags & need) == need) {
                VkMemoryAllocateInfo ci{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                ci.allocationSize = mr.size;
                ci.memoryTypeIndex = i;
                return DEV(AllocateMemory)(active->device, &ci, nullptr, &mem) == VK_SUCCESS;
            }
        return false;
    }
#ifdef COMMAND_X11_PREVIEW
#include "x11_preview.h"
#endif
    void writeImages(VkDescriptorSet set, uint32_t binding, VkDescriptorType type, uint32_t n,
                     const Info *data) {
        VkWriteDescriptorSet v{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        v.dstSet = set;
        v.dstBinding = binding;
        v.descriptorType = type;
        v.descriptorCount = n;
        v.pImageInfo = data;
        DEV(UpdateDescriptorSets)(active->device, 1, &v, 0, nullptr);
    }
    bool bindTable(VkDescriptorSet set, uint32_t binding, Field &f) {
        auto d = active->device;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size = 8ull * f.count;
        ci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        tables.emplace_back();
        auto &t = tables.back();
        if (DEV(CreateBuffer)(d, &ci, nullptr, &t.buf))
            return fail("table_buffer");
        VkMemoryRequirements mr;
        DEV(GetBufferMemoryRequirements)(d, t.buf, &mr);
        void *ptr = nullptr;
        if (!allocate(mr, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      t.memory) ||
            DEV(BindBufferMemory)(d, t.buf, t.memory, 0) || DEV(MapMemory)(d, t.memory, 0, ci.size, 0, &ptr))
            return fail("map_table");
        std::memset(ptr, 0, ci.size);
        f.table = static_cast<uint64_t *>(ptr);
        VkDescriptorBufferInfo data{t.buf, 0, ci.size};
        VkWriteDescriptorSet v{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        v.dstSet = set;
        v.dstBinding = binding;
        v.descriptorType = buffers;
        v.descriptorCount = 1;
        v.pBufferInfo = &data;
        DEV(UpdateDescriptorSets)(d, 1, &v, 0, nullptr);
        return true;
    }
    bool remap(std::vector<VkDescriptorSetLayoutBinding> &b, Layout &fields) {
        using namespace page_layout;
        std::vector<VkDescriptorSetLayoutBinding> extra;
        VkShaderStageFlags scalar = 0;
        for (auto &v : b) {
            auto n = v.descriptorCount, k = v.binding;
            if (k >= indexBase)
                return false;
            if (v.descriptorType == textures && n == 1)
                scalar |= v.stageFlags;
            if (!((v.descriptorType == textures && n > 128) ||
                  ((v.descriptorType == outputImage || v.descriptorType == buffers) && n > 64)))
                continue;
            if (n > maxIndex || v.pImmutableSamplers || (v.descriptorType == outputImage && b.size() != 1))
                return false;
            fields.emplace(k, Field{v.descriptorType, n});
            if (v.descriptorType == textures)
                extra.push_back({k + indexBase, buffers, 1, v.stageFlags, nullptr});
            v.descriptorCount = v.descriptorType == textures ? slots : 1;
            record("paged type=%u binding=%u count=%u slots=%u", v.descriptorType, k, n, v.descriptorCount);
        }
        if (scalar) {
            extra.push_back({reductions, buffers, 1, scalar, nullptr});
            fields.emplace(reductions, Field{buffers, indexBase});
        }
        b.insert(b.end(), extra.begin(), extra.end());
        return true;
    }
    bool setup(VkDescriptorSet set, VkDescriptorSetLayout layout) {
        std::lock_guard<std::mutex> guard(lock);
        if (auto old = sets.find(set); old != sets.end()) {
            for (auto &[k, f] : old->second.fields)
                retire(active->device, f);
            sets.erase(old);
        }
        if (!layouts.count(layout) || layouts[layout].empty())
            return true;
        auto &s = sets[set];
        s = {layout, layouts[layout]};
        for (auto &[k, f] : s.fields) {
            if (f.type != buffers)
                f.views.resize(f.count);
            if (f.type != outputImage &&
                !bindTable(set, f.type == textures ? k + page_layout::indexBase : k, f))
                return false;
        }
        return true;
    }
    void update(uint32_t n, const VkWriteDescriptorSet *src, uint32_t copies,
                const VkCopyDescriptorSet *copy) {
        std::lock_guard<std::mutex> guard(lock);
        if (bad)
            return;
        for (uint32_t i = 0; i < copies; i++)
            if (sets.count(copy[i].srcSet) || sets.count(copy[i].dstSet)) {
                fail("copy_descriptors");
                return;
            }
        std::vector<VkWriteDescriptorSet> passthrough;
        for (uint32_t j = 0; j < n; j++) {
            const auto &v = src[j];
            auto it = sets.find(v.dstSet);
            if (it == sets.end()) {
                passthrough.push_back(v);
                continue;
            }
            auto &fields = it->second.fields;
            if (!fields.count(v.dstBinding)) {
                if (v.descriptorType == textures && fields.count(page_layout::reductions)) {
                    auto &m = fields.at(page_layout::reductions);
                    if (v.dstBinding < m.count)
                        m.table[v.dstBinding] = modes[v.pImageInfo[0].sampler];
                }
                passthrough.push_back(v);
                continue;
            }
            auto &f = fields.at(v.dstBinding);
            if (f.type != v.descriptorType || v.dstArrayElement > f.count ||
                v.descriptorCount > f.count - v.dstArrayElement) {
                fail("descriptor_range");
                return;
            }
            for (uint32_t i = 0; i < v.descriptorCount; i++) {
                auto index = v.dstArrayElement + i;
                if (f.type == buffers) {
                    VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
                    info.buffer = v.pBufferInfo[i].buffer;
                    auto addr = addressOf(active->device, info);
                    if (!addr) {
                        fail("null_address", index);
                        return;
                    }
                    f.table[index] = addr + v.pBufferInfo[i].offset;
                } else {
                    auto &old = f.views[index];
                    auto next = v.pImageInfo[i];
                    if (old.imageView != next.imageView || old.sampler != next.sampler ||
                        old.imageLayout != next.imageLayout) {
                        old = next;
                        f.dirty = true;
                        f.slices.erase(index);
                    }
                }
            }
        }
        if (!passthrough.empty() || copies)
            DEV(UpdateDescriptorSets)(active->device, uint32_t(passthrough.size()), passthrough.data(),
                                      copies, copy);
    }
    void select(VkCommandBuffer cb, VkPipelineLayout layout, uint32_t index) {
        std::lock_guard<std::mutex> guard(lock);
        if (bad || !bound.count(cb) || bound.at(cb).layout != layout)
            return;
        auto b = bound.at(cb);
        auto d = active->device;
        auto &s = sets.at(b.set);
        auto &[binding, f] = *s.fields.begin();
        if (index >= f.count || !f.views[index].imageView) {
            fail("storage_index", index);
            return;
        }
        if (!pool) {
            VkDescriptorPoolSize cap{outputImage, page_layout::maxIndex};
            VkDescriptorPoolCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            ci.maxSets = cap.descriptorCount;
            ci.poolSizeCount = 1;
            ci.pPoolSizes = &cap;
            if (DEV(CreateDescriptorPool)(d, &ci, nullptr, &pool)) {
                fail("slice_pool");
                return;
            }
        }
        auto view = f.views[index].imageView;
        if (views.count(view) && reduced.count(views.at(view).image))
            shrink[cb] = reduced.at(views.at(view).image).drop;
        else
            shrink.erase(cb);
        auto &slice = f.slices[index];
        if (!slice) {
            VkDescriptorSetAllocateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ci.descriptorPool = pool;
            ci.descriptorSetCount = 1;
            ci.pSetLayouts = &s.layout;
            if (DEV(AllocateDescriptorSets)(d, &ci, &slice)) {
                fail("slice_set");
                return;
            }
            writeImages(slice, binding, outputImage, 1, &f.views[index]);
        }
        DEV(CmdBindDescriptorSets)(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, b.index, 1, &slice, 0,
                                   nullptr);
    }
    // Group only identical sampling footprints. Preserve each source mip,
    // format, swizzle and sampler. No resampling or atlas edge padding.
    bool upload(VkDescriptorSet set, uint32_t binding, Field &f) {
        using Key = std::tuple<VkSampler, VkFormat, uint32_t, uint32_t, uint32_t, VkComponentSwizzle,
                               VkComponentSwizzle, VkComponentSwizzle, VkComponentSwizzle>;
        std::map<Key, std::map<VkImageView, std::vector<uint32_t>>> groups;
        for (uint32_t i = 0; i < f.count; i++) {
            auto x = f.views[i];
            if (!x.imageView)
                continue;
            if (!views.count(x.imageView))
                return fail("unknown_view", i);
            auto &v = views.at(x.imageView);
            if (!images.count(v.image))
                return fail("unknown_image", i);
            auto &src = images.at(v.image);
            auto &r = v.subresourceRange;
            auto c = v.components;
            if (v.viewType != VK_IMAGE_VIEW_TYPE_2D || r.baseMipLevel != 0 || r.baseArrayLayer != 0 ||
                r.aspectMask != VK_IMAGE_ASPECT_COLOR_BIT || src.samples != VK_SAMPLE_COUNT_1_BIT ||
                (x.imageLayout != VK_IMAGE_LAYOUT_GENERAL &&
                 x.imageLayout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
                return fail("unsupported_texture", i);
            auto levels = std::min(r.levelCount, src.mipLevels);
            groups[{x.sampler, v.format, src.extent.width, src.extent.height, levels, c.r, c.g, c.b, c.a}]
                  [x.imageView]
                      .push_back(i);
        }
        record("upload_begin groups=%zu binding=%u", groups.size(), binding);
        if (groups.empty() || groups.size() > page_layout::slots)
            return fail("texture_groups", groups.size());
        auto d = active->device;
        VkQueue queue{};
        DEV(GetDeviceQueue)(d, family, 0, &queue);
        if (!queue || DEV(QueueWaitIdle)(queue))
            return fail("upload_queue");
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = family;
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        if (DEV(CreateCommandPool)(d, &pi, nullptr, &cmdPool))
            return fail("upload_pool");
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = cmdPool;
        ai.commandBufferCount = 1;
        VkCommandBuffer cb{};
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (DEV(AllocateCommandBuffers)(d, &ai, &cb) || DEV(BeginCommandBuffer)(cb, &bi))
            return fail("upload_command_buffer");
        std::array<Info, page_layout::slots> slots{};
        // Updating an immutable set invalidates old command buffers using
        // that set. Previous submissions have completed at the idle above.
        retire(d, f);
        uint32_t page = 0, num = 0, reused = 0;
        for (auto &[key, batch] : groups) {
            auto [sampler, fmt, width, height, levels, r, g, b, a] = key;
            const auto count = uint32_t(batch.size());
            if (count > 2048)
                return fail("array_layers", count);
            BankKey keyViews;
            for (auto &[view, indices] : batch)
                keyViews.push_back(serial.at(view));
            auto &bank = banks[keyViews];
            f.resident.push_back(std::move(keyViews));
            if (bank.users++) {
                uint32_t layer = 0;
                for (auto &[view, indices] : batch) {
                    for (auto i : indices)
                        f.table[i] = page | (uint64_t(layer) << 32);
                    layer++;
                    num++;
                }
                slots[page++] = {sampler, bank.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                reused++;
                continue;
            }
            VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            ci.imageType = VK_IMAGE_TYPE_2D;
            ci.format = fmt;
            ci.extent = {width, height, 1};
            ci.mipLevels = levels;
            ci.arrayLayers = count;
            ci.samples = VK_SAMPLE_COUNT_1_BIT;
            ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            if (auto rc = DEV(CreateImage)(d, &ci, nullptr, &bank.image))
                return fail("array_image", rc);
            VkMemoryRequirements mr;
            DEV(GetImageMemoryRequirements)(d, bank.image, &mr);
            if (!allocate(mr, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, bank.memory) ||
                DEV(BindImageMemory)(d, bank.image, bank.memory, 0))
                return fail("array_memory", mr.size);
            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = bank.image;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            vi.format = fmt;
            vi.components = {r, g, b, a};
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, count};
            if (auto rc = DEV(CreateImageView)(d, &vi, nullptr, &bank.view))
                return fail("array_view", rc);
            slots[page] = {sampler, bank.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkImageMemoryBarrier dst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            dst.dstQueueFamilyIndex = dst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            dst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            dst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            dst.image = bank.image;
            dst.subresourceRange = vi.subresourceRange;
            auto barrier = [&](VkImageMemoryBarrier &v) {
                DEV(CmdPipelineBarrier)(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &v);
            };
            barrier(dst);
            uint32_t layer = 0;
            for (auto &[view, indices] : batch) {
                auto src = views.at(view).image;
                auto layout = f.views[indices.front()].imageLayout;
                auto source = dst;
                source.image = src;
                source.subresourceRange.layerCount = 1;
                source.oldLayout = layout;
                source.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                source.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
                source.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                barrier(source);
                std::vector<VkImageCopy> regions(levels);
                for (uint32_t i = 0; i < levels; i++) {
                    regions[i].srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
                    regions[i].dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, layer, 1};
                    regions[i].extent = {std::max(1u, width >> i), std::max(1u, height >> i), 1};
                }
                DEV(CmdCopyImage)(cb, src, source.newLayout, bank.image, dst.newLayout, levels,
                                  regions.data());
                std::swap(source.newLayout, source.oldLayout);
                source.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                source.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
                barrier(source);
                for (auto i : indices)
                    f.table[i] = page | (uint64_t(layer) << 32);
                layer++;
                num++;
            }
            dst.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            dst.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            dst.oldLayout = dst.newLayout;
            dst.newLayout = slots[page++].imageLayout;
            barrier(dst);
        }
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cb;
        if (DEV(EndCommandBuffer)(cb) || DEV(QueueSubmit)(queue, 1, &submit, VK_NULL_HANDLE) ||
            DEV(QueueWaitIdle)(queue))
            return fail("upload_submit");
        DEV(DestroyCommandPool)(d, cmdPool, nullptr);
        cmdPool = {};
        for (uint32_t i = page; i < slots.size(); i++)
            slots[i] = slots.front();
        writeImages(set, binding, textures, uint32_t(slots.size()), slots.data());
        record("upload_complete descriptors=%u textures=%u pages=%u shared=%u", f.count, num, page, reused);
        f.dirty = false;
        return true;
    }
    void bind(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout layout, uint32_t first,
              uint32_t n, const VkDescriptorSet *list) {
        std::lock_guard<std::mutex> guard(lock);
        if (bad)
            return;
        for (uint32_t i = 0; i < n; i++) {
            if (point == VK_PIPELINE_BIND_POINT_COMPUTE && bound.count(cb) && bound.at(cb).index == first + i)
                bound.erase(cb);
            if (!sets.count(list[i]))
                continue;
            for (auto &[k, f] : sets.at(list[i]).fields) {
                if (f.type == outputImage && point == VK_PIPELINE_BIND_POINT_COMPUTE)
                    bound[cb] = {layout, first + i, list[i]};
                if (f.type == textures && f.dirty && !upload(list[i], k, f))
                    return;
            }
        }
    }
    void close(VkDevice d) {
#ifdef COMMAND_X11_PREVIEW
        const bool reportPreview = preview.chain || previewFrames;
        releasePreview(d);
        if (reportPreview)
            record("preview_total frames=%u matched=%u", previewFrames, previewMatched);
#ifdef COMMAND_X11_SHM
        if (earlyCopy)
            record("preview_overlapped_copies=%llu", (unsigned long long)overlappedCopies);
        if (sleepBeforeFence)
            record("preview_fence_sleeps=%llu", (unsigned long long)fenceSleeps);
        if (nativeRate) {
            record("native_total frames=%u owned=%u", nativeFrames, nativeOwned);
            unsigned n = 0;
            for (const auto &sample : nativeReturns)
                record("native_return n=%u ns=%lld cpu_ns=%lld hz=%u", ++n, (long long)sample.ns,
                       (long long)sample.cpu, sample.hz);
        }
#endif
        if (meter) {
            unsigned frame = 0;
            for (const auto &cost : frameCosts)
                record("frame_cost n=%u queries=%llu before_us=%lld gpu_wait_us=%lld desktop_us=%lld sleep_us=%lld target_ms=%u",
                       ++frame, (unsigned long long)cost.queries, (long long)cost.beforeCopy,
                       (long long)cost.gpuWait, (long long)cost.desktop, (long long)cost.sleep, cost.target);
        }
#endif
        DEV(DeviceWaitIdle)(d);
        if (cmdPool)
            DEV(DestroyCommandPool)(d, cmdPool, nullptr);
        if (pool)
            DEV(DestroyDescriptorPool)(d, pool, nullptr);
        for (auto &[key, b] : banks)
            releaseBank(d, b);
        for (auto &t : tables) {
            DEV(DestroyBuffer)(d, t.buf, nullptr);
            DEV(FreeMemory)(d, t.memory, nullptr);
        }
        if (initialize)
            record("initialized_color_ranges=%u", cleared);
        if (adaptive)
            record("pace_end intervals=%llu scheduled_ms=%llu", (unsigned long long)intervals,
                   (unsigned long long)scheduled);
        record("page_close tables=%zu pages=%zu error=%d", tables.size(), banks.size(), int(bad.load()));
    }
};
PROC(CreateImage)(VkDevice d, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a, VkImage *out)
    ->VkResult {
    DeviceScope scope(lookup(d));
    auto copy = *ci;
    if (active->pages && ci->imageType == VK_IMAGE_TYPE_2D && (ci->usage & VK_IMAGE_USAGE_SAMPLED_BIT) &&
        !(ci->usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT))
        copy.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    constexpr auto uses = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                          VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (active->pages && active->pages->wideStorage && !ci->pNext && !ci->flags &&
        ci->imageType == VK_IMAGE_TYPE_2D && ci->format == VK_FORMAT_R16_SFLOAT && ci->usage == uses &&
        ci->mipLevels == 1 && ci->arrayLayers == 1 && ci->tiling == VK_IMAGE_TILING_OPTIMAL &&
        ci->initialLayout == VK_IMAGE_LAYOUT_UNDEFINED && ci->samples == VK_SAMPLE_COUNT_1_BIT &&
        ci->sharingMode == VK_SHARING_MODE_EXCLUSIVE)
        copy.format = VK_FORMAT_R32_SFLOAT;
    uint32_t drop = 0;
    if (active->pages && active->pages->compact && PageDevice::eligible(*ci))
        drop = PageDevice::resize(copy);
    auto r = DEV(CreateImage)(d, &copy, a, out);
    if (!r && active->pages) {
        std::lock_guard<std::mutex> guard(active->pages->lock);
        active->pages->images[*out] = copy;
        if (copy.format != ci->format) {
            active->pages->widened.insert(*out);
            record("widen_storage %u %u", ci->extent.width, ci->extent.height);
        }
        if (drop)
            active->pages->reduced[*out] = {ci->extent, ci->mipLevels, drop};
    }
    return r;
}
PROC(CreateImageView)(VkDevice d, const VkImageViewCreateInfo *ci, const VkAllocationCallbacks *a,
                      VkImageView *out)
    ->VkResult {
    DeviceScope scope(lookup(d));
    auto copy = *ci;
    if (active->pages) {
        std::lock_guard<std::mutex> g(active->pages->lock);
        if (active->pages->widened.count(ci->image)) {
            if (ci->format != VK_FORMAT_R16_SFLOAT)
                return VK_ERROR_FORMAT_NOT_SUPPORTED;
            copy.format = VK_FORMAT_R32_SFLOAT;
        }
        if (!active->pages->clampRange(ci->image, copy.subresourceRange))
            return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    auto r = DEV(CreateImageView)(d, &copy, a, out);
    if (!r && active->pages) {
        std::lock_guard<std::mutex> guard(active->pages->lock);
        active->pages->views[*out] = copy;
        active->pages->serial[*out] = ++active->pages->nextSerial;
    }
    return r;
}
PROC(CreateSampler)(VkDevice d, const VkSamplerCreateInfo *ci, const VkAllocationCallbacks *a, VkSampler *out)
    ->VkResult {
    DeviceScope scope(lookup(d));
    auto copy = *ci;
    uint32_t mode = 0;
    if (active->pages) {
        auto p = chain<const VkSamplerReductionModeCreateInfo>(
            ci->pNext, VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO);
        if (p) {
            if (ci->pNext != p)
                return VK_ERROR_FEATURE_NOT_PRESENT;
            copy.pNext = p->pNext;
            mode = p->reductionMode;
            if (mode)
                record("reduction_sampler mode=%u filter=%u mip=%g", mode, ci->minFilter, ci->maxLod);
        }
    }
    auto r = DEV(CreateSampler)(d, &copy, a, out);
    if (!r && active->pages) {
        std::lock_guard<std::mutex> guard(active->pages->lock);
        active->pages->modes[*out] = mode;
    }
    return r;
}
PROC(CmdBindDescriptorSets)(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout layout,
                            uint32_t first, uint32_t n, const VkDescriptorSet *list, uint32_t no,
                            const uint32_t *offsets)
    ->void {
    DeviceScope scope(lookup(cb));
    if (active->pages)
        active->pages->bind(cb, point, layout, first, n, list);
    DEV(CmdBindDescriptorSets)(cb, point, layout, first, n, list, no, offsets);
}

PROC(GetImageMemoryRequirements)(VkDevice d, VkImage image, VkMemoryRequirements *r)->void {
    DeviceScope scope(lookup(d));
    DEV(GetImageMemoryRequirements)(d, image, r);
    if (active->pages)
        active->pages->request(image, *r);
}
PROC(BindImageMemory)(VkDevice d, VkImage image, VkDeviceMemory m, VkDeviceSize offset)->VkResult {
    DeviceScope scope(lookup(d));
    VkBindImageMemoryInfo b{VK_STRUCTURE_TYPE_BIND_IMAGE_MEMORY_INFO, nullptr, image, m, offset};
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (!p->materialize(b))
            return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    return DEV(BindImageMemory)(d, image, b.memory, b.memoryOffset);
}
PROC(BindImageMemory2)(VkDevice d, uint32_t n, const VkBindImageMemoryInfo *info)->VkResult {
    DeviceScope scope(lookup(d));
    auto p = active->pages;
    if (!p || !p->compact || !n)
        return DEV(BindImageMemory2)(d, n, info);
    std::lock_guard<std::mutex> g(p->lock);
    std::vector<VkBindImageMemoryInfo> batch(info, info + n);
    bool upload = false;
    for (auto &b : batch) {
        if (!p->materialize(b))
            return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        upload |= p->reduced.count(b.image) != 0;
    }
    auto r = DEV(BindImageMemory2)(d, n, batch.data());
    p->sawBatch = upload && !r;
    if (n > 1 || upload || r)
        record("image_batch count=%u stream=%d result=%d backing=%zu reduced=%zu", n, int(upload), r,
               p->backing.size(), p->reduced.size());
    return r;
}
PROC(DestroyImage)(VkDevice d, VkImage image, const VkAllocationCallbacks *a)->void {
    DeviceScope scope(lookup(d));
    DEV(DestroyImage)(d, image, a);
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (p->backing.count(image)) {
            DEV(FreeMemory)(d, p->backing.at(image), nullptr);
            p->backing.erase(image);
        }
        p->widened.erase(image);
        p->images.erase(image);
        p->initial.erase(image);
        p->reduced.erase(image);
    }
}
PROC(BindBufferMemory)(VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize offset)->VkResult {
    DeviceScope scope(lookup(d));
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (p->reservations.count(m)) {
            p->fail("buffer_in_image_pool");
            return VK_ERROR_FEATURE_NOT_PRESENT;
        }
        if (p->streams.count(b)) {
            if (offset)
                return VK_ERROR_FEATURE_NOT_PRESENT;
            p->streams.at(b).memory = m;
            p->streamMemory[m] = b;
        }
    }
    return DEV(BindBufferMemory)(d, b, m, offset);
}
PROC(MapMemory)(VkDevice d, VkDeviceMemory m, VkDeviceSize offset, VkDeviceSize bytes, VkMemoryMapFlags flags,
                void **out)
    ->VkResult {
    DeviceScope scope(lookup(d));
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (p->streamMemory.count(m)) {
            auto &s = p->streams.at(p->streamMemory.at(m));
            if (offset || (bytes != VK_WHOLE_SIZE && bytes > s.bytes) || s.bytes > (2ull << 30))
                return VK_ERROR_MEMORY_MAP_FAILED;
            s.shadow.reset(new (std::nothrow) unsigned char[s.bytes]);
            if (!s.shadow)
                return VK_ERROR_OUT_OF_HOST_MEMORY;
            auto r = DEV(MapMemory)(d, m, 0, VK_WHOLE_SIZE, flags, &s.mapped);
            if (!r)
                *out = s.shadow.get();
            return r;
        }
    }
    return DEV(MapMemory)(d, m, offset, bytes, flags, out);
}
PROC(UnmapMemory)(VkDevice d, VkDeviceMemory m)->void {
    DeviceScope scope(lookup(d));
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (p->streamMemory.count(m)) {
            auto &s = p->streams.at(p->streamMemory.at(m));
            record("stream_upload virtual=%llu copies=%u pending=%zu", (unsigned long long)s.bytes, p->copies,
                   p->initial.size());
            if (!p->initial.empty())
                p->fail("incomplete_stream", p->initial.size());
            s.shadow.reset();
            s.mapped = nullptr;
            p->sawBatch = false;
        }
    }
    DEV(UnmapMemory)(d, m);
}
PROC(FreeMemory)(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a)->void {
    DeviceScope scope(lookup(d));
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (p->streamMemory.count(m)) {
            p->streams.erase(p->streamMemory.at(m));
            p->streamMemory.erase(m);
        }
        p->reservations.erase(m);
    }
    DEV(FreeMemory)(d, m, a);
}
PROC(CmdCopyBufferToImage)(VkCommandBuffer cb, VkBuffer b, VkImage image, VkImageLayout layout, uint32_t n,
                           const VkBufferImageCopy *v)
    ->void {
    DeviceScope scope(lookup(cb));
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (p->widened.count(image)) {
            p->fail("wide_upload");
            return;
        }
        if (p->streams.count(b)) {
            if (n != 1)
                p->fail("stream_region_count", n);
            if (!p->bad)
                p->copy(p->streams.at(b), image, layout, *v);
            return;
        }
        if (p->reduced.count(image)) {
            p->fail("nonstream_reduced_image");
            return;
        }
    }
    DEV(CmdCopyBufferToImage)(cb, b, image, layout, n, v);
}
PROC(CmdBlitImage)(VkCommandBuffer cb, VkImage from, VkImageLayout src, VkImage to, VkImageLayout dst,
                   uint32_t n, const VkImageBlit *v, VkFilter filter)
    ->void {
    DeviceScope scope(lookup(cb));
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (p->reduced.count(from) || p->reduced.count(to)) {
            if (n != 1 || from != to) {
                p->fail("blit_shape");
                return;
            }
            auto b = *v;
            auto &ci = p->images.at(to);
            if (b.dstSubresource.mipLevel >= ci.mipLevels)
                return;
            auto a = p->mip(ci.extent, b.srcSubresource.mipLevel);
            auto c = p->mip(ci.extent, b.dstSubresource.mipLevel);
            b.srcOffsets[1] = {int32_t(a.width), int32_t(a.height), 1};
            b.dstOffsets[1] = {int32_t(c.width), int32_t(c.height), 1};
            DEV(CmdBlitImage)(cb, from, src, to, dst, 1, &b, filter);
            return;
        }
    }
    DEV(CmdBlitImage)(cb, from, src, to, dst, n, v, filter);
}

// Reject raw transfers before they can interpret 16-bit rows as 32-bit.
// Two wider images have matching storage. A blit converts formats normally.
static bool incompatibleCopy(VkCommandBuffer cb, VkImage a, VkImage b = VK_NULL_HANDLE) {
    DeviceScope scope(lookup(cb));
    if (auto p = active->pages) {
        std::lock_guard<std::mutex> g(p->lock);
        if (p->widened.count(a) != p->widened.count(b)) {
            p->fail("wide_transfer");
            return true;
        }
    }
    return false;
}
PROC(CmdCopyImageToBuffer)(VkCommandBuffer cb, VkImage image, VkImageLayout layout, VkBuffer buffer,
                           uint32_t n, const VkBufferImageCopy *v) ->void {
    if (incompatibleCopy(cb, image)) return;
    DeviceScope scope(lookup(cb));
    DEV(CmdCopyImageToBuffer)(cb, image, layout, buffer, n, v);
}
PROC(CmdCopyImage)(VkCommandBuffer cb, VkImage from, VkImageLayout src, VkImage to, VkImageLayout dst,
                   uint32_t n, const VkImageCopy *v) ->void {
    if (incompatibleCopy(cb, from, to)) return;
    DeviceScope scope(lookup(cb));
    DEV(CmdCopyImage)(cb, from, src, to, dst, n, v);
}
PROC(CmdCopyImage2)(VkCommandBuffer cb, const VkCopyImageInfo2 *p) ->void {
    if (incompatibleCopy(cb, p->srcImage, p->dstImage)) return;
    DeviceScope scope(lookup(cb));
    DEV(CmdCopyImage2)(cb, p);
}
PROC(CmdCopyImageToBuffer2)(VkCommandBuffer cb, const VkCopyImageToBufferInfo2 *p) ->void {
    if (incompatibleCopy(cb, p->srcImage)) return;
    DeviceScope scope(lookup(cb));
    DEV(CmdCopyImageToBuffer2)(cb, p);
}
PROC(CmdCopyBufferToImage2)(VkCommandBuffer cb, const VkCopyBufferToImageInfo2 *p) ->void {
    if (incompatibleCopy(cb, p->dstImage)) return;
    DeviceScope scope(lookup(cb));
    DEV(CmdCopyBufferToImage2)(cb, p);
}
