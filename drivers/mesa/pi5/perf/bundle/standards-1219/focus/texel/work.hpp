// SPDX-License-Identifier: MIT
#pragma once
#include "shader.hpp"
#include <chrono>
#include <fcntl.h>

template<class T> T info(VkStructureType tag) { T v{}; v.sType=tag; return v; }

inline bool enable_texel_indexing(VkPhysicalDevice pd,
                                  VkPhysicalDeviceDescriptorIndexingFeatures& enabled) {
    constexpr auto tag=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES;
    auto supported=info<VkPhysicalDeviceDescriptorIndexingFeatures>(tag);
    auto features=info<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
    features.pNext=&supported;
    vkGetPhysicalDeviceFeatures2(pd,&features);
    VkFormatProperties fmt{};
    vkGetPhysicalDeviceFormatProperties(pd,VK_FORMAT_R32_UINT,&fmt);
    if(!supported.shaderUniformTexelBufferArrayDynamicIndexing ||
       !(fmt.bufferFeatures&VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT))return false;
    enabled=info<VkPhysicalDeviceDescriptorIndexingFeatures>(tag);
    enabled.shaderUniformTexelBufferArrayDynamicIndexing=VK_TRUE;
    return true;
}

template<class Observer>
int test_uniforms(VkPhysicalDevice physical,VkDevice device,uint32_t family,Observer witness) {
    using Clock=std::chrono::steady_clock;
    auto ns=[](Clock::duration d){return (long long)std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();};
    constexpr unsigned words=288;
    constexpr uint32_t sentinel=0x7f1234fe;
    constexpr uint32_t seed[2][4]={{0x23456781,17,0x45678abc,197},{0xfedcba98,103,0x01234567,271}};
    constexpr auto stage=VK_SHADER_STAGE_COMPUTE_BIT;
    constexpr auto point=VK_PIPELINE_BIND_POINT_COMPUTE;
    const int fd=open("words.bin",O_WRONLY|O_NOFOLLOW|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    MUST(fd>=0);
    VkQueue queue{};vkGetDeviceQueue(device,family,0,&queue);MUST(queue);
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(physical,&memory);
    struct Buffer {VkBuffer handle;VkDeviceMemory mem;void *map;};
    Buffer buffers[3]{};
    for(unsigned i=0;i<3;i++){
        Buffer &b=buffers[i];
        auto bi=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        bi.size=i==2?words*4:16;
        bi.usage=i==2?VK_BUFFER_USAGE_STORAGE_BUFFER_BIT:VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
        OK(vkCreateBuffer(device,&bi,nullptr,&b.handle));
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(device,b.handle,&mr);
        auto ai=info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize=mr.size;
        MUST(mr.size>=bi.size && mr.size<=1024*1024);
        constexpr auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        unsigned j=0;
        for(;j<memory.memoryTypeCount;j++)
            if((mr.memoryTypeBits&(1u<<j)) && (memory.memoryTypes[j].propertyFlags&flags)==flags)break;
        MUST(j<memory.memoryTypeCount);
        ai.memoryTypeIndex=j;
        OK(vkAllocateMemory(device,&ai,nullptr,&b.mem));
        OK(vkBindBufferMemory(device,b.handle,b.mem,0));
        OK(vkMapMemory(device,b.mem,0,VK_WHOLE_SIZE,0,&b.map));
        if(i<2)std::memcpy(b.map,seed[i],16);
    }
    VkBufferView views[2]{};
    for(unsigned i=0;i<2;i++){
        auto view=info<VkBufferViewCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO);
        view.buffer=buffers[i].handle;
        view.format=VK_FORMAT_R32_UINT;
        view.range=sizeof(seed[i]);
        OK(vkCreateBufferView(device,&view,nullptr,&views[i]));
    }
    VkDescriptorSetLayoutBinding bindings[]={{0,VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,2,stage,nullptr},
                                             {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,stage,nullptr}};
    auto sl=info<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    sl.bindingCount=2;sl.pBindings=bindings;
    VkDescriptorSetLayout setLayout{};
    OK(vkCreateDescriptorSetLayout(device,&sl,nullptr,&setLayout));
    VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,2},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1}};
    auto dp=info<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    dp.maxSets=1;dp.poolSizeCount=2;dp.pPoolSizes=sizes;
    VkDescriptorPool descriptors{};
    OK(vkCreateDescriptorPool(device,&dp,nullptr,&descriptors));
    auto da=info<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    da.descriptorPool=descriptors;da.descriptorSetCount=1;da.pSetLayouts=&setLayout;
    VkDescriptorSet set{};
    OK(vkAllocateDescriptorSets(device,&da,&set));
    auto pl=info<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    VkPushConstantRange range{stage,0,8};
    pl.setLayoutCount=1;pl.pSetLayouts=&setLayout;
    pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&range;
    VkPipelineLayout layout{};
    OK(vkCreatePipelineLayout(device,&pl,nullptr,&layout));
    auto si=info<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    si.codeSize=sizeof(shader);si.pCode=shader;
    VkShaderModule module{};
    OK(vkCreateShaderModule(device,&si,nullptr,&module));
    auto pi=info<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    pi.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pi.stage.module=module;pi.stage.stage=stage;pi.stage.pName="main";pi.layout=layout;
    VkPipeline pipeline{};
    OK(vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pi,nullptr,&pipeline));
    auto cp=info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    cp.queueFamilyIndex=family;cp.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool{};
    OK(vkCreateCommandPool(device,&cp,nullptr,&pool));
    auto ca=info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    ca.commandPool=pool;ca.commandBufferCount=1;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    VkCommandBuffer cmd{};
    OK(vkAllocateCommandBuffers(device,&ca,&cmd));
    auto fc=info<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    VkFence fence{};
    OK(vkCreateFence(device,&fc,nullptr,&fence));
    auto submit=info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
    constexpr unsigned pick[]={0,1,0,1,1,0,0,1,0,1};
    for(unsigned run=0;run<10;++run) {
        unsigned id=pick[run];
        std::array<uint32_t,words> result{};
        result.fill(sentinel);
        std::memcpy(buffers[2].map,result.data(),sizeof(result));
        if(run) {
            OK(vkResetFences(device,1,&fence));
            OK(vkResetCommandBuffer(cmd,0));
        }
        const auto start=Clock::now();
        VkDescriptorBufferInfo output{buffers[2].handle,0,words*4};
        VkWriteDescriptorSet writes[2]{};
        for(unsigned i=0;i<2;++i){
            writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet=set;writes[i].dstBinding=i;writes[i].descriptorType=bindings[i].descriptorType;
            writes[i].descriptorCount=bindings[i].descriptorCount;
        }
        writes[0].pTexelBufferView=views;
        writes[1].pBufferInfo=&output;
        vkUpdateDescriptorSets(device,2,writes,0,nullptr);
        auto begin=info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        OK(vkBeginCommandBuffer(cmd,&begin));
        vkCmdBindPipeline(cmd,point,pipeline);
        vkCmdBindDescriptorSets(cmd,point,layout,0,1,&set,0,nullptr);
        for(uint32_t part=0;part<16;part++){
            const uint32_t push[2]={part,id};
            vkCmdPushConstants(cmd,layout,stage,0,sizeof(push),push);
            vkCmdDispatch(cmd,1,1,1);
        }
        auto barrier=info<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
        barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                             0,1,&barrier,0,nullptr,0,nullptr);
        OK(vkEndCommandBuffer(cmd));
        const auto recorded=Clock::now();
        MUST(witness.observe(run+1,0));
        const auto launch=Clock::now();
        OK(vkQueueSubmit(queue,1,&submit,fence));
        OK(vkWaitForFences(device,1,&fence,VK_TRUE,3000000000ULL));
        const auto finished=Clock::now();
        MUST(witness.observe(run+1,1));
        if constexpr (Observer::trace_only) continue;
        std::memcpy(result.data(),buffers[2].map,sizeof(result));
        MUST(write(fd,result.data(),sizeof(result))==ssize_t(sizeof(result)));
        MUST(witness.observe(run+1,2));
        const auto *s=seed[id];
        for(unsigned j=0;j<words;++j){
            uint32_t expected=sentinel;
            if(j>=16 && j<272){
                const uint32_t i=j-16;
                expected=(s[0]+i*s[1])^(s[2]+(i/16)*s[3]);
            }
            if(result[j]!=expected){
                std::fprintf(stderr,"MISMATCH run=%u word=%u got=%08x expected=%08x\n",run,j,result[j],expected);
                return 5;
            }
        }
        std::printf("CASE %u texel=%u words=288 dispatches=16 begin_ns=%lld record_ns=%lld submit_ns=%lld end_ns=%lld submit_wait_ns=%lld fence=ok\n",
                    run,id,ns(start.time_since_epoch()),ns(recorded-start),ns(launch.time_since_epoch()),
                    ns(finished.time_since_epoch()),ns(finished-launch));
    }
    MUST(witness.observe(10,3));
    MUST(close(fd)==0);
    vkDestroyFence(device,fence,nullptr);
    vkDestroyCommandPool(device,pool,nullptr);
    vkDestroyPipeline(device,pipeline,nullptr);
    vkDestroyShaderModule(device,module,nullptr);
    vkDestroyPipelineLayout(device,layout,nullptr);
    vkDestroyDescriptorPool(device,descriptors,nullptr);
    vkDestroyDescriptorSetLayout(device,setLayout,nullptr);
    for(auto view:views)vkDestroyBufferView(device,view,nullptr);
    for(auto &b:buffers){
        vkUnmapMemory(device,b.mem);
        vkDestroyBuffer(device,b.handle,nullptr);
        vkFreeMemory(device,b.mem,nullptr);
    }
    return 0;
}
