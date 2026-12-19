// Measurement only: compare BVH-shaped node loads through buffer device
// addresses, a bound storage buffer and a texel buffer on one GPU.
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#define VK(x) do{VkResult r_=(x); if(r_!=VK_SUCCESS){std::fprintf(stderr,"%s failed %d\n",#x,r_);std::exit(2);}}while(0)
static std::vector<uint32_t> spv(const char*f){std::ifstream s(f,std::ios::binary|std::ios::ate);if(!s)throw std::runtime_error(f);size_t n=s.tellg();s.seekg(0);std::vector<uint32_t> v(n/4);s.read((char*)v.data(),n);return v;}
int main(int argc,char**argv){
  uint32_t levels=argc>1?atoi(argv[1]):19, walks=argc>2?atoi(argv[2]):4, groups=argc>3?atoi(argv[3]):2048, reps=argc>4?atoi(argv[4]):7;
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.apiVersion=VK_API_VERSION_1_2;
  VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ic.pApplicationInfo=&app;VkInstance inst;VK(vkCreateInstance(&ic,nullptr,&inst));
  uint32_t n=0;vkEnumeratePhysicalDevices(inst,&n,nullptr);if(n!=1){std::fprintf(stderr,"devices=%u\n",n);return 3;}
  VkPhysicalDevice gpu;n=1;vkEnumeratePhysicalDevices(inst,&n,&gpu);
  VkPhysicalDeviceProperties pr;vkGetPhysicalDeviceProperties(gpu,&pr);
  std::printf("device=%s texel_max=%u period=%.3f\n",pr.deviceName,pr.limits.maxTexelBufferElements,pr.limits.timestampPeriod);
  uint64_t nodes=4ull<<levels, bytes=nodes*64;
  if(bytes/16>pr.limits.maxTexelBufferElements){std::fprintf(stderr,"too many texels\n");return 3;}
  float prio=1;VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qc.queueCount=1;qc.pQueuePriorities=&prio;
  VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};f12.bufferDeviceAddress=VK_TRUE;
  VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};dc.pNext=&f12;dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&qc;
  VkDevice dev;VK(vkCreateDevice(gpu,&dc,nullptr,&dev));VkQueue q;vkGetDeviceQueue(dev,0,0,&q);
  auto makeBuf=[&](VkDeviceSize sz,VkBufferUsageFlags u,VkBuffer&b,VkDeviceMemory&m,void**map){
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bc.size=sz;bc.usage=u;VK(vkCreateBuffer(dev,&bc,nullptr,&b));
    VkMemoryRequirements r;vkGetBufferMemoryRequirements(dev,b,&r);VkPhysicalDeviceMemoryProperties mp;vkGetPhysicalDeviceMemoryProperties(gpu,&mp);
    uint32_t t=0;for(;t<mp.memoryTypeCount;t++)if((r.memoryTypeBits>>t&1)&&(mp.memoryTypes[t].propertyFlags&(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))==(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))break;
    VkMemoryAllocateFlagsInfo fl{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};fl.flags=VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.pNext=&fl;ai.allocationSize=r.size;ai.memoryTypeIndex=t;VK(vkAllocateMemory(dev,&ai,nullptr,&m));
    VK(vkBindBufferMemory(dev,b,m,0));VK(vkMapMemory(dev,m,0,sz,0,map));};
  VkBuffer nb,ob;VkDeviceMemory nm,om;void*np,*op;
  makeBuf(bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT|VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,nb,nm,&np);
  uint32_t inv=groups*64;makeBuf(inv*4ull,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,ob,om,&op);
  {uint32_t*w=(uint32_t*)np,s=12345;for(uint64_t i=0;i<bytes/4;i++){s=s*1664525u+1013904223u;w[i]=s;}}
  VkBufferDeviceAddressInfo bai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};bai.buffer=nb;uint64_t addr=vkGetBufferDeviceAddress(dev,&bai);
  VkBufferViewCreateInfo vc{VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO};vc.buffer=nb;vc.format=VK_FORMAT_R32G32B32A32_UINT;vc.range=VK_WHOLE_SIZE;VkBufferView view;VK(vkCreateBufferView(dev,&vc,nullptr,&view));
  VkDescriptorSetLayoutBinding lb[3]={{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT},{1,VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT},{2,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT}};
  VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};lc.bindingCount=3;lc.pBindings=lb;VkDescriptorSetLayout dl;VK(vkCreateDescriptorSetLayout(dev,&lc,nullptr,&dl));
  VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT,0,16};VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=1;plc.pSetLayouts=&dl;plc.pushConstantRangeCount=1;plc.pPushConstantRanges=&pcr;VkPipelineLayout pl;VK(vkCreatePipelineLayout(dev,&plc,nullptr,&pl));
  VkDescriptorPoolSize ps[2]={{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2},{VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,1}};VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pc.maxSets=1;pc.poolSizeCount=2;pc.pPoolSizes=ps;VkDescriptorPool pool;VK(vkCreateDescriptorPool(dev,&pc,nullptr,&pool));
  VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};sa.descriptorPool=pool;sa.descriptorSetCount=1;sa.pSetLayouts=&dl;VkDescriptorSet set;VK(vkAllocateDescriptorSets(dev,&sa,&set));
  VkDescriptorBufferInfo b0{nb,0,VK_WHOLE_SIZE},b2{ob,0,VK_WHOLE_SIZE};
  VkWriteDescriptorSet wr[3]{};for(int i=0;i<3;i++){wr[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;wr[i].dstSet=set;wr[i].dstBinding=i;wr[i].descriptorCount=1;wr[i].descriptorType=lb[i].descriptorType;}
  wr[0].pBufferInfo=&b0;wr[1].pTexelBufferView=&view;wr[2].pBufferInfo=&b2;vkUpdateDescriptorSets(dev,3,wr,0,nullptr);
  VkPipeline pipe[3];const char*names[3]={"binary","wide4","texel"};
  for(int m=0;m<3;m++){auto code=spv((std::string("fetch")+char('0'+m)+".spv").c_str());VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};sm.codeSize=code.size()*4;sm.pCode=code.data();VkShaderModule mod;VK(vkCreateShaderModule(dev,&sm,nullptr,&mod));
    VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};cp.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,mod,"main"};cp.layout=pl;VK(vkCreateComputePipelines(dev,VK_NULL_HANDLE,1,&cp,nullptr,&pipe[m]));}
  VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};qp.queryType=VK_QUERY_TYPE_TIMESTAMP;qp.queryCount=2;VkQueryPool pool2;VK(vkCreateQueryPool(dev,&qp,nullptr,&pool2));
  VkCommandPoolCreateInfo cpc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};cpc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;VkCommandPool cpool;VK(vkCreateCommandPool(dev,&cpc,nullptr,&cpool));
  VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ca.commandPool=cpool;ca.commandBufferCount=1;VkCommandBuffer cb;VK(vkAllocateCommandBuffers(dev,&ca,&cb));
  VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence;VK(vkCreateFence(dev,&fc,nullptr,&fence));
  struct{uint32_t a[2],levels,walks;}push{{uint32_t(addr),uint32_t(addr>>32)},levels,walks};
  std::vector<double> t[3];std::vector<uint32_t> sums[3];
  for(uint32_t r=0;r<reps;r++)for(int k=0;k<3;k++){int m=(k+r)%3;
    VK(vkResetCommandBuffer(cb,0));VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};VK(vkBeginCommandBuffer(cb,&bi));
    vkCmdResetQueryPool(cb,pool2,0,2);vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipe[m]);vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pl,0,1,&set,0,nullptr);
    vkCmdPushConstants(cb,pl,VK_SHADER_STAGE_COMPUTE_BIT,0,16,&push);
    vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,pool2,0);vkCmdDispatch(cb,groups,1,1);vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,pool2,1);
    VK(vkEndCommandBuffer(cb));VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&cb;
    VK(vkResetFences(dev,1,&fence));VK(vkQueueSubmit(q,1,&si,fence));VK(vkWaitForFences(dev,1,&fence,VK_TRUE,30000000000ull));
    uint64_t ts[2];VK(vkGetQueryPoolResults(dev,pool2,0,2,16,ts,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
    t[m].push_back(double(ts[1]-ts[0])*pr.limits.timestampPeriod/1e6);
    uint32_t s=0;for(uint32_t i=0;i<inv;i++)s=s*31+((uint32_t*)op)[i];sums[m].push_back(s);}
  for(int m=0;m<3;m++){auto v=t[m];std::sort(v.begin(),v.end());std::printf("%s median_ms=%.3f min_ms=%.3f checksum=%08x\n",names[m],v[v.size()/2],v[0],sums[m][0]);}
  bool same=sums[0][0]==sums[1][0]&&sums[1][0]==sums[2][0];std::printf("results_identical=%d nodes=%llu loads=%llu\n",same,(unsigned long long)nodes,(unsigned long long)inv*walks*levels*4);
  return same?0:4;}
