// SPDX-License-Identifier: MIT
// Run the offline-lowered replay_query kernel on a single physical Vulkan GPU.
// Only local, validated CQR captures and the matching trusted shader are inputs.
#include "query_stream.h"
#ifdef COMMAND_COMPACT_BVH
#include "compact_reference.h"
#endif
#include "relay_layout.h"
#include <vulkan/vulkan.h>
#ifdef COMMAND_UNARY_JUMP
#include "order_steps.h"
#endif
#include <charconv>
#include <cstdio>
#include <string>
#ifdef COMMAND_QUERY_RELAY
#include "relay_io.h"
#endif
using namespace cq;
static void check(VkResult r, const char *what) {
    if (r != VK_SUCCESS)
        throw std::runtime_error(std::string(what) + " VkResult=" + std::to_string(r));
}
#define VK(call) check((call), #call)
#ifdef COMMAND_TEMPORAL
#include "lower.h"
#endif
struct Arena {
    VkBuffer buf{};
    VkDeviceMemory memory{};
    U *map = nullptr;
    VkDeviceSize capacity{};
    void releaseArena(VkDevice dev) {
        if (map) vkUnmapMemory(dev, memory);
        vkDestroyBuffer(dev, buf, nullptr);
        vkFreeMemory(dev, memory, nullptr);
        map = nullptr;
        buf = VK_NULL_HANDLE;
        memory = VK_NULL_HANDLE;
    }

