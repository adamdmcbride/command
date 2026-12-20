// SPDX-License-Identifier: MIT
#pragma once
// CPU test of the final GPU layout. The existing eight probe rays also run.
#include <cstdlib>
#include <cmath>
#include <limits>
#include <vector>
#ifdef COMMAND_SAH_LEVELS
#include "sah_capacity.h"
#include "leaf_shortcut.h"
#endif
namespace order_check {
inline unsigned count() {
   auto s=std::getenv("COMMAND_ORDER_COUNT");
   return s?unsigned(std::strtoul(s,nullptr,10)):0;
}
inline auto flags() {
   return std::getenv("COMMAND_ORDER_STATIC") ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR :
                                             VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
}
inline void scatter(uint8_t *data,unsigned n) {
#ifdef COMMAND_WIDE
   if(n>=2&&std::getenv("COMMAND_SHARED_EDGE")) {
      // Both center rays land exactly on the same horizontal edge.
      scene::Vec pair[]={{-.35f,0,2},{0,-1,2},{.35f,0,2},
                         {-.35f,0,2},{.35f,0,2},{0,1,2}};
      std::memcpy(data,pair,sizeof(pair));
   }
#endif
   const bool stretched=std::getenv("COMMAND_TEST_LONG_AXIS")!=nullptr;
   for(unsigned i=2;i<n;++i) {
      float x=float((i*179)%167)+8, y=float((i*23)%47), z=float((i*53)%19)+3;
      if(i%37==0){x=17;y=9;z=12;} // ties
      if(stretched)z=float(int((i*97)%n)-int(n/2))*64;
#ifdef COMMAND_PROCEDURAL_TEST
      scene::Bounds box={{x,-y,z},{x+1,-y+1,z+1}};
      if(i%79==0)box.lo[0]=NAN;
      std::memcpy(data+sizeof(box)*i,&box,sizeof(box));
#else
      scene::Vec tri[]={{x,y,z},{x+1,y,z},{x,y+1,z}};
      if(i%79==0)tri[0][0]=NAN; // inactive
      std::memcpy(data+sizeof(tri)*i,tri,sizeof(tri));
#endif
   }
}
#ifdef COMMAND_WIDE
#if defined(COMMAND_COMPACT_BVH) && !defined(COMMAND_PROCEDURAL_TEST)
// Read back the shader's actual pairs. Check bounds against the original
// binary nodes before trusting any image or timing measurements.
inline bool checkCompact(const uint8_t *data, unsigned cap, unsigned n) {
   uint32_t header[2];
   std::memcpy(header,data+40,sizeof(header));
   const size_t base=64ull*cap+48ull*n+24ull*cap;
   if(header[0]*16ull!=base || header[1]!=(cap>=512?cap/4:0))return false;
   unsigned used=0;
   for(unsigned i=1;i<header[1];++i) {
      uint32_t words[8];
      scene::Box box;
      std::memcpy(words,data+base+32ull*i,sizeof(words));
      std::memcpy(&box,data+64ull*i,sizeof(box));
      if(!words[3])continue;
      if((words[3]>>26)!=0 || (words[3]>>24)==0)return false;
      ++used;
      for(unsigned k=0;k<2;++k) {
         bool live=box.children[k]!=UINT32_MAX;
         if(live!=bool((words[3]>>(24+k))&1u))return false;
         if(!live)continue;
         if(box.children[k]!=64*(2*i+k)+1)return false;
         for(unsigned j=0;j<3;++j) {
            float origin;
            std::memcpy(&origin,&words[j],4);
            int exponent=int((words[3]>>(8*j))&255)-127;
            uint32_t q=words[4+j];
            if(exponent< -126 || exponent>117 || (q>>30)>1)return false;
            float lo=origin+std::ldexp(float((q>>30)==k?0u:q&1023u),exponent);
            float hi=origin+std::ldexp(float((q>>(10+10*k))&1023u),exponent);
            if(!std::isfinite(lo)||!std::isfinite(hi)||lo>box.bounds[k].lo[j]||
               hi<box.bounds[k].hi[j])return false;
         }
      }
   }
   if(header[1] && !used)return false;
   std::printf("COMPACT_PASS pairs=%u limit=%u\n",used,header[1]);
   return true;
}
#endif
inline bool checkMasks(const uint8_t *top) {
   const uint32_t expected[][2]={{129,0},{1,128},{0,0}};
   for(unsigned i=0;i<3;++i)
      if(std::memcmp(top+64*(i+1)+56,expected[i],8))return false;
   std::puts("MASK_PASS union=129 hidden=0 padding=0");
   return true;
}
#endif
inline bool verify(const uint8_t *vertices,const uint8_t *data,unsigned n) {
   using namespace scene;
   unsigned cap=2;
   while(cap<n)cap*=2;
#ifdef COMMAND_SAH_LEVELS
   if(flags() & VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR)
      cap=command_order::traceCapacity(n,cap,COMMAND_SAH_LEVELS);
#endif
   auto offset=[](unsigned node)->size_t {
#ifdef COMMAND_WIDE
      return 64*node;
#else
      return sizeof(Header)+(node-1)*sizeof(Box);
#endif
   };
   const size_t leaf=offset(cap);
#if defined(COMMAND_COMPACT_BVH) && defined(COMMAND_WIDE) && !defined(COMMAND_PROCEDURAL_TEST)
   if(!checkCompact(data,cap,n))return false;
#endif
   std::vector<bool> seen(n);
   std::vector<Bounds> bounds(2*cap);
   std::vector<bool> valid(2*cap);
   for(unsigned node=cap-1;node!=0;--node) {
      Box box;
      std::memcpy(&box,data+offset(node),sizeof(Box));
      for(unsigned k=0;k<2;++k) {
         unsigned child=2*node+k;
         auto link=box.children[k];
#ifdef COMMAND_WIDE
         uint32_t mask;
         std::memcpy(&mask,data+offset(node)+56+k*4,4);
         if(mask!=(link==UINT32_MAX?0u:255u))return false;
#endif
         if(link==UINT32_MAX){
            if(valid[child]||!std::isnan(box.bounds[k].lo[0]))return false;
            continue;
         }
         if(child>=cap){
#ifdef COMMAND_PROCEDURAL_TEST
            constexpr size_t stride=sizeof(Bounds)+8;
            if(link<leaf+3 || (link-leaf-3)%stride)return false;
            auto id=(link-leaf-3)/stride;
            if(id>=n || seen[id])return false;
            seen[id]=true;
            auto payload=data+link-3;
            std::memcpy(&bounds[child],payload,sizeof(Bounds));
            uint32_t primitive,flags;
            std::memcpy(&primitive,payload+sizeof(Bounds),4);
            std::memcpy(&flags,payload+sizeof(Bounds)+4,4);
            if(primitive!=id || flags!=0x80000000u ||
               std::memcmp(payload,vertices+id*sizeof(Bounds),sizeof(Bounds)))return false;
#else
            if(link<leaf || (link-leaf)%sizeof(Triangle))return false;
            auto id=(link-leaf)/sizeof(Triangle);
            if(id>=n || seen[id])return false;
            seen[id]=true;
            Triangle t;
            std::memcpy(&t,data+link,sizeof(t));
            if(t.primitive!=id || std::memcmp(t.positions,vertices+id*sizeof(t.positions),sizeof(t.positions)))return false;
            auto &v=t.positions;
            if(std::isnan(v[0][0]))return false;
            bounds[child]=join(join({v[0],v[0]},{v[1],v[1]}),{v[2],v[2]});
#endif
            valid[child]=true;
         }else if(!valid[child])return false;
         else if(link!=offset(child)+1){
#if defined(COMMAND_SAH_LEVELS) && defined(COMMAND_WIDE)
            Box next;
            std::memcpy(&next,data+offset(child),sizeof(Box));
            if(!command_order::orderedShortcut(link,next.children[0],next.children[1]))return false;
#else
            return false;
#endif
         }
         auto padded=bounds[child];
#ifndef COMMAND_PROCEDURAL_TEST
         for(unsigned dim=0;dim<3;dim++){
            constexpr float eps=std::numeric_limits<float>::epsilon();
            padded.lo[dim]-=std::max(std::abs(padded.lo[dim]),1.f)*eps;
            padded.hi[dim]+=std::max(std::abs(padded.hi[dim]),1.f)*eps;
         }
#endif
         if(padded.lo!=box.bounds[k].lo || padded.hi!=box.bounds[k].hi)return false;
         bounds[node]=valid[node]?join(bounds[node],bounds[child]):bounds[child];
         valid[node]=true;
      }
   }
   for(unsigned i=0;i<n;++i)if(seen[i]!=(i<2 || i%79!=0))return false;
   if(std::getenv("COMMAND_TEST_LONG_AXIS")){
      float last=-std::numeric_limits<float>::infinity();
      for(unsigned child=cap;child<2*cap;child++)if(valid[child]){
         float key=bounds[child].lo[2]+bounds[child].hi[2];
         if(last>key)return false;
         last=key;
      }
      std::puts("AXIS_PASS monotonic=1");
   }
   Header header;
   std::memcpy(&header,data,sizeof(header));
   if(bounds[1].lo!=header.bounds.lo || bounds[1].hi!=header.bounds.hi)return false;
   std::printf("ORDER_PASS primitives=%u flags=%u\n",n,unsigned(flags()));
   return true;
}
}
