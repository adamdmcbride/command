// Measurement only: GPU time of Command's upscale passes (compute translations of
// godot/foundation/upscale_shaders_v1.gd) on one device, with timestamp queries.
// usage: up-bench IN.rgba inW inH outW outH reps dump_prefix name:file.spv:filter ...
//   filter is lin or near. Writes dump_prefix<name>.rgba of each output (one run).
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#define VK(x) do{VkResult r_=(x); if(r_!=VK_SUCCESS){std::fprintf(stderr,"%s failed %d\n",#x,r_);std::exit(2);}}while(0)
static std::vector<char> slurp(const char*f){std::ifstream s(f,std::ios::binary|std::ios::ate);if(!s){std::fprintf(stderr,"no %s\n",f);std::exit(3);}size_t n=s.tellg();s.seekg(0);std::vector<char> v(n);s.read(v.data(),n);return v;}
int main(int argc,char**argv){
  if(argc<9){std::fprintf(stderr,"usage\n");return 1;}
  auto pic=slurp(argv[1]); uint32_t iw=atoi(argv[2]),ih=atoi(argv[3]),ow=atoi(argv[4]),oh=atoi(argv[5]),reps=atoi(argv[6]); std::string dump=argv[7];
  if(pic.size()!=size_t(iw)*ih*4){std::fprintf(stderr,"picture size\n");return 3;}
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.apiVersion=VK_API_VERSION_1_2;
  VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ic.pApplicationInfo=&app;VkInstance inst;VK(vkCreateInstance(&ic,nullptr,&inst));
  uint32_t n=0;vkEnumeratePhysicalDevices(inst,&n,nullptr);if(n<1)return 3;VkPhysicalDevice gpu;n=1;vkEnumeratePhysicalDevices(inst,&n,&gpu);
  VkPhysicalDeviceProperties pr;vkGetPhysicalDeviceProperties(gpu,&pr);double period=pr.limits.timestampPeriod;
  std::printf("device=%s in=%ux%u out=%ux%u\n",pr.deviceName,iw,ih,ow,oh);
  float prio=1;VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qc.queueCount=1;qc.pQueuePriorities=&prio;
  VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&qc;
  VkDevice dev;VK(vkCreateDevice(gpu,&dc,nullptr,&dev));VkQueue q;vkGetDeviceQueue(dev,0,0,&q);
  VkPhysicalDeviceMemoryProperties mp;vkGetPhysicalDeviceMemoryProperties(gpu,&mp);
  auto type=[&](uint32_t bits,VkMemoryPropertyFlags want){for(uint32_t t=0;t<mp.memoryTypeCount;t++)if((bits>>t&1)&&(mp.memoryTypes[t].propertyFlags&want)==want)return t;std::exit(4);};
  auto buffer=[&](VkDeviceSize sz,VkBuffer&b,VkDeviceMemory&m,void**map){VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bc.size=sz;bc.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;VK(vkCreateBuffer(dev,&bc,nullptr,&b));
    VkMemoryRequirements r;vkGetBufferMemoryRequirements(dev,b,&r);VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=r.size;ai.memoryTypeIndex=type(r.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK(vkAllocateMemory(dev,&ai,nullptr,&m));VK(vkBindBufferMemory(dev,b,m,0));VK(vkMapMemory(dev,m,0,sz,0,map));};
  auto image=[&](uint32_t w,uint32_t h,VkImageUsageFlags u,VkImage&im,VkDeviceMemory&m,VkImageView&v){VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};c.imageType=VK_IMAGE_TYPE_2D;c.format=VK_FORMAT_R8G8B8A8_UNORM;c.extent={w,h,1};c.mipLevels=1;c.arrayLayers=1;c.samples=VK_SAMPLE_COUNT_1_BIT;c.tiling=VK_IMAGE_TILING_OPTIMAL;c.usage=u;
    VK(vkCreateImage(dev,&c,nullptr,&im));VkMemoryRequirements r;vkGetImageMemoryRequirements(dev,im,&r);VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=r.size;ai.memoryTypeIndex=type(r.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK(vkAllocateMemory(dev,&ai,nullptr,&m));VK(vkBindImageMemory(dev,im,m,0));VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};vc.image=im;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.format=c.format;vc.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};VK(vkCreateImageView(dev,&vc,nullptr,&v));};
  VkImage inI,outI;VkDeviceMemory inM,outM;VkImageView inV,outV;
  image(iw,ih,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,inI,inM,inV);
  image(ow,oh,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,outI,outM,outV);
  VkBuffer upB,downB;VkDeviceMemory upM,downM;void*upP,*downP;buffer(pic.size(),upB,upM,&upP);buffer(size_t(ow)*oh*4,downB,downM,&downP);std::memcpy(upP,pic.data(),pic.size());
  VkSampler smp[2];for(int i=0;i<2;i++){VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};s.magFilter=s.minFilter=i?VK_FILTER_NEAREST:VK_FILTER_LINEAR;s.addressModeU=s.addressModeV=s.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;s.maxLod=0;VK(vkCreateSampler(dev,&s,nullptr,&smp[i]));}
  VkDescriptorSetLayoutBinding lb[2]={{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT},{1,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT}};
  VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};lc.bindingCount=2;lc.pBindings=lb;VkDescriptorSetLayout dl;VK(vkCreateDescriptorSetLayout(dev,&lc,nullptr,&dl));
  VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT,0,20};VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=1;plc.pSetLayouts=&dl;plc.pushConstantRangeCount=1;plc.pPushConstantRanges=&pcr;VkPipelineLayout pl;VK(vkCreatePipelineLayout(dev,&plc,nullptr,&pl));
  VkDescriptorPoolSize ps[2]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,2}};VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pc.maxSets=2;pc.poolSizeCount=2;pc.pPoolSizes=ps;VkDescriptorPool pool;VK(vkCreateDescriptorPool(dev,&pc,nullptr,&pool));
  VkDescriptorSet set[2];for(int i=0;i<2;i++){VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};sa.descriptorPool=pool;sa.descriptorSetCount=1;sa.pSetLayouts=&dl;VK(vkAllocateDescriptorSets(dev,&sa,&set[i]));
    VkDescriptorImageInfo a{smp[i],inV,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},b{VK_NULL_HANDLE,outV,VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w[2]{};for(int k=0;k<2;k++){w[k].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w[k].dstSet=set[i];w[k].dstBinding=k;w[k].descriptorCount=1;w[k].descriptorType=lb[k].descriptorType;}w[0].pImageInfo=&a;w[1].pImageInfo=&b;vkUpdateDescriptorSets(dev,2,w,0,nullptr);}
  VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};qp.queryType=VK_QUERY_TYPE_TIMESTAMP;qp.queryCount=2;VkQueryPool tq;VK(vkCreateQueryPool(dev,&qp,nullptr,&tq));
  VkCommandPoolCreateInfo cpc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};cpc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;VkCommandPool cpool;VK(vkCreateCommandPool(dev,&cpc,nullptr,&cpool));
  VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ca.commandPool=cpool;ca.commandBufferCount=1;VkCommandBuffer cb;VK(vkAllocateCommandBuffers(dev,&ca,&cb));
  VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence;VK(vkCreateFence(dev,&fci,nullptr,&fence));
  auto begin=[&]{VK(vkResetCommandBuffer(cb,0));VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};VK(vkBeginCommandBuffer(cb,&bi));};
  auto submit=[&]{VK(vkEndCommandBuffer(cb));VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&cb;VK(vkQueueSubmit(q,1,&si,fence));VK(vkWaitForFences(dev,1,&fence,VK_TRUE,~0ull));VK(vkResetFences(dev,1,&fence));};
  auto barrier=[&](VkImage im,VkImageLayout from,VkImageLayout to,VkAccessFlags sa,VkAccessFlags da,VkPipelineStageFlags ss,VkPipelineStageFlags ds){VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.oldLayout=from;b.newLayout=to;b.srcAccessMask=sa;b.dstAccessMask=da;b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=im;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};vkCmdPipelineBarrier(cb,ss,ds,0,0,nullptr,0,nullptr,1,&b);};
  begin();
  barrier(inI,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy cp{};cp.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};cp.imageExtent={iw,ih,1};vkCmdCopyBufferToImage(cb,upB,inI,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&cp);
  barrier(inI,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  barrier(outI,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,0,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  submit();
  struct{float px,py,ow,oh,sharp;}push{1.f/iw,1.f/ih,float(ow),float(oh),0.5f};
  const uint32_t per=10;
  for(int a=8;a<argc;a++){
    std::string spec=argv[a];auto c1=spec.find(':'),c2=spec.rfind(':');std::string name=spec.substr(0,c1),file=spec.substr(c1+1,c2-c1-1);int near=spec.substr(c2+1)=="near";
    auto code=slurp(file.c_str());VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};sm.codeSize=code.size();sm.pCode=(const uint32_t*)code.data();VkShaderModule mod;VK(vkCreateShaderModule(dev,&sm,nullptr,&mod));
    VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};cpi.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,mod,"main"};cpi.layout=pl;VkPipeline pipe;VK(vkCreateComputePipelines(dev,VK_NULL_HANDLE,1,&cpi,nullptr,&pipe));
    std::vector<double> t;
    for(uint32_t r=0;r<reps+2;r++){
      begin();vkCmdResetQueryPool(cb,tq,0,2);vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pl,0,1,&set[near],0,nullptr);vkCmdPushConstants(cb,pl,VK_SHADER_STAGE_COMPUTE_BIT,0,20,&push);
      vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,tq,0);
      for(uint32_t k=0;k<per;k++){vkCmdDispatch(cb,(ow+7)/8,(oh+7)/8,1);barrier(outI,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);}
      vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,tq,1);submit();
      uint64_t ts[2];VK(vkGetQueryPoolResults(dev,tq,0,2,sizeof ts,ts,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
      if(r>=2)t.push_back(double(ts[1]-ts[0])*period/1e6/per);}
    std::sort(t.begin(),t.end());
    // one output for looking at
    begin();barrier(outI,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy dn{};dn.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};dn.imageExtent={ow,oh,1};vkCmdCopyImageToBuffer(cb,outI,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,downB,1,&dn);
    barrier(outI,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);submit();
    std::ofstream(dump+name+".rgba",std::ios::binary).write((const char*)downP,size_t(ow)*oh*4);
    std::printf("%s median_ms=%.4f min_ms=%.4f max_ms=%.4f reps=%zu\n",name.c_str(),t[t.size()/2],t.front(),t.back(),t.size());std::fflush(stdout);
    vkDestroyPipeline(dev,pipe,nullptr);vkDestroyShaderModule(dev,mod,nullptr);}
  vkDeviceWaitIdle(dev);return 0;}