    void allocate(VkPhysicalDevice gpu, VkDevice dev, VkDeviceSize total) {
        this->capacity = total;
        VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bc.size = total;
        bc.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        VK(vkCreateBuffer(dev, &bc, nullptr, &this->buf));
        VkMemoryRequirements mr;
        vkGetBufferMemoryRequirements(dev, this->buf, &mr);
        VkPhysicalDeviceMemoryProperties mp;
        vkGetPhysicalDeviceMemoryProperties(gpu, &mp);
        constexpr auto host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        U type = 0;
        while (type < mp.memoryTypeCount &&
               (!(mr.memoryTypeBits & (1u << type)) || (mp.memoryTypes[type].propertyFlags & host) != host))
            ++type;
        require(type < mp.memoryTypeCount, "no coherent memory");
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags, mr.size, type};
        VK(vkAllocateMemory(dev, &alloc, nullptr, &this->memory));
        VK(vkBindBufferMemory(dev, this->buf, this->memory, 0));
        void *mapped = nullptr;
        VK(vkMapMemory(dev, this->memory, 0, total, 0, &mapped));
        this->map = static_cast<U *>(mapped);
    }
};
struct Context : Arena {
    bool offsetGrid=false;
#ifdef COMMAND_TEMPORAL
    Arena history;
    bool temporal=false, tiles=false, groups=false, ragged=false, vertical=false, nested=false;
    // A partial X strip, odd row count and two independent Z slices.
    static constexpr U nx=19, ny=25, nz=2;
#endif
    VkInstance instance{};
    VkDevice dev{};
    VkDescriptorSetLayout setLayout{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    VkShaderModule shader{};
    VkDescriptorPool pool{};
    VkCommandPool commands{};
    VkFence done{};
    VkQueue queue{};
    VkPhysicalDevice gpu{};
    VkPhysicalDeviceProperties properties{};
    VkDescriptorSet set{};
    VkCommandBuffer cb{};
    ~Context() {
        if (dev) {
            vkDeviceWaitIdle(dev);
            vkDestroyFence(dev, done, nullptr);
            vkDestroyCommandPool(dev, commands, nullptr);
            vkDestroyDescriptorPool(dev, pool, nullptr);
            vkDestroyPipeline(dev, pipeline, nullptr);
            vkDestroyPipelineLayout(dev, layout, nullptr);
            vkDestroyDescriptorSetLayout(dev, setLayout, nullptr);
            vkDestroyShaderModule(dev, shader, nullptr);
#ifdef COMMAND_TEMPORAL
            history.releaseArena(dev);
#endif
            releaseArena(dev);
            vkDestroyDevice(dev, nullptr);
        }
        vkDestroyInstance(instance, nullptr);
    }
};
// Keep readback checks usable independently of the device that ran the replay.
// Terminating rays test visibility. Their first hit is not necessarily closest.
static int verify(const Stream &s, const Data &results, bool exact=false) {
    require(results.size() == 8ull * s.n, "unexpected result size");
    auto hits = results.data();
    U wrong = 0, checked = 0, changed = 0;
    for (U i = 0; i < s.n; ++i) {
        auto a = s.ray(i);
        auto b = hits + i * 8;
        require(
            b[0] <= 1 && b[7] <= 1 &&
                (!b[0] || (std::isfinite(fp(b[4])) && std::isfinite(fp(b[5])) && std::isfinite(fp(b[6])))),
            "invalid or unwritten result");
        // Same-builder regression checks must also preserve hit ordering,
        // distance and barycentrics, including on early termination.
        if (exact) {
            require(!a[19] && !b[7], "exact replay requires self-contained queries");
            changed += std::memcmp(a + 12, b, 7 * sizeof(U)) != 0;
        }
        if (a[19] || b[7]) {
            wrong += a[19] != b[7];
            continue;
        }
        ++checked;
        wrong += std::memcmp(a + 12, b, (a[8] & 4) ? 4 : 16) != 0;
    }
    compare(s, hits);
    std::cout << "checked=" << checked << " visibility_or_closest_id_errors=" << wrong << std::endl;
    if (exact) std::cout << "changed_results=" << changed << std::endl;
    return wrong || !checked || changed;
}
static void prepare(Context &c, const Data &code, U pushBytes = 0) {
    require(code.size() >= 5 && code[0] == 0x07230203, "invalid kernel");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ic.pApplicationInfo = &app;
    VK(vkCreateInstance(&ic, nullptr, &c.instance));
    U count = 0;
    VK(vkEnumeratePhysicalDevices(c.instance, &count, nullptr));
    require(count == 1, "select one ICD and GPU");
    auto &gpu = c.gpu;
    VK(vkEnumeratePhysicalDevices(c.instance, &count, &gpu));
    auto &p = c.properties;
    vkGetPhysicalDeviceProperties(gpu, &p);
    std::cout << "device=" << p.deviceName << " pci=" << std::hex << p.vendorID << ":" << p.deviceID
              << std::dec << std::endl;
    require(p.apiVersion >= VK_API_VERSION_1_2 && (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ||
                                                   p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU),
            "physical Vulkan 1.2 GPU required");
    VkPhysicalDeviceBufferDeviceAddressFeatures addr{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &addr};
    vkGetPhysicalDeviceFeatures2(gpu, &f);
    require(addr.bufferDeviceAddress, "bufferDeviceAddress unavailable");
    addr.bufferDeviceAddressCaptureReplay = addr.bufferDeviceAddressMultiDevice = VK_FALSE;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
    std::vector<VkQueueFamilyProperties> props(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, props.data());
    U family = 0;
    while (family < count && !(props[family].queueFlags & VK_QUEUE_COMPUTE_BIT))
        ++family;
    require(family < count, "compute queue");
    float priority = 0.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &addr};
    dc.queueCreateInfoCount = 1;
    dc.pQueueCreateInfos = &qi;
    // The offset replay deliberately sends an unlowered module through
    // the private layer, sharing it between two different pipeline flags.
    const char *extensions[]={VK_KHR_RAY_QUERY_EXTENSION_NAME,VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
                              VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
    VkPhysicalDeviceRayQueryFeaturesKHR query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,nullptr,VK_TRUE};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR accel{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,&query,VK_TRUE};
    if(c.offsetGrid){
        addr.pNext=&accel;
        dc.ppEnabledExtensionNames=extensions;
        dc.enabledExtensionCount=3;
    }
    VK(vkCreateDevice(gpu, &dc, nullptr, &c.dev));
    auto dev = c.dev;
    vkGetDeviceQueue(dev, family, 0, &c.queue);
    VkDescriptorSetLayoutBinding bindings[2]{};
    for (U i = 0; i < 2; ++i)
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    si.bindingCount = 2;
    si.pBindings = bindings;
    VK(vkCreateDescriptorSetLayout(dev, &si, nullptr, &c.setLayout));
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount = 1;
    li.pSetLayouts = &c.setLayout;
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,pushBytes};
    if(pushBytes){li.pushConstantRangeCount=1;li.pPushConstantRanges=&range;}
    VK(vkCreatePipelineLayout(dev, &li, nullptr, &c.layout));
    VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    sm.codeSize = 4 * code.size();
    sm.pCode = code.data();
