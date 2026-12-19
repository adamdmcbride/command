// SPDX-License-Identifier: MIT
// Emit the device-side builder for the pinned Mesa traversal ABI.
#include <cstdio>
#include <string>
int main() {
   const char *preamble=R"glsl(#version 460
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_buffer_reference2 : require
layout(local_size_x=64) in;
layout(buffer_reference, std430, buffer_reference_align=4) buffer Words { uint w[]; };
layout(push_constant, std430) uniform Args {
   uvec2 target, data, indices, transform;
   uint count, capacity, leafWord, stride, tempWord, kind, geometry, first, size;
   uint vertexStride, vertexBase, indexBits, level, start, addrHeader, vertexEncoding;
} a;

const uint TRI=0, BOX=1, INST=2, AABB=3;
const float BIG=3.402823466e38;
const uint INVALID=0xffffffffu;
struct Bounds { vec3 lo; vec3 hi; };
Bounds emptyBox() { return Bounds(vec3(BIG),vec3(-BIG)); }
bool activeBox(Bounds b) { return !isnan(b.lo.x) && b.lo.x<=b.hi.x; }
vec3 get3(Words buf, uint off) {
   return uintBitsToFloat(uvec3(buf.w[off],buf.w[off+1],buf.w[off+2]));
}
void put3(Words buf,uint off,vec3 v) {
   buf.w[off]=floatBitsToUint(v.x);
   buf.w[off+1]=floatBitsToUint(v.y);
   buf.w[off+2]=floatBitsToUint(v.z);
}
Bounds loadBox(Words buf,uint off) { return Bounds(get3(buf,off),get3(buf,off+3)); }
void storeBox(Words buf,uint off,Bounds b) {
   put3(buf,off,b.lo);
   put3(buf,off+3,b.hi);
}
// Store matrices in the row order consumed by the shared NIR walker.
mat4 loadMatrix(Words buf, uint off) {
   mat4 m=mat4(1);
   for (uint i=0;i<3;i++) m[i]=vec4(get3(buf,off+i*4),uintBitsToFloat(buf.w[off+i*4+3]));
   return transpose(m);
}
void putMatrix(Words buf, uint off,mat4 m) {
   m=transpose(m);
   for(uint i=0;i<3;i++) {
      put3(buf,off+i*4,m[i].xyz);
      buf.w[off+i*4+3]=floatBitsToUint(m[i].w);
   }
}
// Every Vulkan instance transform is affine. Evaluate the 3x3 adjugate
// and its translation before the common scale, with explicit FMA order.
vec3 cofactor(vec3 a,vec3 b){
   precise vec3 neg=a.zxy*b.yzx;
   precise vec3 result=fma(a.yzx,b.zxy,-neg);
   return result;
}
float inner3(vec3 a,vec3 b){
   precise float tail=a.z*b.z;
   precise float result=fma(a.x,b.x,fma(a.y,b.y,tail));
   return result;
}
mat4 inverseAffine(mat4 m){
   vec3 a=cofactor(m[1].xyz,m[2].xyz);
   vec3 b=cofactor(m[2].xyz,m[0].xyz);
   vec3 c=cofactor(m[0].xyz,m[1].xyz);
   float det=inner3(a,m[0].xyz);
   precise float approx=1.0/det;
   if(isinf(approx)||isnan(approx)||approx==0.0)return inverse(m);
   // Correct the error in a device reciprocal before scaling the adjugate.
   precise float r=fma(approx,fma(-det,approx,1.0),approx);
   vec3 t=m[3].xyz;
   return transpose(mat4(vec4(a,-inner3(a,t))*r,vec4(b,-inner3(b,t))*r,
                         vec4(c,-inner3(c,t))*r,vec4(0,0,0,1)));
}
Bounds instanceNode(Words outBuf,uint leaf,uint index) {
   Words data=Words(a.data);
   uint base=index*16;
   if(a.indexBits!=0) {
      data=Words(uvec2(data.w[index*2],data.w[index*2+1]));
      base=0;
   }
   uvec2 ptr=uvec2(data.w[base+14],data.w[base+15]);
   if(all(equal(ptr,uvec2(0)))) return emptyBox();
#ifdef COMMAND_AUXILIARY
   // Native instance references are opaque. Look them up in the immutable
   // sorted address snapshot following this top-level build's scratch area.
   if(a.addrHeader==2) {
      uint table=a.tempWord+12*a.capacity;
      uint lo=0,hi=outBuf.w[table];
      uvec2 mirror=uvec2(0);
      while(lo<hi) {
         uint mid=(lo+hi)>>1, k=table+1+4*mid;
         uvec2 key=uvec2(outBuf.w[k],outBuf.w[k+1]);
         if(all(equal(key,ptr))) {
            mirror=uvec2(outBuf.w[k+2],outBuf.w[k+3]);break;
         }
         if(key.y<ptr.y||(key.y==ptr.y&&key.x<ptr.x))lo=mid+1;
         else hi=mid;
      }
      if(all(equal(mirror,uvec2(0))))return emptyBox();
      ptr=mirror;
   }
#endif
   Bounds child=loadBox(Words(ptr),0);
   if(!activeBox(child)) return emptyBox();
   mat4 forward=loadMatrix(data,base);
   uint flags=data.w[base+13];
   uint packedFlags=(flags&0xffffffu) |
      ((flags&0x4000000u)!=0?0x80000000u:0u) |
      ((flags&0x8000000u)==0?0x40000000u:0u) |
      ((flags&0x1000000u)!=0?0x20000000u:0u) |
      ((flags&0x2000000u)!=0?0x10000000u:0u);
#ifdef COMMAND_WIDE
   // The query already holds world-space origin, direction and reciprocal
   // on entry. Identity instances can use them without another matrix read.
   if(forward==mat4(1.0))packedFlags|=0x01000000u;
#ifdef COMMAND_TEMPORAL
   // Spare instance bits carry triangle-only and effective opaque status.
   uint traits=Words(ptr).w[12];
   if((traits&8u)!=0){
      packedFlags|=0x02000000u;
      if((packedFlags&0x40000000u)!=0u && ((traits&4u)!=0 || (packedFlags&0x80000000u)!=0u))
         packedFlags|=0x04000000u;
   }
#endif
#endif
   outBuf.w[leaf]=ptr.x;
   outBuf.w[leaf+1]=ptr.y;
   outBuf.w[leaf+2]=data.w[base+12];
   outBuf.w[leaf+3]=packedFlags;
   putMatrix(outBuf,leaf+4,inverseAffine(forward));
   outBuf.w[leaf+17]=index;
   putMatrix(outBuf,leaf+18,forward);
   vec3 center=(child.lo+child.hi)*0.5;
   vec3 extent=(child.hi-child.lo)*0.5;
   center=(forward*vec4(center,1)).xyz;
   extent=abs(forward[0].xyz)*extent.x+abs(forward[1].xyz)*extent.y+abs(forward[2].xyz)*extent.z;
   return Bounds(center-extent,center+extent);
}
uint vertexIndex(uint i) {
   if(a.indexBits==0) return i;
   Words indices=Words(a.indices);
   if(a.indexBits==32) return indices.w[i];
   uint pos=i+a.level;
   return (indices.w[pos/2] >> ((pos%2)*16)) & 65535;
}
// Convert binary64 input without requiring Float64 in an application's device.
// Round to nearest, ties to even, including the binary32 subnormal range.
float from64(uint lo,uint hi) {
   uint sign=hi&0x80000000u,exp=(hi>>20)&2047u;
   uint mant=hi&0xfffffu;
   if(exp==2047u) return uintBitsToFloat(sign|((mant|lo)==0u?0x7f800000u:0x7fc00000u));
   if(exp>1150u)return uintBitsToFloat(sign|0x7f800000u);
   if(exp<873u)return uintBitsToFloat(sign);
   uint sig=((mant|0x100000u)<<3)|(lo>>29);
   uint shift=exp<897u?897u-exp:0u;
   uint value=shift==0u?((exp-896u)<<23)+(sig&0x7fffffu):(sig>>shift);
   uint halfBit=shift==0u?(lo>>28)&1u:(sig>>(shift-1u))&1u;
   uint tail=shift==0u?lo&0xfffffffu:((sig&((1u<<(shift-1u))-1u))|(lo&0x1fffffffu));
   value+=halfBit&uint(tail!=0u||(value&1u)!=0u);
   return uintBitsToFloat(sign|value);
}
vec3 vertex(uint v) {
   uint encoding=a.vertexEncoding;
   // Byte strides and offsets also cover packed three-component vertices.
   uint offset=v*a.vertexStride+(a.data.x&3u);
   Words buf=Words(a.data&uvec2(~3u,~0u));
   if(encoding==0u)return get3(buf,offset/4);
   vec3 result=vec3(0);
   uint width=encoding>>1;
   for(uint j=0;j<3u-(encoding&1u);j++){
      uint word=buf.w[offset/4];
      uint bits=word>>((offset&3u)*8u);
      if(width==0u){result[j]=uintBitsToFloat(word);offset+=4;}
      else if(width==1u){result[j]=unpackHalf2x16(bits).x;offset+=2;}
      else if(width==2u){result[j]=unpackSnorm2x16(bits).x;offset+=2;}
      else if(width==3u){result[j]=unpackSnorm4x8(bits).x;offset+=1;}
      else {result[j]=from64(word,buf.w[offset/4+1]);offset+=8;}
   }
   return result;
}
Bounds triangleNode(Words outBuf,uint leaf,uint index) {
   Bounds b=emptyBox();
   mat4 m=mat4(1);
   if(any(notEqual(a.transform,uvec2(0)))) m=loadMatrix(Words(a.transform),0);
   for(uint j=0;j<3;j++) {
      uint v=a.vertexBase+vertexIndex(index*3+j);
      vec3 p=vertex(v);
      if(isnan(p.x)) return emptyBox();
      p=(m*vec4(p,1)).xyz;
      put3(outBuf,leaf+j*3,p);
      b.lo=min(b.lo,p);
      b.hi=max(b.hi,p);
   }
   outBuf.w[leaf+10]=index;
   outBuf.w[leaf+11]=a.geometry;
   return b;
}
// Nodes are a binary heap numbered from 1. Temporary bounds occupy the
// tail of the allocation. Small levels can finish in one workgroup.
#ifdef COMMAND_WIDE
uint boxWord(uint i) { return 16*i; }
#else
uint boxWord(uint i) { return 10+(i-1)*14; }
#endif
uint boundsWord(uint i) { return a.tempWord+i*6; }
#ifdef COMMAND_SHARED_TAIL
shared Bounds row[128];
shared uint visibility[128];
)glsl";
   // The shared reduction fits one row per iteration. The original
   // single-level kernel inlines the same body to preserve its SPIR-V.
   const char *fitBody=R"glsl(
   uint off=boxWord(parent);
   Bounds both=emptyBox();
   for(uint k=0;k<2;k++) {
      uint child=parent*2+k;
      Bounds b=emptyBox();
      uint link=INVALID;
      if(child<a.capacity+a.count) {
#ifdef COMMAND_SHARED_TAIL
         if(level!=a.level)b=row[child];
         else
#endif
            b=loadBox(dst,boundsWord(child));
         if(activeBox(b)){
            link=child<a.capacity ? (boxWord(child)*4)|BOX :
                 ((a.leafWord+(child-a.capacity)*a.stride)*4)|a.geometry;
            both.lo=min(both.lo,b.lo);
            both.hi=max(both.hi,b.hi);
         }
      }
      // Keep the reduction tight. Round only the traversal bounds outward
      // so a grazing ray survives rounding of the slab intersection.
      if(link==INVALID) b.lo.x=uintBitsToFloat(0x7fc00000u);
      else if(a.geometry!=AABB){
         b.lo-=max(abs(b.lo),vec3(1.0))*1.1920928955078125e-7;
         b.hi+=max(abs(b.hi),vec3(1.0))*1.1920928955078125e-7;
      }
      storeBox(dst,off+k*6,b);
      dst.w[off+12+k]=link;
#ifdef COMMAND_WIDE
      uint mask=0;
      if(link!=INVALID){
         if(a.geometry!=INST)mask=255;
#ifdef COMMAND_SHARED_TAIL
         else if(level!=a.level)mask=visibility[child];
#endif
         else if(child<a.capacity){
            uint src=boxWord(child);
            mask=dst.w[src+14]|dst.w[src+15];
         }else mask=dst.w[(link>>2)+2]>>24;
      }
      dst.w[off+14+k]=mask;
#ifdef COMMAND_SHARED_TAIL
      combined|=mask;
#endif
#endif
   }
