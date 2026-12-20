// SPDX-License-Identifier: MIT
// Reorder fast-trace BLAS links without changing geometry or primitive IDs.
// The unused internal bounds area in the Mesa allocation holds sort keys.
#include <cstdio>
int main() {
    return std::fputs(R"glsl(#version 460
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_buffer_reference2 : require
layout(local_size_x=128) in;
layout(buffer_reference,std430,buffer_reference_align=4) buffer Words {uint w[];};
layout(push_constant,std430) uniform Params {
   uvec2 base; uint count; uint cap; uint start; uint stride; uint level;
   uint header; uint kind;
} p;
const float BIG=3.402823466e38;
uint spread(uint v) {
   v=(v|(v<<16))&0x030000FFu;
   v=(v|(v<<8))&0x0300F00Fu;
   v=(v|(v<<4))&0x030C30C3u;
   return (v|(v<<2))&0x09249249u;
}
vec3 read3(Words buf,uint i) {
   return uintBitsToFloat(uvec3(buf.w[i],buf.w[i+1],buf.w[i+2]));
}
void put3(Words buf,uint i,vec3 v) {
   buf.w[i]=floatBitsToUint(v.x);buf.w[i+1]=floatBitsToUint(v.y);buf.w[i+2]=floatBitsToUint(v.z);
}
// Each workgroup owns 256 consecutive key/index pairs. All the final
// merge steps below stride 256 stay within that block.
shared uvec2 tile[256];
shared vec3 lowers[128],uppers[128];
void reduceBounds(uint lane,vec3 mn,vec3 mx){
   lowers[lane]=mn;uppers[lane]=mx;
   barrier();
   for(uint step=64;step!=0;step/=2) {
      if(lane<step){
         lowers[lane]=min(lowers[lane],lowers[lane+step]);
         uppers[lane]=max(uppers[lane],uppers[lane+step]);
      }
      barrier();
   }
}
void exchangeKeys(uint lane,uint origin,uint span,uint step){
   uint a=(lane/step)*(2*step)+(lane%step);
   uvec2 x=tile[a],y=tile[a+step];
   bool flip=x.x>y.x||(x.x==y.x&&x.y>y.y);
   if(flip!=(((origin+a)&span)!=0)) {
      tile[a]=y;
      tile[a+step]=x;
   }
   barrier();
}
#ifdef COMMAND_WIDE
uint boxWord(uint i) { return 16*i; }
#else
uint boxWord(uint i) { return 10+(i-1)*14; }
#endif
// Compare the three possible partitions of four triangles. Their parent
// bounds are invariant, so minimizing child surface area is a local choice.
float pairArea(vec3 a,vec3 b,vec3 c,vec3 d){
   vec3 v=max(b,d)-min(a,c);
   return dot(v,v.yzx);
}
// Score centroid partitions against the actual triangle bounds. A flat
// binary heap fixes the child capacity. Empty slots can move across the
// split without moving a real triangle out of its chosen half.
// A 128-lane group can score 32 splits on each of the three axes.
// Centroid keys retain 24 bits. Use the same shift for classification
// and padding so the two halves agree at every bin boundary.
#ifdef COMMAND_SAH_BINS_32
#define AXIS_BINS 32
#define BIN_SHIFT 19
#else
#define AXIS_BINS 16
#define BIN_SHIFT 20
#endif
shared uint hist[3*AXIS_BINS*7];
shared float costs[3];
shared uint padding[3];
uint ordered(float f){
   uint k=floatBitsToUint(f);
   return k^((k>>31)!=0?0xffffffffu:0x80000000u);
}
float restore(uint k){
   return uintBitsToFloat(k^((k>>31)!=0?0x80000000u:0xffffffffu));
}
uvec3 keys(vec3 center,vec3 origin,vec3 extent){
   return uvec3(clamp((center-origin)/max(extent,vec3(1e-20)),0.,1.)*16777215.);
}
float measure(vec3 a,vec3 b){
   vec3 v=max(b-a,vec3(0));
   return dot(v,v.yzx);
}
void binAxes(Words b,uint temp,uint lane,uint first,bool root,vec3 origin,vec3 extent) {
   for(uint j=lane;j<3*AXIS_BINS*7;j+=128)
      hist[j]=j%7<3?0xffffffffu:0u;
   barrier();
   for(uint j=first+lane;j<first+p.start;j+=128){
      uint t=root?j:b.w[temp+j*2+1];
      if(t>=p.count)continue;
      uint a=temp+6*(p.cap+t);
      vec3 x=read3(b,a),y=read3(b,a+3);
      if(!(x.x<=y.x))continue;
      uvec3 key=keys(x+y,origin,extent)>>BIN_SHIFT;
      for(uint axis=0;axis<3;axis++){
         uint dst=(axis*AXIS_BINS+key[axis])*7;
         for(uint k=0;k<3;k++){
            atomicMin(hist[dst+k],ordered(x[k]));
            atomicMax(hist[dst+3+k],ordered(y[k]));
         }
         atomicAdd(hist[dst+6],1);
      }
   }
   barrier();
   // Each lane scores one boundary. The existing reduction scratch holds
   // just the costs. No global scratch or extra dispatch is needed.
   if(lane<3*AXIS_BINS){
      uint start=(lane/AXIS_BINS)*AXIS_BINS;
      uint k=lane%AXIS_BINS;
      uint nl=0,nr=0;
      vec3 ll=vec3(BIG),lh=-ll,rl=ll,rh=lh;
      for(uint j=0;j<AXIS_BINS;j++){
         uint src=(start+j)*7,n=hist[src+6];
         if(n==0)continue;
         vec3 x=vec3(restore(hist[src]),restore(hist[src+1]),restore(hist[src+2]));
         vec3 y=vec3(restore(hist[src+3]),restore(hist[src+4]),restore(hist[src+5]));
         if(j<k){
            ll=min(ll,x);lh=max(lh,y);nl+=n;
         }else{
            rl=min(rl,x);rh=max(rh,y);nr+=n;
         }
      }
      float cost=BIG;
      if(nl!=0&&nr!=0&&max(nl,nr)<=p.start/2)
         cost=float(nl)*measure(ll,lh)+float(nr)*measure(rl,rh);
      tile[lane]=uvec2(floatBitsToUint(cost),k);
   }
   barrier();
   if(lane<3){
      uvec2 best=tile[AXIS_BINS*lane];
      for(uint j=1;j<AXIS_BINS;j++){
         uvec2 test=tile[AXIS_BINS*lane+j];
         if(test.x<best.x)best=test;
      }
      costs[lane]=uintBitsToFloat(best.x);
      padding[lane]=(best.y<<BIN_SHIFT)-1;
   }
   barrier();
}
#ifdef COMMAND_COMPACT_BVH
// The leaf reduction has already consumed the last 6*cap scratch words.
// Mirror the upper levels there, retaining exact pairs for ties, shortcuts
// and out-of-range coordinates. Header offsets are in 16-byte quads.
void compactPair(Words b,uint dst,vec3 l0,vec3 h0,vec3 l1,vec3 h1,uint a,uint c){
   b.w[dst+3]=0;
   bool left=a!=0xffffffffu,right=c!=0xffffffffu;
   if((!left&&!right)||(left&&(a&3u)!=1u)||(right&&(c&3u)!=1u))return;
   if(!left){l0=l1;h0=h1;}
   if(!right){l1=l0;h1=h0;}
   vec3 base=min(l0,l1),hi=max(h0,h1);
   if(any(isnan(l0))||any(isnan(l1))||any(isnan(h0))||any(isnan(h1))||
      any(isinf(base))||any(isinf(hi))||any(greaterThan(l0,h0))||any(greaterThan(l1,h1)))return;
   vec3 span=hi-base;
   // Biased power-of-two scale. Test the reconstructed endpoints on
   // the actual device, including catastrophic cancellation around zero.
   uvec3 e=max(floatBitsToUint(span)>>23,uvec3(10))-9u;
   if(any(greaterThan(e,uvec3(244))))return;
   vec3 step=uintBitsToFloat(e<<23);
   e+=uvec3(lessThan(step*1023.0,span));
   if(any(greaterThan(e,uvec3(244))))return;
   step=uintBitsToFloat(e<<23);
   vec3 other=max(l0,l1);
   vec3 lo=clamp(floor((other-base)/step),0.0,1023.0);
   vec3 u=clamp(ceil((h0-base)/step),0.0,1023.0);
   vec3 v=clamp(ceil((h1-base)/step),0.0,1023.0);
   lo-=vec3(greaterThan(base+lo*step,other));
   u+=vec3(lessThan(base+u*step,h0));
   v+=vec3(lessThan(base+v*step,h1));
   if(any(lessThan(lo,vec3(0)))||any(greaterThan(max(u,v),vec3(1023)))||
      any(greaterThan(base+lo*step,other))||any(lessThan(base+u*step,h0))||
      any(lessThan(base+v*step,h1))||any(isinf(base+max(u,v)*step)))return;
   uvec3 bits=uvec3(lo)|(uvec3(u)<<10)|(uvec3(v)<<20)|(uvec3(greaterThan(l0,l1))<<30);
   put3(b,dst,base);
   b.w[dst+3]=e.x|(e.y<<8)|(e.z<<16)|(uint(left)<<24)|(uint(right)<<25);
   b.w[dst+4]=bits.x;b.w[dst+5]=bits.y;b.w[dst+6]=bits.z;b.w[dst+7]=0u;
}
#endif
void main(){
   Words b=Words(p.base);
   uint leaf=boxWord(p.cap);
   bool boxes=p.kind==3u;
   uint words=boxes?8u:12u;
   uint temp=leaf+words*p.count;
#ifdef COMMAND_COMPACT_BVH
   // At cap >= 512 the bottom row is a separate dispatch. The
   // inter-dispatch barrier precedes every write into retired leaf bounds.
   uint prefix=(!boxes && p.cap>=512u)?p.cap/4u:0u;
   uint packedBase=temp+6u*p.cap;
#endif
   uint i=gl_GlobalInvocationID.x;
   if(p.level==p.cap || (p.level==0 && p.stride==0 && p.start!=0)) {
      uint lane=gl_LocalInvocationID.x;
      uint origin=gl_WorkGroupID.x*256;
      uint a=temp+i*4;
      if(i<p.cap/2) {
         tile[2*lane]=uvec2(b.w[a],b.w[a+1]);
         tile[2*lane+1]=uvec2(b.w[a+2],b.w[a+3]);
      } else {
         tile[2*lane]=tile[2*lane+1]=uvec2(0xffffffffu);
      }
      barrier();
      uint limit=p.level==p.cap?p.stride:(p.start==256?256u:0u);
      if(limit!=0) {
         for(uint width=2;width<=limit;width*=2)
            for(uint step=width/2;step>0;step/=2)
               exchangeKeys(lane,origin,width==limit?p.start:width,step);
      } else {
         for(uint step=128;step>0;step/=2)
            exchangeKeys(lane,origin,p.start,step);
      }
      if(i<p.cap/2) {
         uvec2 x=tile[2*lane],y=tile[2*lane+1];
         b.w[a]=x.x;b.w[a+1]=x.y;b.w[a+2]=y.x;b.w[a+3]=y.y;
      }
   } else if(p.level==p.cap+3) {
      if(i>=p.cap/4)return;
      uint pos=temp+i*8;
#if defined(COMMAND_SINGLETON_LEAVES) && defined(COMMAND_WIDE)
      // Two live leaves in one half of a quartet would first visit
      // a unary box. Move the inner leaf across the split, preserving
      // traversal order, so both halves qualify for leaf shortcuts.
      bool l0=b.w[pos+1]<p.count, l1=b.w[pos+3]<p.count;
      bool r0=b.w[pos+5]<p.count, r1=b.w[pos+7]<p.count;
      if(l0==l1 && r0==r1 && l0!=r0){
         uint tmp=b.w[pos+3];b.w[pos+3]=b.w[pos+5];b.w[pos+5]=tmp;
         return;
      }
#endif
      if(b.w[pos+6]==0xffffffffu)return;
      vec3 lo[4],hi[4];
      for(uint j=0;j<4;j++){
         uint idx=b.w[pos+2*j+1];
         if(idx>=p.count)return;
         uint a=temp+6*(p.cap+idx);
         lo[j]=read3(b,a);
         hi[j]=read3(b,a+3);
      }
      float x=pairArea(lo[0],hi[0],lo[1],hi[1])+pairArea(lo[2],hi[2],lo[3],hi[3]);
      float y=pairArea(lo[0],hi[0],lo[2],hi[2])+pairArea(lo[1],hi[1],lo[3],hi[3]);
      float z=pairArea(lo[0],hi[0],lo[3],hi[3])+pairArea(lo[1],hi[1],lo[2],hi[2]);
      if(min(y,z)<x){
         uint k=pos+(y<=z?5:7);
         uint tmp=b.w[pos+3];b.w[pos+3]=b.w[k];b.w[k]=tmp;
      }
   } else if(p.level==p.cap+2) {
      // Fast-build mode needs a scene bound but no intermediate tree.
      uint lane=gl_LocalInvocationID.x;
      vec3 mn=vec3(BIG),mx=vec3(-BIG);
      uint length=p.stride!=0?p.stride:p.count;
      uint source=temp+(p.stride!=0?0:6*p.cap);
      for(uint j=i;j<length;j+=gl_NumWorkGroups.x*128){
         vec3 x=read3(b,source+6*j),y=read3(b,source+6*j+3);
         if(x.x<=y.x){mn=min(mn,x);mx=max(mx,y);}
      }
      reduceBounds(lane,mn,mx);
      if(lane==0){
         uint dst=p.start==0?0:temp+6*gl_WorkGroupID.x;
         put3(b,dst,lowers[0]);put3(b,dst+3,uppers[0]);
      }
   } else if(p.level>p.cap) {
      // Rekey each segment along the longest centroid dimension.
      uint lane=gl_LocalInvocationID.x;
      uint first=gl_WorkGroupID.x*p.start;
      // The root starts in primitive order. Lower levels inherit the
      // permutation from the preceding sort, including its padding.
      bool root=p.start==p.cap;
      vec3 mn=vec3(BIG),mx=vec3(-BIG);
      for(uint j=first+lane;j<first+p.start;j+=128) {
         uint t=root?j:b.w[temp+j*2+1];
         if(t>=p.count)continue;
         uint a=temp+6*(p.cap+t);
         vec3 x=read3(b,a),y=read3(b,a+3);
         if(x.x<=y.x){vec3 c=x+y;mn=min(mn,c);mx=max(mx,c);}
      }
      reduceBounds(lane,mn,mx);
      vec3 d=uppers[0]-lowers[0];
      uint axis=d.x>d.y?(d.x>d.z?0:2):(d.y>d.z?1:2);
      bool useBins=false;
      // Deeper heaps leave space for unbalanced partitions even at the
      // last two levels before the four-primitive pairing pass.
#ifdef COMMAND_SMALL_SAH
      if(p.start>=8u){
#else
      if(p.start>=32u){
#endif
         binAxes(b,temp,lane,first,root,lowers[0],d);
         uint best=costs[0]<costs[1]?0:1;
         if(costs[2]<costs[best])best=2;
         if(costs[best]<BIG){axis=best;useBins=true;}
      }
      uint emptyKey=useBins?padding[axis]:0xffffffffu;
      for(uint j=first+lane;j<first+p.start;j+=128) {
         uint t=root?j:b.w[temp+j*2+1];
         if(root)b.w[temp+j*2+1]=t;
         if(t>=p.count){b.w[temp+j*2]=emptyKey;continue;}
         uint a=temp+6*(p.cap+t);
         vec3 x=read3(b,a),y=read3(b,a+3);
         // Padding occupies a bin boundary. Use the histogram's fixed-point
         // scale for real centroids too, including negative world coordinates.
         uint k=0xffffffffu;
         if(x.x<=y.x)k=useBins?keys(x+y,lowers[0],d)[axis]:ordered((x+y)[axis]);
         b.w[temp+j*2]=k;
      }
   } else if(p.level==0 && p.stride==0) {
      if(i>=p.cap)return;
      uint key=0xffffffffu;
      if(i<p.count){
         vec3 lo=read3(b,0),hi=read3(b,3);
         uint src=temp+6*(p.cap+i);
         vec3 x=read3(b,src),y=read3(b,src+3);
         if(x.x<=y.x) {
            vec3 extent=hi-lo;
            uint axis=extent.x>extent.y?(extent.x>extent.z?0:2):(extent.y>extent.z?1:2);
            // When both short axes fit inside one cell of the longest axis,
            // expanding each of them to ten bits weaves distant leaves together.
            // Use the full centroid on the long axis instead.
            if(max(extent[(axis+1)%3],extent[(axis+2)%3])*1024.<extent[axis]){
               key=ordered(x[axis]+y[axis]);
            }else{
               vec3 c=((x+y)*0.5-lo)/max(vec3(1e-8),extent);
               uvec3 v=uvec3(clamp(c*1024.0,vec3(0),vec3(1023)));
               key=spread(v.x)|(spread(v.y)<<1)|(spread(v.z)<<2);
            }
         }
      }
      b.w[temp+2*i]=key; b.w[temp+2*i+1]=i;
   } else if(p.level==0) {
      if(i>=p.cap/2)return;
      uint a=(i/p.stride)*(2*p.stride)+(i%p.stride);
      uint x=temp+2*a, y=x+2*p.stride;
      uvec2 lo=uvec2(b.w[x],b.w[x+1]),hi=uvec2(b.w[y],b.w[y+1]);
      bool swap=lo.x>hi.x || (lo.x==hi.x&&lo.y>hi.y);
      if(swap!=((a&p.start)!=0)) {
         b.w[x]=hi.x;b.w[x+1]=hi.y;b.w[y]=lo.x;b.w[y+1]=lo.y;
      }
   } else {
      // The first level consumes global bounds. All smaller levels in
      // the final workgroup reuse the existing centroid scratch arrays.
      for(uint level=p.level;level!=0;level>>=1){
         vec3 mn=vec3(BIG),mx=vec3(-BIG);
#ifdef COMMAND_UNARY_JUMP
         uvec2 links=uvec2(0xffffffffu);
#endif
         if(i<level){
            uint parent=level+i,off=boxWord(parent);
#ifdef COMMAND_COMPACT_BVH
            vec3 l0,h0; uint a0;
#endif
            for(uint k=0;k<2;k++) {
               uint child=parent*2+k;
               bool bottom=child>=p.cap;
               uint idx=bottom?b.w[temp+2*(child-p.cap)+1]:0;
               uint src=temp+6*(bottom?p.cap+idx:child);
               vec3 x=vec3(BIG),y=vec3(-BIG);
               if(level!=p.level){
                  x=lowers[i*2+k];y=uppers[i*2+k];
               }else if(!bottom||idx<p.count){
                  x=read3(b,src);y=read3(b,src+3);
               }
               uint link=0xffffffffu;
               if(x.x<=y.x){
                  link=bottom?((leaf+idx*words)*4)|p.kind:(boxWord(child)*4)|1u;
#if defined(COMMAND_SINGLETON_LEAVES) && defined(COMMAND_WIDE)
#ifdef COMMAND_UNARY_JUMP
                  // The sole survivor has exactly the same bounds and mask.
                  // Keep the full heap for deferred paths. Within the final
                  // workgroup use shared links, just like the shared bounds.
                  if(!bottom){
                     uvec2 next;
                     if(level==p.level){
                        uint j=boxWord(child);
                        next=uvec2(b.w[j+12],b.w[j+13]);
                     }else next=tile[i*2+k];
                     if((next.x==0xffffffffu)!=(next.y==0xffffffffu))
                        link=next.x&next.y;
                  }
                  links[k]=link;
#else
                  // Only read child links written by the previous dispatch.
                  // Never collapse a binary split or skip a live sibling.
                  if(level==p.level && !bottom){
                     uint j=boxWord(child);
                     uint a=b.w[j+12],c=b.w[j+13];
                     // Empty links are all ones. The other link survives AND.
                     uint only=a&c;
                     if((a==0xffffffffu||c==0xffffffffu)&&only!=0xffffffffu&&(only&3u)!=1u)
                        link=only;
                  }
#endif
#endif
                  mn=min(mn,x);mx=max(mx,y);
                  // Match the regular triangle builder, without accumulating
                  // the rounding allowance across levels.
                  if(!boxes){
                     x-=max(abs(x),vec3(1.0))*1.1920928955078125e-7;
                     y+=max(abs(y),vec3(1.0))*1.1920928955078125e-7;
                  }
               }else x.x=uintBitsToFloat(0x7fc00000u);
               put3(b,off+k*6,x);put3(b,off+k*6+3,y);b.w[off+12+k]=link;
#ifdef COMMAND_COMPACT_BVH
               if(k==0){l0=x;h0=y;a0=link;}
               else if(parent<prefix)compactPair(b,packedBase+8u*parent,l0,h0,x,y,a0,link);
#endif
#ifdef COMMAND_WIDE
               b.w[off+14+k]=link!=0xffffffffu?255:0;
#endif
            }
            if(level>128){
               put3(b,temp+parent*6,mn);put3(b,temp+parent*6+3,mx);
            }
            // Ordered BLAS with no preceding unsorted tree. Reproduce
            // the packed Mesa header or the typed descriptor address in place.
            if(parent==1 && p.header!=0){
               put3(b,0,mn);put3(b,3,mx);
               uint bytes=(temp+12*p.cap)*4;
#ifdef COMMAND_TEMPORAL
               b.w[12]=p.header&12u;
               bool address=(p.header&3u)==2u;
               b.w[6]=address?p.base.x:bytes;
               b.w[7]=address?p.base.y:bytes+56;
#else
               b.w[6]=p.header==2?p.base.x:bytes;
               b.w[7]=p.header==2?p.base.y:bytes+56;
#endif
               b.w[8]=0;b.w[9]=leaf*4;
#ifdef COMMAND_COMPACT_BVH
               b.w[10]=packedBase/4u;b.w[11]=prefix;
#endif
            }
         }
         if(level>128 || level==1)break;
         // All lanes finish reading the previous row before overwriting it.
         barrier();
         if(i<level){lowers[i]=mn;uppers[i]=mx;}
#ifdef COMMAND_UNARY_JUMP
         if(i<level)tile[i]=links;
#endif
         barrier();
      }
   }
}
)glsl",stdout)<0;
}