#ifdef COMMAND_TEMPORAL
    Data transformed;
    if(c.temporal || c.tiles){
        VkDeviceAddress address=0;
        if(c.temporal){
            constexpr U bytes=4*(16+2*262144);
            c.history.allocate(gpu,dev,bytes);
            std::memset(c.history.map,0,bytes);
            VkBufferDeviceAddressInfo ai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,nullptr,c.history.buf};
            address=vkGetBufferDeviceAddress(dev,&ai);
            require(address!=0,"history address");
        }
        if(c.tiles){
            transformed=coherentQueries(code.data(),code.size(),c.nested?QueryTile::Nested:
                c.groups?QueryTile::Groups:c.vertical?QueryTile::Vertical:QueryTile::Lanes);
            require(!transformed.empty(),"replay shader was not scheduled");
        }
        const auto &input=c.tiles?transformed:code;
        transformed=lowerQuery(input.data(),input.size(),0,nullptr,false,address);
        require(!transformed.empty(),"history lowering");
        sm.pCode=transformed.data();sm.codeSize=transformed.size()*4;
    }
#endif
    VK(vkCreateShaderModule(dev, &sm, nullptr, &c.shader));
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.layout = c.layout;
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = c.shader;
    ci.stage.pName = "main";
    if(c.offsetGrid){
        VkComputePipelineCreateInfo infos[2]={ci,ci};
        infos[1].flags=VK_PIPELINE_CREATE_DISPATCH_BASE_BIT;
        VkPipeline handles[2]{};
        auto rc=vkCreateComputePipelines(dev,VK_NULL_HANDLE,2,infos,nullptr,handles);
        c.pipeline=handles[1];
        vkDestroyPipeline(dev,handles[0],nullptr);
        VK(rc);
    }else VK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &c.pipeline));
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = 1;
    dp.poolSizeCount = 1;
    dp.pPoolSizes = &size;
    VK(vkCreateDescriptorPool(dev, &dp, nullptr, &c.pool));
    VkDescriptorSetAllocateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, c.pool, 1,
                                   &c.setLayout};
    VK(vkAllocateDescriptorSets(dev, &ds, &c.set));
    VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, family};
    VK(vkCreateCommandPool(dev, &cp, nullptr, &c.commands));
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, c.commands,
                                   VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VK(vkAllocateCommandBuffers(dev, &ca, &c.cb));
    VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK(vkCreateFence(dev, &fc, nullptr, &c.done));
}
static Data execute(const Stream &s, Context &c,Data *trail=nullptr) {
    const U width=trail?relay_layout::replyWords:8;
    // A capture can include a partial last group. Duplicate its final input
    // in the unused lanes and copy back only valid records.
    U chunk = std::min(65536u, ((s.n + 63) / 64) * 64);
    if(c.offsetGrid)chunk=65536;
#ifdef COMMAND_TEMPORAL
    if(c.ragged)chunk=64*c.nx*c.ny*c.nz;
#endif
    Data results(size_t(s.n) * 8);
    auto dev = c.dev;
    auto gpu = c.gpu;
    auto &p = c.properties;
    auto cb = c.cb;
    auto set = c.set;
    VK(vkResetCommandPool(dev, c.commands, 0));
    VkDeviceSize align = std::max<VkDeviceSize>(16, p.limits.minStorageBufferOffsetAlignment);
    auto rounded = [&](VkDeviceSize n) { return (n + align - 1) & ~(align - 1); };
    VkDeviceSize rayBytes = 48ull * chunk, hitOffset = rounded(rayBytes), hitBytes = 4ull * width * chunk,
                 total = rounded(hitOffset + hitBytes);
    require(rayBytes <= p.limits.maxStorageBufferRange && hitBytes <= p.limits.maxStorageBufferRange,
            "descriptor size");
    std::vector<VkDeviceSize> offsets;
    for (auto &t : s.trees) {
        offsets.push_back(total);
#ifdef COMMAND_COMPACT_BVH
        total += rounded(4ull * (t.size + 3ull + compact_reference::words(t)));
#else
        total += rounded(4ull * t.size);
#endif
    }
    require(total <= 128ull * 1024 * 1024, "capture too large");
    if (total > c.capacity) {
        c.releaseArena(dev);
        c.allocate(gpu,dev,total);
    }
    VkBufferDeviceAddressInfo ai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, c.buf};
    auto base = vkGetBufferDeviceAddress(dev, &ai);
    require(base && !(base % 16), "unaligned address");
    auto put = [&](U *out, U id) {
        auto address = base + offsets.at(id);
        std::memcpy(out, &address, 8);
    };