#ifdef COMMAND_SHARED_TAIL
   if(a.level<=64){
      row[parent]=both;
      visibility[parent]=combined;
   }else
#endif
      storeBox(dst,boundsWord(parent),both);
   if(parent==1) {
      storeBox(dst,0,both);
      uint bytes=(a.tempWord+12*a.capacity)*4;
      dst.w[6]=a.addrHeader!=0 ? a.target.x : bytes;
      dst.w[7]=a.addrHeader!=0 ? a.target.y : bytes+56+(a.geometry==INST ? a.count*8 : 0);
      dst.w[8]=a.geometry==INST ? a.count : 0;
      dst.w[9]=a.leafWord*4;
#ifdef COMMAND_TEMPORAL
      // Also invalidate when an ordered allocation is rebuilt without sorting.
      dst.w[12]=0;
#endif
#ifdef COMMAND_COMPACT_BVH
      // A rebuild can replace a previously ordered BLAS in the same allocation.
      dst.w[10]=0; dst.w[11]=0;
#endif
   }
)glsl";
   std::string shader=preamble;
   shader+=R"glsl(
void fit(Words dst,uint level,uint i) {
   uint parent=level+i;
   uint combined=0;
)glsl";
   shader+=fitBody;
   shader+=R"glsl(
}
#endif
void main() {
   uint i=gl_GlobalInvocationID.x+a.start;
#ifdef COMMAND_SHARED_TAIL
   if(a.kind!=BOX && i>=a.size)return;
#else
   if(i>=a.size)return;
#endif
   Words dst=Words(a.target);
   if(a.kind!=BOX) {
      uint idx=a.first+i, leaf=a.leafWord+idx*a.stride;
      Bounds b;
      if(a.kind==INST) b=instanceNode(dst,leaf,i);
      else if(a.kind==TRI) b=triangleNode(dst,leaf,i);
      else {
         b=loadBox(Words(a.data),i*a.vertexStride);
         if(isnan(b.lo.x)) b=emptyBox();
         storeBox(dst,leaf,b);
         dst.w[leaf+6]=i;
         dst.w[leaf+7]=a.geometry;
      }
      storeBox(dst,boundsWord(a.capacity+idx),b);
      return;
   }
#ifdef COMMAND_SHARED_TAIL
   // Each heap index has exactly one writer. The parents of the
   // preceding row never alias their children, so one barrier suffices.
   for(uint level=a.level;level!=0;level>>=1) {
      if(i<level)fit(dst,level,i);
      if(a.level>64||level==1)break;
      barrier();
   }
#else
   uint parent=a.level+i;
)glsl";
   shader+=fitBody;
   shader+=R"glsl(
#endif
}
)glsl";
   return std::fputs(shader.c_str(),stdout)<0;
}
