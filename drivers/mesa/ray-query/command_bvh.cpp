// SPDX-License-Identifier: MIT
#include "command_bvh.h"
#include "vk_dispatch_table.h"
#include "command_bvh_spv.h"
#ifdef COMMAND_MESA_ORDER_KERNEL
#include "command_order_spv.h"
#include "compute/order_steps.h"
#ifdef COMMAND_SAH_LEVELS
#include "compute/sah_capacity.h"
#endif
#ifdef COMMAND_WIDE
#include "compute/order.h"
#endif
#endif
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace {
using API = vk_device_dispatch_table;
using Info = VkAccelerationStructureBuildGeometryInfoKHR;
using Range = VkAccelerationStructureBuildRangeInfoKHR;
struct Params {
   VkDeviceAddress target, data, indices, transform;
   uint32_t count, capacity, leafWord, stride, tempWord, kind, geometry, first, size;
   uint32_t vertexStride, vertexBase, indexBits, level, start, addrHeader, vertexEncoding;
};
static_assert(offsetof(Params, addrHeader)==88);
constexpr uint32_t TRI=0, BOX=1, INST=2, AABB=3;
struct State { VkPipelineLayout layout; VkPipeline pipeline; VkPipeline sorted; };
std::mutex lock;
std::unordered_map<VkDevice, State> pipelines;

VkResult prepare(const API &api, VkDevice d, State &out) {
   std::lock_guard<std::mutex> guard(lock);
   auto &s=pipelines[d];
   if (!s.layout) {
      VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Params)};
      VkPipelineLayoutCreateInfo l{};
      l.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      l.pushConstantRangeCount=1;
      l.pPushConstantRanges=&range;
      auto r=api.CreatePipelineLayout(d,&l,nullptr,&s.layout);
      if (r!=VK_SUCCESS) { s.layout=VK_NULL_HANDLE; return r; }
   }
   auto create = [&](VkPipeline &pipeline,const uint32_t *code,size_t bytes)->VkResult {
      VkShaderModuleCreateInfo m{};
      m.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
      m.pCode=code;
      m.codeSize=bytes;
      VkComputePipelineCreateInfo ci{};
      ci.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
      ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
      ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
      ci.stage.pName="main";
      ci.layout=s.layout;
      auto r=api.CreateShaderModule(d,&m,nullptr,&ci.stage.module);
      if (r!=VK_SUCCESS) return r;
      r=api.CreateComputePipelines(d,VK_NULL_HANDLE,1,&ci,nullptr,&pipeline);
      api.DestroyShaderModule(d,ci.stage.module,nullptr);
      if(r!=VK_SUCCESS)pipeline=VK_NULL_HANDLE;
      return r;
   };
   if (!s.pipeline) {
      VkResult r=create(s.pipeline,command_bvh_spv,sizeof(command_bvh_spv));
      if(r!=VK_SUCCESS)return r;
   }
#ifdef COMMAND_MESA_ORDER_KERNEL
#ifdef COMMAND_WIDE
   const char *off=std::getenv("COMMAND_QUERY_UNSORTED");
   bool enabled=!off || std::strcmp(off,"1");
#else
   const char *order=std::getenv("COMMAND_MESA_ORDER");
   bool enabled=order && !std::strcmp(order,"1");
#endif
   if(enabled && !s.sorted) {
      VkResult r=create(s.sorted,command_order_spv,sizeof(command_order_spv));
      if(r!=VK_SUCCESS)return r;
   }
#endif
   out=s;
#ifdef COMMAND_MESA_ORDER_KERNEL
   if(!enabled)out.sorted=VK_NULL_HANDLE;