#ifdef COMMAND_COMPACT_BVH
    size_t paired = 0;
#endif
#ifdef COMMAND_TEMPORAL
    // Old captures predate the eligibility bits. Reconstruct them using
    // the validated leaves, independently of the live build pass.
    std::vector<U> traits(s.trees.size());
    if(c.temporal)for(U i=0;i<s.trees.size();++i){
        const auto &t=s.trees[i];
        if(t.top)continue;
        bool triangles=true,opaque=true;
        for(U j=t.p[9]/8;j<t.p[9]/4;j+=16)for(U k=0;k<2;k++){
            U link=t.p[j+12+k];
            if(link==UINT32_MAX)continue;
            if((link&3)!=0)triangles=false;
            else if(!(t.p[(link>>2)+11]&0x80000000u))opaque=false;
        }
        if(triangles)traits[i]=opaque?12:8;
    }
#endif
    for (U i = 0; i < s.trees.size(); ++i) {
        auto [src, size, top] = s.trees[i];
        auto out = c.map + offsets[i] / 4;
        std::copy_n(src, size, out);
#ifdef COMMAND_COMPACT_BVH
        paired += compact_reference::append(s.trees[i],out);
#else
        // Never treat padding copied from a legacy capture as a sidecar.
        out[10]=out[11]=0;
#endif
        if (top)
            for (U j = src[9] / 8; j < src[9] / 4; j += 16)
                for (U k = 0; k < 2; k++) {
                    U link = src[j + 12 + k];
                    if (link != UINT32_MAX) {
#ifdef COMMAND_TEMPORAL
                        if(c.temporal){
                            U at=(link>>2)+3,flags=src[at]&~0x06000000u;
                            U tag=traits.at(src[link>>2]);
                            if(tag&8u){
                                flags|=0x02000000u;
                                if((flags&0x40000000u) && ((tag&4u)||(flags&0x80000000u)))flags|=0x04000000u;
                            }
                            out[at]=flags;
                        }
#endif
                        put(out + (link >> 2), src[link >> 2]);
                    }
                }
    }
#ifdef COMMAND_COMPACT_BVH
    std::cout << "replay_packed_pairs=" << paired << "\n";
#endif
    VkDescriptorBufferInfo buffers[2] = {{c.buf, 0, rayBytes}, {c.buf, hitOffset, hitBytes}};
    VkWriteDescriptorSet writes[2]{};
    for (U i = 0; i < 2; ++i)
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set,         i,      0, 1,
                     VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,      nullptr, &buffers[i], nullptr};
    vkUpdateDescriptorSets(dev, 2, writes, 0, nullptr);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cb, &begin));
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c.pipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, c.layout, 0, 1, &set, 0, nullptr);
#ifdef COMMAND_TEMPORAL
    if(c.ragged)vkCmdDispatch(cb,c.nx,c.ny,c.nz);
    else if(c.groups && chunk%(64*16)==0)vkCmdDispatch(cb, chunk/(64*16), 16, 1);
    else
