// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

// Private diagnostic ABI from the pinned lvp_acceleration_structure.h.
// Exercise the actual NIR walker independently of a driver's KHR builder.
// The public-API test builds the same scene through normal Vulkan commands.
namespace scene {
using Vec = std::array<float, 3>;
constexpr Vec vertices[] = {
   {-.35f,-1,4}, {.35f,-1,4}, {0,1,4},
   {-.35f,-1,2}, {.35f,-1,2}, {0,1,2}
};
constexpr Vec translations[] = {{0,0,0},{1,0,0},{0,0,-1}};
struct Bounds { Vec lo, hi; };
struct Header {
   Bounds bounds;
   uint32_t compacted, serialized, instances, leaves;
};
struct Box { Bounds bounds[2]; uint32_t children[2]; };
struct Triangle { Vec positions[3]; uint32_t padding, primitive, flags; };
struct Matrix { float row[3][4]; };
struct Instance {
   uint64_t address;
   uint32_t custom_mask, sbt_flags;
   Matrix inverse;
   uint32_t padding, index;
   Matrix forward;
};
struct Bottom { Header header; Box root; Triangle triangles[2]; };
struct Top { Header header; Box root, pair; Instance objects[3]; };
static_assert(sizeof(Header)==40 && sizeof(Box)==56 && sizeof(Triangle)==48);
static_assert(sizeof(Instance)==120 && offsetof(Instance,forward)==72);
static_assert(sizeof(Bottom)==192 && sizeof(Top)==512);
static_assert(offsetof(Bottom,root)==40 && offsetof(Top,root)==40);

inline Bounds join(Bounds a, const Bounds &b) {
   for (unsigned k=0;k<3;++k) {
      a.lo[k]=std::min(a.lo[k],b.lo[k]);
      a.hi[k]=std::max(a.hi[k],b.hi[k]);
   }
   return a;
}

inline void pack(uint8_t *bytes, uint64_t address) {
   Bottom bottom{};
   Top top{};
   constexpr uint32_t internal=1, instance=2;
   for (uint32_t i=0;i<2;i++) {
      auto &leaf=bottom.triangles[i];
      leaf.primitive=i;
      leaf.flags=1u<<31;  // opaque
      auto &bounds=bottom.root.bounds[i];
      bounds={vertices[i*3],vertices[i*3]};
      for (uint32_t k=0;k<3;++k) {
         auto p=vertices[i*3+k];
         leaf.positions[k]=p;
         bounds=join(bounds,{p,p});
      }
      bottom.root.children[i]=offsetof(Bottom,triangles)+sizeof(Triangle)*i;
   }
   bottom.header={join(bottom.root.bounds[0],bottom.root.bounds[1]),
                  sizeof(Bottom),0,0,offsetof(Bottom,triangles)};

   // Keep the nearer masked instance in the tree. A missed visibility
   // check incorrectly produces distance 1 for the ray at the origin.
   for (uint32_t i=0;i<3;i++) {
      auto &leaf=top.objects[i];
      leaf.address=address;
      leaf.index=i;
      leaf.custom_mask=(17u+i) | (i==2 ? 0u : 0xff000000u);
      leaf.sbt_flags=1u<<30;
      Bounds translated=bottom.header.bounds;
      for (uint32_t j=0;j<3;++j) {
         leaf.forward.row[j][j]=leaf.inverse.row[j][j]=1;
         leaf.forward.row[j][3]=translations[i][j];
         leaf.inverse.row[j][3]=-translations[i][j];
         translated.lo[j]+=translations[i][j];
         translated.hi[j]+=translations[i][j];
      }
      Box &parent=i==2 ? top.root : top.pair;
      const unsigned slot=i==2 ? 1 : i;
      parent.bounds[slot]=translated;
      parent.children[slot]=(offsetof(Top,objects)+sizeof(Instance)*i) | instance;
   }
   top.root.bounds[0]=join(top.pair.bounds[0],top.pair.bounds[1]);
   top.root.children[0]=offsetof(Top,pair) | internal;
   top.header={join(top.root.bounds[0],top.root.bounds[1]),sizeof(Top),0,3,offsetof(Top,objects)};
   std::memcpy(bytes,&bottom,sizeof(bottom));
   std::memcpy(bytes+sizeof(bottom),&top,sizeof(top));
}
} // namespace scene