#endif
   return VK_SUCCESS;
}
const VkAccelerationStructureGeometryKHR &geom(const Info &info,uint32_t i) {
   return info.pGeometries?info.pGeometries[i]:*info.ppGeometries[i];
}
// Build a deterministic, balanced binary tree over primitive order. Hardware
// RT instructions, shaderInt64 and CPU reads of application buffers are unnecessary.
uint64_t layout(Params &p, const Info &info,const uint32_t *counts,const Range *ranges) {
   bool top=info.type==VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
   p.geometry=top?INST:info.geometryCount && geom(info,0).geometryType==VK_GEOMETRY_TYPE_AABBS_KHR?AABB:TRI;
#ifdef COMMAND_WIDE
   // Keep every instance header and inverse transform row 16-byte aligned.
   constexpr uint32_t instanceWords=32;
#else
   constexpr uint32_t instanceWords=30;
#endif
   p.stride=top?instanceWords:p.geometry==AABB?8:12;
   uint64_t n=0;
   for (uint32_t g=0;g<info.geometryCount;g++) n+=counts?counts[g]:ranges[g].primitiveCount;
   if(n>(1u<<23)) return 0;
   p.count=static_cast<uint32_t>(n);
   p.capacity=2;
   while(p.capacity<p.count) p.capacity*=2;
#ifdef COMMAND_SAH_LEVELS
   if(!top && (info.flags & VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR))
      p.capacity=command_order::traceCapacity(p.count,p.capacity,COMMAND_SAH_LEVELS);
#endif
#ifdef COMMAND_WIDE
   p.leafWord=16*p.capacity;
#else
   p.leafWord=10+14*(p.capacity-1);
#endif
   p.tempWord=p.leafWord+p.stride*p.count;
   return (p.tempWord+12ull*p.capacity)*4;
}
void barrier(const API &api,VkCommandBuffer cb) {
   VkMemoryBarrier b{};
   b.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   b.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;
   b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
   api.CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                          0,1,&b,0,nullptr,0,nullptr);
}
void dispatch(const API &api,const State &s,VkCommandBuffer cb,Params &p) {
   constexpr uint32_t batch=65535*64;
   for (p.start=0;p.start<p.size;p.start+=batch) {
      api.CmdPushConstants(cb,s.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(p),&p);
      api.CmdDispatch(cb,(std::min(p.size-p.start,batch)+63)/64,1,1);
   }
}
// The low bit selects XY with an implicit Z of zero. Ignore any W component.
uint32_t encoding(VkFormat format) {
   switch(format) {
   case VK_FORMAT_R32G32B32_SFLOAT: return 0;
   case VK_FORMAT_R32G32B32A32_SFLOAT: return 0;
   case VK_FORMAT_R32G32_SFLOAT: return 1;
   case VK_FORMAT_R16G16_SFLOAT: return 3;
   case VK_FORMAT_R16G16B16_SFLOAT: return 2;
   case VK_FORMAT_R16G16B16A16_SFLOAT: return 2;
   case VK_FORMAT_R16G16_SNORM: return 5;
   case VK_FORMAT_R16G16B16_SNORM: return 4;
   case VK_FORMAT_R16G16B16A16_SNORM: return 4;
   case VK_FORMAT_R8G8_SNORM: return 7;
   case VK_FORMAT_R8G8B8_SNORM: return 6;
   case VK_FORMAT_R8G8B8A8_SNORM: return 6;
   case VK_FORMAT_R64G64_SFLOAT: return 9;
   case VK_FORMAT_R64G64B64_SFLOAT: return 8;
   case VK_FORMAT_R64G64B64A64_SFLOAT: return 8;
   default: return UINT32_MAX;
   }
}
bool input(Params &p,const VkAccelerationStructureGeometryKHR &g,const Range &r,uint32_t id) {
   p.size=r.primitiveCount;
   p.geometry=id|((g.flags&VK_GEOMETRY_OPAQUE_BIT_KHR)?0x80000000u:0u);
   p.level=0;
   p.indexBits=0;
   p.transform=0;
   if(g.geometryType==VK_GEOMETRY_TYPE_INSTANCES_KHR) {
      p.kind=INST;
      p.data=g.geometry.instances.data.deviceAddress+r.primitiveOffset;
      p.indexBits=g.geometry.instances.arrayOfPointers;
   } else if(g.geometryType==VK_GEOMETRY_TYPE_AABBS_KHR) {
      p.kind=AABB;
      p.data=g.geometry.aabbs.data.deviceAddress+r.primitiveOffset;
      p.vertexStride=g.geometry.aabbs.stride/4;
   } else {
      p.kind=TRI;
      const auto &t=g.geometry.triangles;
      p.vertexEncoding=encoding(t.vertexFormat);
      if(p.vertexEncoding==UINT32_MAX || t.vertexStride>UINT32_MAX) return false;
      p.vertexStride=uint32_t(t.vertexStride);
      p.data=t.vertexData.deviceAddress;
      p.vertexBase=r.firstVertex;
      if (t.transformData.deviceAddress) p.transform=t.transformData.deviceAddress+r.transformOffset;
      if(t.indexType==VK_INDEX_TYPE_NONE_KHR) p.data+=r.primitiveOffset;
      else {
         if(t.indexType!=VK_INDEX_TYPE_UINT16 && t.indexType!=VK_INDEX_TYPE_UINT32) return false;
         p.indexBits=t.indexType==VK_INDEX_TYPE_UINT16?16:32;
         p.indices=t.indexData.deviceAddress+r.primitiveOffset;
         p.level=(p.indices&2u)>>1;
         p.indices&=~VkDeviceAddress(3);
      }
   }
   return true;
}
} // namespace