#endif
    if(c.offsetGrid)vkCmdDispatchBase(cb,1,0,0,64,16,1);
    else vkCmdDispatch(cb, chunk / 64, 1, 1);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT,
                       VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0,
                         nullptr, 0, nullptr);
    VK(vkEndCommandBuffer(cb));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cb;
    std::cout << "rays=" << s.n << " trees=" << s.trees.size() << " groups_per_dispatch=" << chunk / 64 << " submissions=" << (s.n + chunk - 1) / chunk
              << " bytes=" << total << std::endl;
#ifdef COMMAND_TEMPORAL
    if(c.temporal){
        // A correct result alone cannot detect an unset lane field. Issue
        // exactly the same opaque hit at every pixel. At least one full row
        // must land at distinct addresses, even for a very wide dispatch.
        const U *ray=nullptr;
        for(U i=0;i<s.n;++i){
            auto r=s.ray(i);
            if(!r[12] || r[19] || (r[8]&(2u|4u|64u|256u)))continue;
            auto root=c.map+offsets.at(r[10])/4;
            uint64_t at=root[9]/4+32ull*r[13]+3;
            if(at>=s.trees[r[10]].size)continue;
            U flags=root[at];
            if((flags&0x02000000u) && ((flags&0x04000000u)||(r[8]&129u))){
                ray=r;
                break;
            }
        }
        require(ray,"capture needs an opaque closest hit for history test");
        for(U i=0;i<chunk;++i){
            std::copy_n(ray,12,c.map+12*i);
            put(c.map+12*i+10,ray[10]);
        }
        VK(vkResetFences(dev,1,&c.done));
        VK(vkQueueSubmit(c.queue,1,&submit,c.done));
        VK(vkWaitForFences(dev,1,&c.done,VK_TRUE,10000000000ull));
        const auto h=c.history.map;
        size_t written=std::count_if(h+16,h+16+262144,[](U word){return word!=0;});
        std::cout<<"history distinct_slots="<<written<<" invocations="<<chunk<<"\n";
        require(written>=chunk/8,"history slots alias across dispatch coordinates");
        std::fill_n(h,16+2*262144,0u);
    }
#endif
    for (U first = 0; first < s.n; first += chunk) {
        const U countValid = std::min(chunk, s.n - first);
        for (U i = 0; i < chunk; ++i) {
            auto dest = c.map + 12 * i;
            auto src = s.ray(first + std::min(i, countValid - 1));
            std::copy_n(src, 12, dest);
            put(dest + 10, src[10]);
        }
        auto mappedHits = c.map + hitOffset / 4;
        if(!trail)std::fill_n(mappedHits,8*chunk,UINT32_MAX);
        else for(U i=0;i<chunk;i++)mappedHits[i*width+7]=UINT32_MAX;
        VK(vkResetFences(dev, 1, &c.done));
        VK(vkQueueSubmit(c.queue, 1, &submit, c.done));
        VK(vkWaitForFences(dev, 1, &c.done, VK_TRUE, 10000000000ull));
#ifdef COMMAND_TEMPORAL
        if(c.temporal){
            // Exercise cold/change, matched, and deliberately too-short
            // predictions. Compare all eight words before changing batches.
            Data reference(mappedHits,mappedHits+8*countValid);
            U *h=c.history.map;
            for(U pass=0;pass<2;++pass){
                if(pass){
                    auto bank=h+16+((h[0]&1u)<<18);
                    for(U i=0;i<262144;++i)
                        bank[i]=0x3f800000u|(bank[i]&0xff800u)|(h[0]&2047u);
                }
                ++h[0];
                std::fill_n(mappedHits,8*chunk,UINT32_MAX);
                VK(vkResetFences(dev,1,&c.done));
                VK(vkQueueSubmit(c.queue,1,&submit,c.done));
                VK(vkWaitForFences(dev,1,&c.done,VK_TRUE,10000000000ull));
                require(std::equal(reference.begin(),reference.end(),mappedHits),"history changed a hit");
            }
            ++h[0];
        }
#endif
        if(!trail)std::copy_n(mappedHits,8*countValid,results.data()+first*8);
        else for(U i=0;i<countValid;i++){
            auto h=mappedHits+i*width;
            U n=h[7]>>2;
            require(n<=relay_layout::maxEvents&&trail->size()+16*n<=16*relay_layout::eventLimit,"candidate arena overflow");
            std::copy_n(h,8,results.data()+(first+i)*8);
            trail->insert(trail->end(),h+8,h+8+16*n);
        }
    }
