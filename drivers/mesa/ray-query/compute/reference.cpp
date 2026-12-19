// SPDX-License-Identifier: MIT
// Shared headless test host for NVIDIA's vk_mini_path_tracer checkpoints.
// Scene construction follows NVIDIA Corporation's Apache-2.0 examples.
// Compile the upstream GLSL unmodified. Time tracing separately from AS builds.
#include "test_adapter.h"
#include <vulkan/vulkan.h>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp>
#include <glm/gtx/transform.hpp>
#define TINYOBJLOADER_IMPLEMENTATION
#include "tiny_obj_loader.h"
#include <algorithm>
#include <random>
#include <cmath>
#include <iomanip>

#define VK(call) do {VkResult status=(call);require(status==VK_SUCCESS,#call " returned "+std::to_string(status));} while(false)
using U=uint32_t;
static VkDeviceSize aligned(VkDeviceSize size,VkDeviceSize alignment){
    return (size+alignment-1)&~(alignment-1);
}
struct Buffer { VkBuffer buffer; VkDeviceAddress address; VkDeviceMemory memory; VkDeviceSize size; };
struct Lab {
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice device{};
    VkQueue queue{};
    VkCommandPool pool{};
    VkCommandBuffer cb{};
    VkQueryPool timer{};
    VkPhysicalDeviceMemoryProperties mem{};
    VkPhysicalDeviceRayTracingPipelinePropertiesKHR props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR};
    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    U bits{};
    float period{};
    std::vector<Buffer> buffers;
    std::vector<VkAccelerationStructureKHR> structures;
    fs::path exportDir;
    bool pipeline;
#define FNS(X) X(GetAccelerationStructureBuildSizesKHR) X(CreateAccelerationStructureKHR) X(CmdBuildAccelerationStructuresKHR) X(GetAccelerationStructureDeviceAddressKHR) X(DestroyAccelerationStructureKHR)
#define PTR(fn) PFN_vk##fn fn{};
    FNS(PTR)
    PTR(CmdTraceRaysKHR) PTR(GetRayTracingShaderGroupHandlesKHR) PTR(CreateRayTracingPipelinesKHR)
    explicit Lab(bool native):pipeline(native){
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName="Command Vulkan reference test";
        app.apiVersion=VK_API_VERSION_1_2;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo=&app;
        VK(vkCreateInstance(&ci,nullptr,&instance));
        U n=0;
        VK(vkEnumeratePhysicalDevices(instance,&n,nullptr));
        std::vector<VkPhysicalDevice> gpus(n);
        VK(vkEnumeratePhysicalDevices(instance,&n,gpus.data()));
        for(auto candidate:gpus){
            VkPhysicalDeviceProperties p{};
            vkGetPhysicalDeviceProperties(candidate,&p);
            if(p.vendorID==targetAdapter().vendor&&p.deviceID==targetAdapter().id&&string(p.deviceName)==targetAdapter().name)gpu=candidate;
        }
        require(gpu!=VK_NULL_HANDLE,"Selected physical GPU unavailable");
        if(pipeline)asProps.pNext=&props;
        VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&asProps};
        vkGetPhysicalDeviceProperties2(gpu,&p);
        period=p.properties.limits.timestampPeriod;
        vkGetPhysicalDeviceMemoryProperties(gpu,&mem);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,families.data());
        U family=0;
        while(family<n&&(!(families[family].queueFlags&VK_QUEUE_COMPUTE_BIT)||!families[family].timestampValidBits))++family;
        require(family<n,"No compute timer");
        bits=families[family].timestampValidBits;
        std::cout<<"device="<<p.properties.deviceName<<" family="<<family<<" timer_ns="<<period<<" pipeline="<<pipeline<<std::endl;
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR rt{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR};
        VkPhysicalDeviceRayQueryFeaturesKHR rq{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
        VkPhysicalDeviceAccelerationStructureFeaturesKHR as{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
        VkPhysicalDeviceVulkan12Features core{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,&as};
        as.pNext=pipeline?(void*)&rt:(void*)&rq;
        as.accelerationStructure=rt.rayTracingPipeline=rq.rayQuery=VK_TRUE;
        core.bufferDeviceAddress=core.scalarBlockLayout=VK_TRUE;
        const char *ext[]={VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
                           pipeline?VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME:VK_KHR_RAY_QUERY_EXTENSION_NAME};
        float priority=1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,nullptr,0,family,1,&priority};
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&core};
        di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;
        di.enabledExtensionCount=3;di.ppEnabledExtensionNames=ext;
        VK(vkCreateDevice(gpu,&di,nullptr,&device));
        vkGetDeviceQueue(device,family,0,&queue);