bool command_bvh_vertex_format(VkFormat format) {return encoding(format)!=UINT32_MAX;}
bool command_bvh_enabled() {
   const char *v=std::getenv("COMMAND_MESA_COMPUTE_AS");
   return v && !std::strcmp(v,"1");
}
void command_bvh_sizes(const Info *info,const uint32_t *counts,
                       VkAccelerationStructureBuildSizesInfoKHR *sizes) {
   Params p{};
   sizes->accelerationStructureSize=layout(p,*info,counts,nullptr);
   sizes->buildScratchSize=sizes->updateScratchSize=0;
}
VkResult command_bvh_record(VkDevice d,const API *table,VkCommandBuffer cb,uint32_t n,
                            const Info *infos,const Range *const *ranges,bool addrHeader) {
   if(!n) return VK_SUCCESS;
   const API &api=*table;
   State s{};
   VkResult result=prepare(api,d,s);
   if(result!=VK_SUCCESS) return result;
   api.CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,s.pipeline);
   barrier(api,cb);
   for(uint32_t i=0;i<n;i++) {
      Params p{};
      const auto &info=infos[i];
      if(!layout(p,info,nullptr,ranges[i])) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
      const auto type=p.geometry;
      p.addrHeader=addrHeader;
#ifdef COMMAND_AUXILIARY
      // The comparison layer can retain native acceleration structures for
      // ray pipelines and mirror them for compute-only inline queries.
      if (addrHeader && type==INST) {
         const char *mode=std::getenv("COMMAND_AUXILIARY");
         if(mode&&!std::strcmp(mode,"1"))p.addrHeader=2;
      }
#endif
      VkAccelerationStructureDeviceAddressInfoKHR ai{};
      ai.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
      ai.accelerationStructure=info.dstAccelerationStructure;
      p.target=api.GetAccelerationStructureDeviceAddressKHR(d,&ai);
      if(!p.target) return VK_ERROR_INITIALIZATION_FAILED;
      for(uint32_t j=0;j<info.geometryCount;j++) {
         if (!ranges[i][j].primitiveCount) continue;
         if(!input(p,geom(info,j),ranges[i][j],j) || p.kind!=type)
            return VK_ERROR_FORMAT_NOT_SUPPORTED;
         dispatch(api,s,cb,p);
         p.first+=p.size;
      }
      p.kind=BOX;
      p.geometry=type;
      uint32_t firstLevel=p.capacity/2;
#ifdef COMMAND_MESA_ORDER_KERNEL
      const bool order=s.sorted && (type==TRI || type==AABB) && p.count>=128 && p.count<=(1u<<20);
      // Both ordering modes now consume leaf bounds directly.
      if(order)firstLevel=0;
#endif
      for(p.level=firstLevel;p.level;p.level/=2) {
         barrier(api,cb);
         p.size=p.level;
         dispatch(api,s,cb,p);
#ifdef COMMAND_BVH_TAIL_LANES
         if(p.level<=COMMAND_BVH_TAIL_LANES)break;
#endif
      }
#ifdef COMMAND_MESA_ORDER_KERNEL
      if(order) {
         barrier(api,cb);
         api.CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,s.sorted);
         command_order::Pass pass{p.target,p.count,p.capacity,0,0,0,firstLevel?0u:addrHeader?2u:1u,type};
#ifdef COMMAND_TEMPORAL
         // This tag covers the current build only. No previous geometry
         // or device address is retained across rebuilds.
         if(type==TRI && pass.header){
            bool opaque=true;
            for(uint32_t g=0;g<info.geometryCount;g++)
               if(ranges[i][g].primitiveCount && !(geom(info,g).flags&VK_GEOMETRY_OPAQUE_BIT_KHR))
                  opaque=false;
            pass.header|=opaque?12u:8u;
         }
#endif
         uint32_t dispatches=0;
         command_order::schedule(pass,info.flags,[&](uint32_t count) {
            api.CmdPushConstants(cb,s.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pass),&pass);
            api.CmdDispatch(cb,(count+127)/128,1,1);
            barrier(api,cb);
            ++dispatches;
         });
         api.CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,s.pipeline);
#ifdef COMMAND_WIDE
         order::observed(p.count,dispatches);
#endif
         static std::atomic_bool logged{};
         if(std::getenv("COMMAND_MESA_RT_LOG")&&!logged.exchange(true))
            std::fprintf(stderr,"COMMAND_MESA_RT event=ordered primitives=%u dispatches=%u prefit=%u\n",p.count,dispatches,firstLevel);
      }
#endif
      static std::atomic_uint64_t events[4]{};
      const auto k=++events[type];
      if(!(k&(k-1)) && std::getenv("COMMAND_MESA_RT_LOG"))
         std::fprintf(stderr,"COMMAND_MESA_RT event=compute_as n=%llu kind=%u count=%u capacity=%u\n",
            static_cast<unsigned long long>(k),type,p.count,p.capacity);
   }
   barrier(api,cb);
   return VK_SUCCESS;
}
void command_bvh_finish(VkDevice d,const API *table) {
   std::lock_guard<std::mutex> guard(lock);
   auto it=pipelines.find(d);
   if(it==pipelines.end()) return;
   auto s=it->second;
   if(s.sorted) table->DestroyPipeline(d,s.sorted,nullptr);
   if(s.pipeline) table->DestroyPipeline(d,s.pipeline,nullptr);
   if(s.layout) table->DestroyPipelineLayout(d,s.layout,nullptr);
   pipelines.erase(it);
}