#ifdef COMMAND_TEMPORAL
    if(c.temporal){
        auto h=c.history.map;
        std::cout<<"history accepted="<<h[1]<<" retries="<<h[2]<<" stored="<<h[3]<<" batches="<<h[0]/3<<"\n";
        require(h[1]&&h[2]&&h[3],"insufficient history coverage");
    }
#endif
    return results;
}
#ifdef COMMAND_QUERY_RELAY
// One trusted local client, in a private temporary directory. The worker
// loads its own kernel and selects the physical ICD independently.
static int serve(const char *path,const Data &code) {
    relay_io::Socket server,client;
    server.openPath(path,true);
    require(listen(server.fd,1)==0,"listen");
    client.fd=accept(server.fd,nullptr,nullptr);
    require(client.fd>=0,"accept");
    unlink(path);
    U magic=0;
    client.receive(&magic,sizeof(magic));
    require(magic==relay_layout::magic,"expected candidate protocol");
    Context gpu;
    prepare(gpu,code);
    uint64_t batches=0,rays=0;
    for(;;){
        U count=0;
        if(!client.receive(&count,sizeof(count),true))break;
        require(count>=4&&count<=1u<<26,"batch size");
        Data payload(count);
        client.receive(payload.data(),count*4ull);
        Stream scene(std::move(payload));
        Data trail;
        auto out=execute(scene,gpu,&trail);
        for(size_t i=0;i<out.size();i+=8)
            require(out[i]<=1&&out[i+7]<=63&&(!out[i]||
              (std::isfinite(fp(out[i+4]))&&std::isfinite(fp(out[i+5]))&&std::isfinite(fp(out[i+6])))),"invalid hit");
        U events=U(trail.size()/16);
        client.sendAll(&events,sizeof(events));
        client.sendAll(out.data(),out.size()*4);
        if(events)client.sendAll(trail.data(),trail.size()*4);
        if(events)std::cout<<"candidate_events="<<events<<std::endl;
        ++batches;rays+=scene.n;
    }
    std::cout<<"completed_batches="<<batches<<" rays="<<rays<<std::endl;
    return !rays;
}
#endif
// Verify that a replay control was produced solely by undoing every
// shortcut. Stream validates all original and expanded links, including
// those below nodes that are never visited during ordinary traversal.
static int verifyExpansion(Stream &scene, const Stream &control) {
    U shortcuts = 0, pairs = 0;
    for (auto [p, size, top] : scene.trees) {
        if (top) continue;
        U leaf = p[9] / 4;
        for (U j = 16; j < leaf / 2; j += 16) {
            U count = 0;
            for (U k = 0; k < 2; ++k) {
                auto &link = p[j + 12 + k];
                if (link == UINT32_MAX || (link & 3) == 1) continue;
                link = (2 * j + 16 * k) * 4 + 1;
                ++count;
            }
            shortcuts += count;
            pairs += count == 2;
        }
    }
    require(shortcuts && scene.data == control.data, "missing shortcuts or invalid expansion");
    std::cout << "rays=" << scene.n << " shortcuts=" << shortcuts << " paired_nodes=" << pairs << "\n";
    return 0;
}
// Retain a complete top-level structure for references that cannot replay
// other structures (e.g. those with material callbacks). Preserve ray order,
// instance numbers, primitive IDs and every hit. Only tree indices change.
static int extractTree(const Stream &src, const std::string &index, const char *path) {
    U root = 0;
    auto end = index.data() + index.size();
    auto parsed = std::from_chars(index.data(), end, root);
    require(parsed.ec == std::errc() && parsed.ptr == end && root < src.trees.size() &&
            src.trees[root].top, "expected a top-level tree index");
    const auto &top = src.trees[root];
    U first = top.p[9] / 4;
    require(first + 32ull * top.p[8] == top.size, "incomplete instance list");

    Data out{src.data[0], 0, 0, 0};
    out.reserve(src.data.size());
    U callbacks = 0;
    for (U i = 0; i < src.n; ++i) {
        auto r = src.ray(i);
        if (r[10] != root) continue;
        out.insert(out.end(), r, r + 20);
        out[out.size() - 10] = 0; // selected TLAS is first
        callbacks += r[19];
        ++out[1];
    }
    require(out[1] != 0, "no queries for tree");
    auto append = [&](const Stream::Tree &tree) {
        out.insert(out.end(), {tree.size, U(tree.top), 0, 0});
        out.insert(out.end(), tree.p, tree.p + tree.size);
        ++out[2];
    };
    size_t base = out.size() + 4;
    append(top);
    std::map<U, U> remap;
    for (U j = first; j < top.size; j += 32) {
        U id = top.p[j];
        require(id < src.trees.size() && !src.trees[id].top && !top.p[j + 1] &&
                top.p[j + 17] == (j - first) / 32, "invalid instance");
        auto [entry, added] = remap.emplace(id, out[2]);
        if (added) append(src.trees[id]);
        out[base + j] = entry->second;
    }
    out[3] = U(out.size());
    Stream result(std::move(out));
    // Never overwrite a capture or a previous extraction.
    FILE *file = std::fopen(path, "wbx");
    require(file != nullptr, "cannot create new tree capture");
    auto written = std::fwrite(result.data.data(), sizeof(U), result.data.size(), file);
    require(std::fclose(file) == 0 && written == result.data.size(), "tree capture write failed");
    std::cout << "tree=" << root << " rays=" << result.n << " total=" << src.n
              << " excluded=" << src.n - result.n << " callbacks=" << callbacks
              << " bottom_trees=" << remap.size() << "\n";
    return 0;
}
#ifdef COMMAND_UNARY_JUMP
// Exercise the real reduction shader across both sides of the 128-node
// workgroup boundary. Each pair's expected link is the first branch or
// leaf below it. Empty and single-child subtrees remain in the full heap.
static int checkJumps(const Data &shader) {
    using command_order::Pass;
    Context ctx;
    prepare(ctx,shader,sizeof(Pass));
    constexpr U cap=4096, leaf=16*cap, temp=leaf+12*cap;
    ctx.allocate(ctx.gpu,ctx.dev,4*(temp+12*cap));
    VkBufferDeviceAddressInfo ai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,nullptr,ctx.buf};
    Pass pass{vkGetBufferDeviceAddress(ctx.dev,&ai),cap,cap,0,0,cap/2,0,0};
    require(pass.base!=0,"missing heap address");
    auto p=ctx.map;
    std::fill_n(p,temp+12*cap,UINT32_MAX);
    Data target(2*cap,UINT32_MAX);
    for(U i=0;i<cap;++i){
        // Include isolated leaves, pairs and asymmetrical chains.
        if(i!=0 && i!=1 && i!=1535 && (i<2048 || (i*73%113)>21))continue;
        p[temp+2*i+1]=i;
        for(U k=0;k<6;++k){
            const float v=float(i+k);
            std::memcpy(p+temp+6*(cap+i)+k,&v,4);
        }
        target[cap+i]=4*(leaf+12*i);
    }
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(ctx.cb,&begin));
    vkCmdBindPipeline(ctx.cb,VK_PIPELINE_BIND_POINT_COMPUTE,ctx.pipeline);
    for(;;pass.level/=2){
        vkCmdPushConstants(ctx.cb,ctx.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pass),&pass);
        vkCmdDispatch(ctx.cb,pass.level/128,1,1);
        const bool last=pass.level==128;
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask=last?VK_ACCESS_HOST_READ_BIT:VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(ctx.cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            last?VK_PIPELINE_STAGE_HOST_BIT:VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0,1,&barrier,0,nullptr,0,nullptr);
        if(last)break;
    }
    VK(vkEndCommandBuffer(ctx.cb));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount=1;submit.pCommandBuffers=&ctx.cb;
    VK(vkQueueSubmit(ctx.queue,1,&submit,ctx.done));
    VK(vkWaitForFences(ctx.dev,1,&ctx.done,VK_TRUE,10000000000ull));
    for(U i=cap-1;i;--i){
        const auto a=target[2*i], b=target[2*i+1];
        require(p[i*16+12]==a && p[i*16+13]==b,"incorrect compressed links");
        require(p[i*16+14]==(a==UINT32_MAX?0u:255u) &&
                p[i*16+15]==(b==UINT32_MAX?0u:255u),"incorrect visibility");
        target[i]=(a==UINT32_MAX||b==UINT32_MAX)?a&b:(64*i+1);
    }
    std::cout<<"verified_reduction_nodes="<<cap-1<<"\n";
    return 0;
}
#endif
int main(int argc,char **argv) try {
    const bool offsetGrid=argc==5 && std::string(argv[1])=="--layer-base";
    if(offsetGrid){++argv;--argc;}
#ifdef COMMAND_UNARY_JUMP
    if(argc==3 && std::string(argv[1])=="--check-jumps")return checkJumps(read(argv[2]));
#endif
#ifdef COMMAND_TEMPORAL
    std::string mode;
    if(argc==5 && (std::string(argv[1])=="--temporal"||std::string(argv[1])=="--tiles"||std::string(argv[1])=="--both"||
                   std::string(argv[1])=="--groups"||std::string(argv[1])=="--group-history"||
                   std::string(argv[1])=="--vertical"||std::string(argv[1])=="--ragged-history"||
                   std::string(argv[1])=="--nested"||std::string(argv[1])=="--ragged-nested")){
        mode=argv[1];++argv;--argc;
    }
#endif
    if(argc==5 && std::string(argv[1])=="--extract-tree")
        return extractTree(Stream(argv[3]),argv[2],argv[4]);
    require(argc==4,"vulkan-queries capture.cqr lowered.spv output.bin | --layer-base capture.cqr offset.spv output.bin | --verify[-exact] capture.cqr output.bin | --verify-expanded capture.cqr control.cqr | --extract-tree index capture.cqr tree.cqr");
#ifdef COMMAND_QUERY_RELAY
    if(std::string(argv[1])=="--serve")return serve(argv[2],read(argv[3]));
#endif
    if(std::string(argv[1])=="--verify-expanded") {
        Stream scene(argv[2]);
        return verifyExpansion(scene,Stream(argv[3]));
    }
    if(std::string(argv[1])=="--verify-exact")return verify(Stream(argv[2]),read(argv[3]),true);
    if(std::string(argv[1])=="--verify")return verify(Stream(argv[2]),read(argv[3]));
    Stream s(argv[1]);
    Context gpu;
    gpu.offsetGrid=offsetGrid;
#ifdef COMMAND_TEMPORAL
    gpu.ragged=mode=="--ragged-history"||mode=="--ragged-nested";
    gpu.nested=mode=="--nested"||mode=="--ragged-nested";
    gpu.groups=mode=="--groups"||mode=="--group-history"||gpu.ragged||gpu.nested;
    gpu.temporal=mode=="--temporal"||mode=="--both"||mode=="--group-history"||gpu.ragged;
    gpu.vertical=mode=="--vertical";
    gpu.tiles=mode=="--tiles"||mode=="--both"||gpu.groups||gpu.vertical;
#endif
    prepare(gpu,read(argv[2]));
    auto results=execute(s,gpu);
    auto hits=results.data();
    std::ofstream file(argv[3], std::ios::binary);
    require(bool(file.write((char *)hits, results.size() * sizeof(U)).flush()), "result write");
    return verify(s, results);
} catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 2;
}