#define LOAD(fn) fn=(PFN_vk##fn)vkGetDeviceProcAddr(device,"vk" #fn);require(fn!=nullptr,#fn);
        FNS(LOAD)
        if(pipeline){LOAD(CmdTraceRaysKHR) LOAD(CreateRayTracingPipelinesKHR) LOAD(GetRayTracingShaderGroupHandlesKHR)}
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,nullptr,VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,family};
        VK(vkCreateCommandPool(device,&pci,nullptr,&pool));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,nullptr,pool,VK_COMMAND_BUFFER_LEVEL_PRIMARY,1};
        VK(vkAllocateCommandBuffers(device,&ai,&cb));
        VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,nullptr,0,VK_QUERY_TYPE_TIMESTAMP,2};
        VK(vkCreateQueryPool(device,&q,nullptr,&timer));
    }
    VkDeviceMemory memory(VkMemoryRequirements req,bool host,bool address){
        U flags=host?(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT):VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        VkMemoryAllocateFlagsInfo f{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,nullptr,VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,address?&f:nullptr,req.size};
        for(;a.memoryTypeIndex<mem.memoryTypeCount;++a.memoryTypeIndex)
            if((req.memoryTypeBits&(1u<<a.memoryTypeIndex))&&(mem.memoryTypes[a.memoryTypeIndex].propertyFlags&flags)==flags)break;
        require(a.memoryTypeIndex<mem.memoryTypeCount,"No memory type");
        VkDeviceMemory result{};
        VK(vkAllocateMemory(device,&a,nullptr,&result));
        return result;
    }
    Buffer buffer(VkDeviceSize size,U usage,bool host=false,const void *data=nullptr){
        Buffer b{};b.size=size;
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,nullptr,0,size,usage|VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
        VK(vkCreateBuffer(device,&info,nullptr,&b.buffer));
        VkMemoryRequirements r{};
        vkGetBufferMemoryRequirements(device,b.buffer,&r);
        b.memory=memory(r,host,true);
        VK(vkBindBufferMemory(device,b.buffer,b.memory,0));
        VkBufferDeviceAddressInfo a{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,nullptr,b.buffer};
        b.address=vkGetBufferDeviceAddress(device,&a);
        require(b.address!=0,"Missing address");
        if(data){
            void *mapped=nullptr;
            VK(vkMapMemory(device,b.memory,0,size,0,&mapped));
            std::memcpy(mapped,data,size);
            vkUnmapMemory(device,b.memory);
        }
        buffers.push_back(b);
        return b;
    }
    void begin(){
        VK(vkResetCommandBuffer(cb,0));
        VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,nullptr,VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        VK(vkBeginCommandBuffer(cb,&start));
        vkCmdResetQueryPool(cb,timer,0,2);
    }
    void barrier(){
        VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT};
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&m,0,nullptr,0,nullptr);
    }
    void start(){vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,timer,0);}
    double end(){
        vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timer,1);
        VK(vkEndCommandBuffer(cb));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount=1;si.pCommandBuffers=&cb;
        VK(vkQueueSubmit(queue,1,&si,VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(queue));
        uint64_t ticks[2]{};
        VK(vkGetQueryPoolResults(device,timer,0,2,sizeof(ticks),ticks,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
        double ms=double((ticks[1]-ticks[0])&(~uint64_t(0)>>(64-bits)))*period*1e-6;
        require(ms>0&&std::isfinite(ms),"Invalid timer");
        return ms;
    }
    VkAccelerationStructureKHR build(VkAccelerationStructureGeometryKHR g,U count){
        bool top=g.geometryType==VK_GEOMETRY_TYPE_INSTANCES_KHR;
        VkAccelerationStructureBuildGeometryInfoKHR i{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        i.type=top?VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR:VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        i.flags=VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        i.geometryCount=1;i.pGeometries=&g;
        VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        GetAccelerationStructureBuildSizesKHR(device,VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,&i,&count,&sizes);
        VkAccelerationStructureCreateInfoKHR create{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        create.type=i.type;create.size=sizes.accelerationStructureSize;
        const bool save=!exportDir.empty();
        const auto storage=buffer(create.size,VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR|
                        (save?VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT:0));
        create.buffer=storage.buffer;
        VK(CreateAccelerationStructureKHR(device,&create,nullptr,&i.dstAccelerationStructure));
        structures.push_back(i.dstAccelerationStructure);
        U align=asProps.minAccelerationStructureScratchOffsetAlignment;
        auto scratch=buffer(sizes.buildScratchSize+align,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        i.scratchData.deviceAddress=aligned(scratch.address,align);
        VkAccelerationStructureBuildRangeInfoKHR range{count};
        const auto *ranges=&range;
        begin();
        if(save)vkCmdFillBuffer(cb,storage.buffer,0,storage.size,0);
        barrier();start();
        CmdBuildAccelerationStructuresKHR(cb,1,&i,&ranges);
        double ms=end();
        std::cout<<(top?"TLAS":"BLAS")<<" primitives="<<count<<" bytes="<<create.size<<" build_ms="<<ms<<std::endl;
        if(save){
            auto host=buffer(storage.size,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
            begin();barrier();start();
            VkBufferCopy copy{0,0,storage.size};
            vkCmdCopyBuffer(cb,storage.buffer,host.buffer,1,&copy);
            VkMemoryBarrier visible{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT};
            vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&visible,0,nullptr,0,nullptr);
            end();
            void *ptr=nullptr;
            VK(vkMapMemory(device,host.memory,0,storage.size,0,&ptr));
            std::ofstream file(exportDir/(top?"top.bin":"bottom.bin"),std::ios::binary);
            file.write(static_cast<char*>(ptr),storage.size);
            file.close();
            vkUnmapMemory(device,host.memory);
            require(file.good(),"Tree export failed");
        }
        return i.dstAccelerationStructure;
    }
    VkShaderModule shader(const string &name){
        std::ifstream file("shaders/"+name+".glsl.spv",std::ios::binary|std::ios::ate);
        require(file.good(),"Missing "+name);
        size_t bytes=file.tellg();
        require(bytes>20&&bytes%4==0&&bytes<1<<22,"Bad SPIR-V size");
        std::vector<U> data(bytes/4);
        file.seekg(0);file.read(reinterpret_cast<char*>(data.data()),bytes);
        require(file.good(),"Short shader");
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,nullptr,0,bytes,data.data()};
        VkShaderModule m;
        VK(vkCreateShaderModule(device,&ci,nullptr,&m));
        return m;
    }
    void run(U w,U h,U batches,const fs::path &out,bool bake){
        auto makeInput=[&](const auto &v){
            return buffer(v.size()*sizeof(v.front()),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|
                          VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,true,v.data());
        };
        tinyobj::ObjReader reader;
        require(reader.ParseFromFile("CornellBox-Original-Merged.obj")&&reader.GetShapes().size()==1,"Mesh");
        auto points=reader.GetAttrib().GetVertices();
        std::vector<U> indices;
        for(auto idx:reader.GetShapes()[0].mesh.indices)indices.push_back(idx.vertex_index);
        require(points.size()==64*3&&indices.size()==32*3,"Geometry count");
        std::vector<VkAccelerationStructureInstanceKHR> instances;
        std::default_random_engine gen;
        std::uniform_real_distribution<float> rotation(-.5f,.5f);
        std::uniform_int_distribution<int> material(0,8);
        for(int x=-10;x<=10;++x)for(int y=-10;y<=10;++y){
            auto m=glm::translate(glm::vec3(0,-1,0));
            m=glm::rotate(rotation(gen),glm::vec3(1,0,0))*m;
            m=glm::rotate(rotation(gen),glm::vec3(0,1,0))*m;
            m=glm::scale(glm::vec3(1.f/2.7f))*m;
            m=glm::translate(glm::vec3(x,y,0))*m;
            VkAccelerationStructureInstanceKHR obj{};
            for(int a=0;a<3;++a)for(int b=0;b<4;++b)obj.transform.matrix[a][b]=m[b][a];
            obj.mask=255;obj.flags=VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
            obj.instanceShaderBindingTableRecordOffset=material(gen);
            instances.push_back(obj);
        }
        if(bake){
            // Turn the same mesh instances into one identity BLAS to isolate
            // the intersection math from errors in instance inversion.
            const auto vertices=points;
            const auto faces=indices;
            points.clear();
            indices.clear();
            for(const auto& obj:instances){
                const U base=U(points.size()/3);
                for(size_t i=0;i<vertices.size();i+=3)
                    for(const auto &row:obj.transform.matrix)
                        points.push_back(row[0]*vertices[i]+row[1]*vertices[i+1]+row[2]*vertices[i+2]+row[3]);
                for(U id:faces)indices.push_back(base+id);
            }
            instances.assign(1,VkAccelerationStructureInstanceKHR{});
            auto &obj=instances.front();
            for(int j=0;j<3;j++)obj.transform.matrix[j][j]=1.0f;
            obj.mask=255;
            obj.flags=VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        }
        auto vertices=makeInput(points),elements=makeInput(indices);
        VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        geometry.geometryType=VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        geometry.flags=VK_GEOMETRY_OPAQUE_BIT_KHR;
        auto &tri=geometry.geometry.triangles;
        tri.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        tri.vertexFormat=VK_FORMAT_R32G32B32_SFLOAT;tri.vertexStride=12;tri.maxVertex=U(points.size()/3-1);
        tri.vertexData.deviceAddress=vertices.address;tri.indexData.deviceAddress=elements.address;tri.indexType=VK_INDEX_TYPE_UINT32;
        auto bottom=build(geometry,U(indices.size()/3));
        VkAccelerationStructureDeviceAddressInfoKHR addr{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,nullptr,bottom};
        auto reference=GetAccelerationStructureDeviceAddressKHR(device,&addr);
        require(reference!=0,"No BLAS");
        // Save the exact shared scene independently of device-specific pointers.
        std::ofstream scene(out/"scene.bin",std::ios::binary);
        scene.write((const char*)points.data(),points.size()*sizeof(float));
        scene.write((const char*)indices.data(),indices.size()*sizeof(U));
        scene.write((const char*)instances.data(),instances.size()*sizeof(instances.front()));
        scene.close();require(scene.good(),"Scene receipt");
        for(auto &obj:instances)obj.accelerationStructureReference=reference;
        auto input=makeInput(instances);
        VkAccelerationStructureGeometryKHR ig{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        ig.geometryType=VK_GEOMETRY_TYPE_INSTANCES_KHR;
        ig.geometry.instances.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        ig.geometry.instances.data.deviceAddress=input.address;
        auto top=build(ig,U(instances.size()));
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image.imageType=VK_IMAGE_TYPE_2D;image.format=VK_FORMAT_R32G32B32A32_SFLOAT;
        image.extent={w,h,1};image.mipLevels=image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;
        image.usage=VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VkImage target;
        VK(vkCreateImage(device,&image,nullptr,&target));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device,target,&req);
        auto pixelMemory=memory(req,false,false);
        VK(vkBindImageMemory(device,target,pixelMemory,0));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=target;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=image.format;
        vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VkImageView view;
        VK(vkCreateImageView(device,&vi,nullptr,&view));
        VkShaderStageFlags ray=pipeline?VK_SHADER_STAGE_RAYGEN_BIT_KHR:VK_SHADER_STAGE_COMPUTE_BIT;
        VkShaderStageFlags hit=pipeline?VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR:VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSetLayoutBinding bindings[]={{0,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,ray},
            {1,VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1,ray},{2,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,hit},
            {3,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,hit}};
        VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,nullptr,0,4,bindings};
        VkDescriptorSetLayout layout;
        VK(vkCreateDescriptorSetLayout(device,&dli,nullptr,&layout));
        VkPushConstantRange push{ray,0,4};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,nullptr,0,1,&layout,1,&push};
        VkPipelineLayout pl;
        VK(vkCreatePipelineLayout(device,&pli,nullptr,&pl));
        VkDescriptorPoolSize sizes[]={{bindings[0].descriptorType,1},{bindings[1].descriptorType,1},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2}};
        VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,nullptr,0,1,3,sizes};
        VkDescriptorPool dp;
        VK(vkCreateDescriptorPool(device,&dpi,nullptr,&dp));
        VkDescriptorSetAllocateInfo dai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,dp,1,&layout};
        VkDescriptorSet set;
        VK(vkAllocateDescriptorSets(device,&dai,&set));
        VkDescriptorImageInfo id{VK_NULL_HANDLE,view,VK_IMAGE_LAYOUT_GENERAL};
        VkDescriptorBufferInfo vb{vertices.buffer,0,vertices.size},ib{elements.buffer,0,elements.size};
        VkWriteDescriptorSetAccelerationStructureKHR as{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,nullptr,1,&top};
        VkWriteDescriptorSet updates[4]{};
        for(U i=0;i<4;++i)updates[i]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,set,i,0,1,bindings[i].descriptorType};
        updates[0].pImageInfo=&id;updates[1].pNext=&as;updates[2].pBufferInfo=&vb;updates[3].pBufferInfo=&ib;
        vkUpdateDescriptorSets(device,4,updates,0,nullptr);
        VkPipeline handle{};
        VkStridedDeviceAddressRegionKHR primary{},miss{},hits{},empty{};
        VkPipelineBindPoint bind=pipeline?VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR:VK_PIPELINE_BIND_POINT_COMPUTE;
        if(pipeline){
            VkPipelineShaderStageCreateInfo stages[11]{};
            VkRayTracingShaderGroupCreateInfoKHR groups[11]{};
            for(U i=0;i<11;++i){
                auto module=shader(i==0?"raytrace.rgen":i==1?"raytrace.rmiss":"material"+std::to_string(i-2)+".rchit");
                auto stage=i==0?VK_SHADER_STAGE_RAYGEN_BIT_KHR:i==1?VK_SHADER_STAGE_MISS_BIT_KHR:VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR;
                stages[i]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,stage,module,"main"};
                constexpr U skip=VK_SHADER_UNUSED_KHR;
                groups[i]={VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,nullptr,
                    i<2?VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR:VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR,
                    i<2?i:skip,i<2?skip:i,skip,skip};
            }
            VkRayTracingPipelineCreateInfoKHR r{VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR};
            r.layout=pl;r.maxPipelineRayRecursionDepth=1;r.stageCount=11;r.pStages=stages;r.groupCount=11;r.pGroups=groups;
            VK(CreateRayTracingPipelinesKHR(device,VK_NULL_HANDLE,VK_NULL_HANDLE,1,&r,nullptr,&handle));
            for(auto &s:stages)vkDestroyShaderModule(device,s.module,nullptr);
            U bytes=props.shaderGroupHandleSize;
            VkDeviceSize stride=aligned(bytes,props.shaderGroupBaseAlignment);
            std::vector<unsigned char> raw(11*bytes);
            VK(GetRayTracingShaderGroupHandlesKHR(device,handle,0,11,raw.size(),raw.data()));
            auto table=buffer(12*stride,VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR,true);
            void *map;
            VK(vkMapMemory(device,table.memory,0,table.size,0,&map));
            auto start=aligned(table.address,props.shaderGroupBaseAlignment);
            for(U i=0;i<11;++i)std::memcpy((unsigned char*)map+(start-table.address)+i*stride,raw.data()+i*bytes,bytes);
            vkUnmapMemory(device,table.memory);
            primary={start,stride,stride};miss={start+stride,stride,stride};hits={start+stride*2,stride,9*stride};
        }else{
            VkComputePipelineCreateInfo c{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            c.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,shader("raytrace.comp"),"main"};
            c.layout=pl;
            VK(vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&c,nullptr,&handle));
            vkDestroyShaderModule(device,c.stage.module,nullptr);
        }
        auto readback=buffer(w*h*16,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
        VkImageMemoryBarrier change{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        change.image=target;change.subresourceRange=vi.subresourceRange;change.newLayout=VK_IMAGE_LAYOUT_GENERAL;
        change.srcQueueFamilyIndex=change.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        change.dstAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
        begin();
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&change);
        start();barrier();end();
        std::ofstream times(out/"times.tsv");
        times<<"batch\tms\n"<<std::setprecision(10);
        double sum=0;
        for(int i=-1;i<int(batches);++i){
            U index=U(std::max(0,i));
            begin();barrier();
            vkCmdBindPipeline(cb,bind,handle);
            vkCmdBindDescriptorSets(cb,bind,pl,0,1,&set,0,nullptr);
            vkCmdPushConstants(cb,pl,ray,0,4,&index);
            start();
            if(pipeline)CmdTraceRaysKHR(cb,&primary,&miss,&hits,&empty,w,h,1);
            else vkCmdDispatch(cb,(w+15)/16,(h+7)/8,1);
            double ms=end();
            times<<i<<'\t'<<ms<<std::endl;
            if(i>=0)sum+=ms;
            if(i==-1||i==0||i==int(batches)-1)std::cout<<"batch="<<i<<" gpu_ms="<<ms<<std::endl;
            if(i<0)continue;
            if(index+1!=batches&&((index+1)&index)!=0)continue;
            begin();barrier();start();
            VkBufferImageCopy cp{};
            cp.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};cp.imageExtent=image.extent;
            vkCmdCopyImageToBuffer(cb,target,VK_IMAGE_LAYOUT_GENERAL,readback.buffer,1,&cp);
            VkMemoryBarrier visible{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT};
            vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&visible,0,nullptr,0,nullptr);
            end();
            void *ptr;
            VK(vkMapMemory(device,readback.memory,0,readback.size,0,&ptr));
            std::ofstream frame(out/(std::to_string((index+1)*64)+".rgba"),std::ios::binary);
            frame.write((const char*)ptr,readback.size);frame.close();
            vkUnmapMemory(device,readback.memory);
            require(frame.good(),"Write HDR");
        }
        std::cout<<"resolution="<<w<<"x"<<h<<" samples="<<batches*64<<" total_trace_ms="<<std::setprecision(10)<<sum<<std::endl;
        vkDestroyPipeline(device,handle,nullptr);
        vkDestroyDescriptorPool(device,dp,nullptr);
        vkDestroyPipelineLayout(device,pl,nullptr);
        vkDestroyDescriptorSetLayout(device,layout,nullptr);
        vkDestroyImageView(device,view,nullptr);
        vkDestroyImage(device,target,nullptr);
        vkFreeMemory(device,pixelMemory,nullptr);
    }
    ~Lab(){
        for(auto it=structures.rbegin();it!=structures.rend();++it)DestroyAccelerationStructureKHR(device,*it,nullptr);
        for(auto &b:buffers){vkDestroyBuffer(device,b.buffer,nullptr);vkFreeMemory(device,b.memory,nullptr);}
        vkDestroyQueryPool(device,timer,nullptr);
        vkDestroyCommandPool(device,pool,nullptr);
        vkDestroyDevice(device,nullptr);
        vkDestroyInstance(instance,nullptr);
    }
};
int main(int argc,char **argv)try{
    bool bake=argc==6&&string(argv[5])=="--bake";
    bool save=argc==6&&string(argv[5])=="--export";
    require(argc==5||bake||save,"reference.exe native|compute|inline width batches output-folder [--bake|--export]");
    string mode=argv[1];
    require(mode=="native"||mode=="compute"||mode=="inline","Provider");
    U w=std::stoul(argv[2]),h=w/4*3,batches=std::stoul(argv[3]);
    require(w>=32&&w<=800&&w%4==0&&batches&&batches<=128,"Invalid size");
    auto here=fs::current_path(),parent=here.parent_path().parent_path();
    Turns turns;
    if(parent.filename()=="command-build")for(auto n:{"pc.turn","pc.gpu0","pc.gpu1","pc.gpu2"})turns.take(parent,n);
    fs::path folder=here/argv[4];
    require(fs::create_directory(folder),"Existing result");
    auto set=[](const char*key,const string&value){require(!_putenv_s(key,value.c_str()),key);};
    set("VK_LOADER_DRIVERS_SELECT",targetAdapter().pattern);
    set("VK_LAYER_PATH",here.string());
    set("VK_INSTANCE_LAYERS","VK_LAYER_COMMAND_compute");
    set("COMMAND_QUERY_ENABLE","1");
    set("COMMAND_QUERY_LOG",(folder/"provider.log").string());
    set("COMMAND_ONLY_FOLD",mode=="compute"?"0":"1");
    for(auto k:{"COMMAND_FOLD_GROUPS","COMMAND_QUERY_PROFILE","COMMAND_QUERY_PROOF","COMMAND_AUXILIARY","COMMAND_CAPTURE_PAIR","COMMAND_QUERY_UNSORTED"})set(k,"");
    require(!save||mode=="compute","Can only export a Command tree");
    {Lab test(mode=="native");if(save)test.exportDir=folder;test.run(w,h,batches,folder,bake);}
    auto receipt=read(folder/"provider.log");
    auto calls=std::to_string(batches+1);
    require(has(receipt,targetAdapter().receipt())&&has(receipt," errors=0")&&!has(receipt,"_error=")&&
            has(receipt,(mode=="native"?"summary modules=0 builds=0 tlas=0 dispatches=0 vendor="+calls:
            mode=="inline"?"summary modules=0 builds=0 tlas=0 dispatches=0 vendor=0":
            "summary modules=1 builds=2 tlas=1 dispatches="+calls+" vendor=0")+" submits="),"Unexpected provider");
    write(folder/"verified.txt",mode+" "+std::to_string(w)+" "+std::to_string(batches)+"\n");
    return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<"\n";return 2;}
