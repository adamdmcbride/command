// SPDX-License-Identifier: MIT
// Compile once, link the resulting functions into modules using KHR ray queries.
#include <cstdio>
int main() {
   return std::fputs(R"glsl(#version 460
#extension GL_EXT_buffer_reference_uvec2 : require
#extension GL_EXT_buffer_reference2 : require
#ifdef COMMAND_NODE_METRICS
#extension GL_KHR_shader_subgroup_ballot : require
#endif
layout(buffer_reference,std430,buffer_reference_align=4) buffer Words {uint w[];};
// In the standalone layer, boxes use 64-byte slots.
layout(buffer_reference,std430,buffer_reference_align=16) readonly buffer Quads {vec4 quad[];};
layout(buffer_reference,std430,buffer_reference_align=16) readonly buffer Links {uvec4 entries[];};
struct Hit {
   uint kind; float t; int customId; int instance; uint sbt; int geometry; int primitive; vec2 uv;
   bool front; bool opaque;
#ifdef TRANSFORMS
   uvec2 tree; uint leaf;
#endif
};
struct Query {
   uvec2 root; uint flags; uint mask; vec3 origin; float tmin; vec3 direction; float tmax;
   Hit candidate; Hit committed;
   uvec2 base; vec3 o; vec3 d; vec3 inv;
   uint node; uint todo; uint link; uint savedNode; uint savedTodo; uint savedLink;
   uint meta; uint instFlags; int instance; bool bottom;
#ifdef COMMAND_TEMPORAL
   // The linker resolves lane by name and fills it from the dispatch coordinates.
   uint lane; uint slot; float ceiling; float entryT;
#endif
#ifdef COMMAND_COMPACT_BVH
   uvec2 compact;
#endif
#ifdef SNAPSHOT
   uint rec;
#endif
#ifdef COMMAND_NODE_METRICS
   bool sampled;
#endif
};
const float FAR=3.402823466e38;
vec3 read3(Words b,uint i) {
   return uintBitsToFloat(uvec3(b.w[i],b.w[i+1],b.w[i+2]));
}
vec3 reciprocal(vec3 d) {
   return clamp(1.0/d,vec3(-1e30),vec3(1e30));
}
float slab(vec3 p,vec3 r,vec3 o,vec3 inv,float lo,float hi,bool visible) {
   vec3 x=(p-o)*inv,y=(r-o)*inv;
   vec3 mn=min(x,y),mx=max(x,y);
   float a=max(max(mn.x,mn.y),max(mn.z,lo));
   float z=min(min(mx.x,mx.y),min(mx.z,hi));
   return visible&&a<=z?a:FAR;
}
float nearBox(Words b,uint i,vec3 o,vec3 inv,float lo,float hi) {
   return slab(read3(b,i),read3(b,i+3),o,inv,lo,hi,!isnan(uintBitsToFloat(b.w[i])));
}
#ifdef COMMAND_COMPACT_BVH
// Outward rounding can swap the near child. Whenever both expanded
// bounds intersect, use the original distances for traversal order and
// the deferred bit. A single surviving interior can only add empty work.
vec2 exactPair(uvec2 base,uint j,vec3 o,vec3 inv,float lo,float hi){
   Quads data=Quads(base);
   vec4 l=data.quad[j],m=data.quad[j+1],r=data.quad[j+2];
   return vec2(slab(l.xyz,vec3(l.w,m.xy),o,inv,lo,hi,true),
               slab(vec3(m.zw,r.x),r.yzw,o,inv,lo,hi,true));
}
#endif
#ifdef RELAY
Hit restoreTriangle(Words relay,uint i,uvec2 root,bool opaque){
   int id=int(relay.w[i+1]);
   Words b=Words(root);
   uint leaf=(b.w[9]>>2)+uint(id)*32u;
   return Hit(uint(opaque),uintBitsToFloat(relay.w[i+4]),int(b.w[leaf+2]&0xffffffu),id,
       b.w[leaf+3]&0xffffffu,int(relay.w[i+2]),int(relay.w[i+3]),
       uintBitsToFloat(uvec2(relay.w[i+5],relay.w[i+6])),(relay.w[i+7]&2u)!=0,opaque
#ifdef TRANSFORMS
       ,uvec2(0),0u
#endif
       );
}
#endif
void cqStart(inout Query q) {
#ifdef RELAY
   Words relay=Words(uvec2(0xf88ab123u,0xf88ab124u));
   // Hashing only chooses a probe sequence. Compare all twelve request words
   // before using an answer, including the tree, mask and interval.
   const uint capacity=524288u, table=4u+20u*capacity, end=table+1048576u;
   q.rec=0;
   bool collect=relay.w[3]!=0;
   uint bucket=end+4u+min(relay.w[2],31u)*4u;
   q.committed.kind=0; q.committed.t=q.tmax; q.node=0; q.bottom=false;
   if(!collect){atomicAdd(relay.w[end],1);atomicAdd(relay.w[bucket],1);}
   if(q.mask==0||all(equal(q.root,uvec2(0))))return;
   uvec4 a=floatBitsToUint(vec4(q.origin,q.tmin));
   uvec4 b=floatBitsToUint(vec4(q.direction,q.tmax));
   uvec4 c=uvec4(q.flags,q.mask,q.root);
   uint h=2166136261u;
   for(int j=0;j<4;j++)h=(h^a[j])*16777619u;
   for(int j=0;j<4;j++)h=(h^b[j])*16777619u;
   for(int j=0;j<4;j++)h=(h^c[j])*16777619u;
   h^=h>>16;
   for(uint n=0;n<32;n++){
      uint i=relay.w[table+((h+n)&1048575u)];
      if(i==0)break;
      uvec4 x,y,z;
      for(uint j=0;j<4;j++){
         x[j]=relay.w[i+j];y[j]=relay.w[i+4+j];z[j]=relay.w[i+8+j];
      }
      if(any(notEqual(x,a))||any(notEqual(y,b))||any(notEqual(z,c)))continue;
      if((relay.w[i+19]&1u)!=0)break;
      if(!collect){atomicAdd(relay.w[end+1],1);atomicAdd(relay.w[bucket+1],1);}
      uint info=relay.w[i+19],events=(info>>2)&15u;
      if(events!=0){
         q.rec=i+12;
         q.node=end+4+128+16*(info>>6);
         q.todo=events;
         return;
      }
      if(relay.w[i+12]==0)return;
      q.committed=restoreTriangle(relay,i+12,q.root,true);
      if(!collect){atomicAdd(relay.w[end+2],1);atomicAdd(relay.w[bucket+2],1);}
      return;
   }
   if(collect){
      uint serial=atomicAdd(relay.w[0],1);
      if(serial<capacity){
         uint i=4u+20u*serial;
         for(uint j=0;j<4;j++){
            relay.w[i+j]=a[j];relay.w[i+4+j]=b[j];relay.w[i+8+j]=c[j];
         }
         for(uint j=12;j<20;j++)relay.w[i+j]=0;
      }
      return;
   }
   {atomicAdd(relay.w[end+3],1);atomicAdd(relay.w[bucket+3],1);}
#elif defined(PROOF)
   Words stats=Words(uvec2(0xf88ab123u,0xf88ab124u));
   uint serial=atomicAdd(stats.w[0],1);
#ifdef COMMAND_NODE_METRICS
   // A prime sampling interval walks across the lane indices.
   q.sampled=(serial%251u)==0u;
   if(q.sampled)atomicAdd(stats.w[2],1u);
#endif
#ifdef SNAPSHOT
   q.rec=serial<stats.w[2]?4+20*serial:0;
   if(q.rec!=0) {
      uint i=q.rec;
      for(uint j=0;j<3;j++){
         stats.w[i+j]=floatBitsToUint(q.origin[j]);
         stats.w[i+4+j]=floatBitsToUint(q.direction[j]);
      }
      stats.w[i+3]=floatBitsToUint(q.tmin);stats.w[i+7]=floatBitsToUint(q.tmax);
      stats.w[i+8]=q.flags;stats.w[i+9]=q.mask;
      stats.w[i+10]=q.root.x;stats.w[i+11]=q.root.y;
      for(uint j=12;j<20;j++)stats.w[i+j]=0;
   }
#endif
#endif
   q.committed.kind=0; q.committed.t=q.tmax;
   // A null acceleration structure or an empty visibility mask has no candidates.
   q.base=q.root; q.bottom=false;
#ifdef COMMAND_COMPACT_BVH
   q.compact=uvec2(0);
#endif
#ifdef COMMAND_PAIR_SLAB
   q.node=uint(q.mask!=0u && any(notEqual(q.root,uvec2(0))));
#else
   q.node=uint(any(notEqual(q.root,uvec2(0))));
#endif
   q.todo=0; q.link=65;
#ifdef COMMAND_TEMPORAL
   q.slot=0; q.ceiling=q.tmax;
#endif
   q.o=q.origin; q.d=q.direction; q.inv=reciprocal(q.d);
}
void cqCommit(inout Query q) {
#if defined(PROOF) && !defined(RELAY)
   Words stats=Words(uvec2(0xf88ab123u,0xf88ab124u));
   atomicAdd(stats.w[1],1);
#ifdef SNAPSHOT
   if(q.rec!=0) {
      uint i=q.rec;
      stats.w[i+12]=1;
      stats.w[i+13]=uint(q.candidate.instance);
      stats.w[i+14]=uint(q.candidate.geometry);
      stats.w[i+15]=uint(q.candidate.primitive);
      stats.w[i+16]=floatBitsToUint(q.candidate.t);
      stats.w[i+17]=floatBitsToUint(q.candidate.uv.x);
      stats.w[i+18]=floatBitsToUint(q.candidate.uv.y);
   }
#endif
#endif
   q.committed=q.candidate;
   q.committed.kind=1;
   if((q.flags&4u)!=0) { q.node=0; q.bottom=false; }
}
// Heap numbering allows a deferred sibling at every level to fit in a single
// bit mask. Only a leaf's immediate sibling needs an explicit link.
// Moving up even one level always lands at an internal heap node.
#ifdef COMMAND_STEP_TRAVERSAL
void advanceNode(inout Query q, uint sibling) {
#else
void advanceNode(inout Query q) {
#endif
#ifdef COMMAND_MASKED_STEP
   // Pop a leaf continuation without an empty-stack branch. The sentinel
   // bounds the shift even on exhausted lanes. Mask off the popped bit so
   // an empty stack stays empty, including when the TLAS state is saved.
   uint skip=uint(31-findMSB(q.todo|1u));
   q.link=(q.todo>>31)!=0u?sibling:1u;
   q.node=q.todo==0u?0u:((q.node>>skip)^1u);
   q.todo=(q.todo<<skip)&0x7fffffffu;
#else
   if(q.todo==0) {q.node=0;return;}
#ifdef COMMAND_MSB_STACK
   // Keep the most recent deferred sibling at the high end. A leading
   // zero count now gives the number of parent levels to skip.
   uint skip=uint(31-findMSB(q.todo));
   q.node=(q.node>>skip)^1u;
   q.todo=(q.todo<<skip)^0x80000000u;
#else
   uint skip=uint(findLSB(q.todo));
   q.node=(q.node>>skip)^1u;
   q.todo=(q.todo>>skip)^1u;
#endif
   q.link=1;
#ifdef COMMAND_STEP_TRAVERSAL
   // Bit 31 can be set only by descent through the immediately preceding
   // pair. Both a saved TLAS continuation and a return to the caller have
   // already popped that bit. No new query state needs to survive a yield.
   if(skip==0)q.link=sibling;
#else
   if(skip==0) {
      uint parent=(q.node>>1)*16;
      q.link=Words(q.base).w[parent+12+(q.node&1)];
   }
#endif
#endif
}
// Use the same ray-space projection on both sides of a shared edge.
// Opposite edge directions must produce exactly opposite signed areas.
vec3 permute(vec3 v,uint k) {
   return k==2?v:(k==1?v.zxy:v.yzx);
}
float edge(vec2 a,vec2 b) {
   // Preserve zero on a shared edge in both orientations. Away from a
   // tie the rounded products determine the same sign as the fused edge.
   float xy=fma(a.x,b.y,0.), yx=fma(a.y,b.x,0.);
   return xy==yx?0.0:fma(-a.y,b.x,xy);
}
bool owns(vec2 a,vec2 b,bool reverse) {
   vec2 e=reverse?a-b:b-a;
   return e.y<0 || (e.y==0 && e.x>0);
}
// Keep traversal and the public object-ray getters on the same evaluation
// order. Pair X with translation and accumulate Y and Z separately.
float applyRow(vec4 row,vec3 v,float t) {
   float z=fma(row.z,v.z,0.);
   precise float yz=fma(row.y,v.y,z);
   precise float xt=fma(row.x,v.x,t);
   float value=fma(xt,1.,yz);
   return value;
}
// When inverse translation exceeds the whole object by six binary
// orders, rounding its stored offset can lose six bits of local detail.
// Subtract the forward translation first for these distant instances.
// Evaluate the same expression for traversal and for the public getters.
bool relativeOrigin(uvec2 base,vec3 offset) {
   Words b=Words(base);
   vec3 r=max(abs(read3(b,0)),abs(read3(b,3)));
   vec3 t=abs(offset);
   return max(t.x,max(t.y,t.z))>64.*max(r.x,max(r.y,r.z));
}
#ifdef COMMAND_TEMPORAL
// History contains no pointers, colors, candidates or trusted intersections.
// Aliasing only changes the proposed far plane. Never clip a subtree that
// could expose procedural / nonopaque events or first-hit behavior.
// Nine bits of the world direction disambiguate paths which share a
// launch coordinate. A coarse match only permits speculation. The high
// twelve float bits are padded to tolerate binning and modest motion.
uint sector(vec3 direction) {
   uvec3 v=uvec3(clamp(direction*4.0+4.0,vec3(0),vec3(7)));
   return (v.x<<11)|(v.y<<14)|(v.z<<17);
}
void propose(inout Query q) {
   q.slot=0;
   if((q.instFlags&0x02000000u)==0u || (q.flags&(2u|4u|64u|256u))!=0u ||
      ((q.instFlags&0x04000000u)==0u && (q.flags&1u)==0u && (q.flags&128u)==0u))return;
   Words h=Words(uvec2(0xf88ab123u,0xf88ab124u));
   uint frame=h.w[0], bank=(frame&1u)<<18;
   uint key=(q.lane+uint(q.instance)*2654435761u+q.mask*997u)&262143u;
   q.slot=16u+key+bank;
   q.entryT=q.committed.t;
   uint prev=h.w[16u+key+(bank^262144u)];
   float t=uintBitsToFloat(prev&0xfff00000u)*1.1875;
   uint expected=sector(q.direction)|((frame-1u)&2047u);
   if((prev&0xfffffu)==expected && t>q.tmin && t<q.entryT)
      q.ceiling=t;
}
// Retry the same BLAS in object space before returning to the TLAS.
// The committed hit was never replaced by a prediction.
bool finishTree(inout Query q) {
   Words h=Words(uvec2(0xf88ab123u,0xf88ab124u));
   bool sampleSlot=(q.slot&127u)==17u;
   bool failed=q.committed.t>q.ceiling;
   if(sampleSlot && q.ceiling<q.entryT)atomicAdd(h.w[failed?2:1],1u);
   q.ceiling=q.tmax;
   if(failed){
      q.node=1; q.todo=0; q.link=65;
      return true;
   }
   if(q.committed.t<q.entryT){
      uint packed=(floatBitsToUint(q.committed.t)&0xfff00000u)|sector(q.direction)|(h.w[0]&2047u);
      atomicExchange(h.w[q.slot],packed);
      if(sampleSlot)atomicAdd(h.w[3],1u);
   }
   q.slot=0;
   return false;
}
#endif
bool cqProceed(inout Query q) {
#ifdef RELAY
   if(q.rec!=0){
      Words relay=Words(uvec2(0xf88ab123u,0xf88ab124u));
      while(q.node!=0){
         uint i=q.todo!=0?q.node:q.rec;
         if(relay.w[i]!=0&&uintBitsToFloat(relay.w[i+4])<=q.committed.t)
            q.committed=restoreTriangle(relay,i,q.root,true);
         if(q.todo==0){q.node=0;break;}
         q.todo--;
         q.node+=16;
         if(uintBitsToFloat(relay.w[i+12])<=q.committed.t){
            q.candidate=restoreTriangle(relay,i+8,q.root,false);
            return true;
         }
      }
      return false;
   }
#endif
#ifdef COMMAND_STEP_TRAVERSAL
   uint sibling=1u;
#endif
#ifdef COMMAND_PRUNE
   // Only the most recent interior fork is cached. Forgetting one merely
   // falls back to the ordinary traversal. No state crosses a shader yield.
   uint deferred=0u;
   float entrance=0.;
#endif
   while(true) {
      if(q.node==0) {
#ifdef COMMAND_PRUNE
         deferred=0u;
#endif
#ifdef COMMAND_TEMPORAL
         if(q.bottom && q.slot!=0u && finishTree(q))continue;
#endif
#ifdef COMMAND_PAIR_SLAB
         if(!q.bottom || q.savedNode==0) return false;
#else
         if(!q.bottom) return false;
#endif
         q.node=q.savedNode; q.todo=q.savedTodo; q.link=q.savedLink;
         q.base=q.root; q.bottom=false;
#ifdef COMMAND_COMPACT_BVH
         q.compact=uvec2(0);
#endif
#ifdef COMMAND_PAIR_SLAB
         // Identity instances keep the original ray and reciprocal.
         if((q.instFlags&0x01000000u)==0) {
            q.o=q.origin; q.d=q.direction; q.inv=reciprocal(q.d);
         }
#else
         q.o=q.origin; q.d=q.direction; q.inv=reciprocal(q.d);
         if(q.node==0) return false;
#endif
      }
      Words b=Words(q.base);
      // All internal links can be reconstructed from the heap index.
      // On an internal miss, the subsequent node is always a box as well.
#ifdef COMMAND_STEP_TRAVERSAL
      // Let the wave regroup across leaves instead of waiting for the
      // slowest lane to finish an entire descent.
      if((q.link&3)==1) {
#else
      while((q.link&3)==1) {
#endif
#if defined(COMMAND_PRUNE) && !defined(COMMAND_COMMIT_PRUNE)
         // Only an interior sibling can match. Its own bit has already
         // been popped, so any remaining continuation is an ancestor.
         // Keep equal-distance hits and the original left/right tie order.
         if((uint(q.node==deferred)&uint(q.committed.t<entrance))!=0u){
#ifdef COMMAND_NODE_METRICS
            Words nodeStats=Words(uvec2(0xf88ab123u,0xf88ab124u));
            if(q.sampled)atomicAdd(nodeStats.w[3],1u);
#endif
            advanceNode(q,1u);
            continue;
         }
#endif
#ifdef COMMAND_NODE_METRICS
         // Ballot before the sampling branch, including all active lanes.
         uint live=subgroupBallotBitCount(subgroupBallot(true));
         Words visitStats=Words(uvec2(0xf88ab123u,0xf88ab124u));
         if(q.sampled)atomicAdd(visitStats.w[4u+live],1u);
#endif
         uint j=q.node*4;
#ifdef COMMAND_COMPACT_BVH
         // The sidecar only describes interior children. Leaves and
         // deferred sibling links always use the authoritative 64-byte slot.
         uvec4 children;
         vec4 l,m,r;
         bool exact=true;
         if(q.node<q.compact.y){
            uint at=q.compact.x+q.node*2u;
            uvec4 hdr=Links(q.base).entries[at];
            if(hdr.w!=0u){
               uvec3 bits=Links(q.base).entries[at+1u].xyz;
               vec3 scale=uintBitsToFloat(((hdr.www>>uvec3(0,8,16))&255u)<<23);
               vec3 base=uintBitsToFloat(hdr.xyz);
               vec3 other=base+vec3(bits&1023u)*scale;
               bvec3 left=equal(bits>>30,uvec3(0));
               vec3 lo0=mix(other,base,left),lo1=mix(base,other,left);
               vec3 hi0=base+vec3((bits>>10)&1023u)*scale;
               vec3 hi1=base+vec3((bits>>20)&1023u)*scale;
               l=vec4(lo0,hi0.x);m=vec4(hi0.yz,lo1.xy);r=vec4(lo1.z,hi1);
               children=uvec4(1u,1u,((hdr.w>>24)&1u)*255u,((hdr.w>>25)&1u)*255u);
               exact=false;
#ifdef PROOF
               // Sparse instrumentation only. No global atomics in normal traversal.
               if(q.node==1u && (floatBitsToUint(q.direction.y)&1023u)==47u){
                  Words stats=Words(uvec2(0xf88ab123u,0xf88ab124u));
                  atomicAdd(stats.w[2],1);
               }
#endif
            }
         }
         if(exact){
            children=Links(q.base).entries[j+3];
            Quads data=Quads(q.base);
            l=data.quad[j];m=data.quad[j+1];r=data.quad[j+2];
         }
#else
         uvec4 children=Links(q.base).entries[j+3];
         Quads data=Quads(q.base);
         vec4 l=data.quad[j],m=data.quad[j+1],r=data.quad[j+2];
#endif
#ifdef COMMAND_PAIR_SLAB
         // One lane per sibling. A distance tie still selects the left child.
         vec2 ax=(vec2(l.x,m.z)-q.o.x)*q.inv.x,bx=(vec2(l.w,r.y)-q.o.x)*q.inv.x;
         vec2 ay=(vec2(l.y,m.w)-q.o.y)*q.inv.y,by=(vec2(m.x,r.z)-q.o.y)*q.inv.y;
         vec2 az=(vec2(l.z,r.x)-q.o.z)*q.inv.z,bz=(vec2(m.y,r.w)-q.o.z)*q.inv.z;
         vec2 hit=max(max(min(ax,bx),min(ay,by)),max(min(az,bz),q.tmin));
#ifdef COMMAND_TEMPORAL
         vec2 end=min(min(max(ax,bx),max(ay,by)),min(max(az,bz),min(q.committed.t,q.ceiling)));
#else
         vec2 end=min(min(max(ax,bx),max(ay,by)),min(max(az,bz),q.committed.t));
#endif
#ifdef COMMAND_MASKED_STEP
         // Both distances have already been computed. Keep mask tests
         // and ordered comparisons in the same basic block for both boxes.
         uvec2 accept=uvec2(notEqual(children.zw&q.mask,uvec2(0))) &
                      uvec2(lessThanEqual(hit,end));
         bool ha=accept.x!=0u, hb=accept.y!=0u;
#else
         bool ha=(children.z&q.mask)!=0&&hit.x<=end.x;
         bool hb=(children.w&q.mask)!=0&&hit.y<=end.y;
#endif
#ifdef COMMAND_COMPACT_BVH
         if(!exact && ha && hb){
            hit=exactPair(q.base,j,q.o,q.inv,q.tmin,q.committed.t);
            ha=hit.x!=FAR;hb=hit.y!=FAR;
         }
#endif
#ifdef COMMAND_MSB_STACK
         // Both child tests are already available. Combine their bits
         // without short-circuit branches in the per-node loop.
         bool miss=(uint(ha)|uint(hb))==0u;
#else
         bool miss=!(ha||hb);
#endif
#else
         float a=slab(l.xyz,vec3(l.w,m.xy),q.o,q.inv,q.tmin,q.committed.t,(children.z&q.mask)!=0);
         float c=slab(vec3(m.zw,r.x),r.yzw,q.o,q.inv,q.tmin,q.committed.t,(children.w&q.mask)!=0);
#ifdef COMMAND_COMPACT_BVH
         if(!exact && max(a,c)!=FAR){
            vec2 hit=exactPair(q.base,j,q.o,q.inv,q.tmin,q.committed.t);
            a=hit.x;c=hit.y;
         }
#endif
         bool miss=min(a,c)==FAR;
#endif
#if defined(COMMAND_SELECT_TRAVERSAL) || defined(COMMAND_PAIR_SLAB)
         // Select between descent and the next deferred subtree without
         // serializing divergent rays. A sentinel keeps the shift defined.
#ifdef COMMAND_MSB_STACK
         uint skip=uint(31-findMSB(q.todo|1u));
#else
         uint skip=uint(findLSB(q.todo|0x80000000u));
#endif
#ifdef COMMAND_MSB_STACK
         uint side=uint(!ha)|(uint(hb)&uint(hit.y<hit.x));
#elif defined(COMMAND_PAIR_SLAB)
         uint side=uint(!ha||(hb&&hit.y<hit.x));
#else
         uint side=uint(c<a);
#endif
#ifdef COMMAND_MASKED_STEP
         uint resume=q.todo==0u?0u:((q.node>>skip)^1u);
#ifdef COMMAND_UNARY_JUMP
         // A compressed interior link names a descendant in the original
         // 64-byte heap. Insert zero pending bits for every skipped level.
         // A promoted leaf stays at the direct child so its sibling link
         // survives. A pop still goes to the ordinary, fully built heap.
         uint chosen=side==0?children.x:children.y;
         uint direct=q.node*2u+side;
         uint target=(chosen&3u)==1u?chosen>>6:direct;
         uint extra=uint(findMSB(target)-findMSB(direct));
         uint pending=(q.todo>>1)|((accept.x&accept.y)<<31);
         q.node=miss?resume:target;
         q.todo=miss?((q.todo<<skip)&0x7fffffffu):(pending>>extra);
#else
         q.node=miss?resume:q.node*2+side;
         q.todo=miss?((q.todo<<skip)&0x7fffffffu):((q.todo>>1)|((accept.x&accept.y)<<31));
#endif
         sibling=side==0?children.y:children.x;
#ifdef COMMAND_PRUNE
         // The exact parent slab already supplied the farther entry.
         // Never use a child index in a different tree or for a leaf.
         bool keep=(accept.x&accept.y&uint((sibling&3u)==1u)&uint(q.bottom))!=0u;
         deferred=keep?(q.node^1u):deferred;
         entrance=keep?max(hit.x,hit.y):entrance;
#endif
         // A miss always rejoins at the loop head. Node zero handles
         // exhaustion, so there is no separate null-link exit.
         q.link=miss?1u:(side==0?children.x:children.y);
#else
         bool done=miss&&q.todo==0;
         q.node=miss?((q.node>>skip)^1u):q.node*2+side;
#ifdef COMMAND_MSB_STACK
         q.todo=miss?((q.todo<<skip)^0x80000000u):((q.todo>>1)|((uint(ha)&uint(hb))<<31));
#elif defined(COMMAND_PAIR_SLAB)
         q.todo=miss?((q.todo>>skip)^1u):q.todo*2+uint(ha&&hb);
#else
         q.todo=miss?((q.todo>>skip)^1u):q.todo*2+uint(max(a,c)!=FAR);
#endif
#ifdef COMMAND_PAIR_SLAB
         // Link zero cannot name a child: the header precedes all nodes
         // and leaves. Use it to exit via the regular link-kind test.
#ifdef COMMAND_STEP_TRAVERSAL
         sibling=side==0?children.y:children.x;
#endif
         q.link=miss?uint(!done):(side==0?children.x:children.y);
#else
         q.link=miss?1u:(side==0?children.x:children.y);
         if(done){q.node=0;break;}
#endif
#endif
#else
         if(miss){
            if(q.todo==0){q.node=0;break;}
            uint skip=uint(findLSB(q.todo));
            q.node=(q.node>>skip)^1u;
            q.todo=(q.todo>>skip)^1u;
            continue;
         }
         uint side=uint(c<a);
         q.node=q.node*2+side;
         q.todo=q.todo*2+uint(max(a,c)!=FAR);
         q.link=(side==0?children.x:children.y);
#endif
      }
#ifdef COMMAND_PAIR_SLAB
      // Restore the saved top-level state (or finish) before a leaf load.
#ifndef COMMAND_MASKED_STEP
      if(q.link==0){q.node=0;continue;}
#endif
#ifdef COMMAND_STEP_TRAVERSAL
      if((q.link&3u)==1u)continue;
#endif
#else
      if(q.node==0)continue;
#endif
      uint off=q.link>>2,kind=q.link&3;
#ifdef COMMAND_STEP_TRAVERSAL
      advanceNode(q,sibling);
#else
      advanceNode(q);
#endif
      if(kind==2) {
         uvec4 header=Links(q.base).entries[off>>2];
         Quads rows=Quads(q.base);
         // Both direct and deferred leaves already passed their exact instance mask.
         q.meta=header.z; q.instFlags=header.w; q.instance=int(b.w[off+17]);
         q.savedNode=q.node; q.savedTodo=q.todo; q.savedLink=q.link;
         q.node=1; q.todo=0; q.link=65; q.bottom=true;
         q.base=header.xy;
#ifdef COMMAND_PRUNE
         deferred=0u;
#endif
#ifdef COMMAND_TEMPORAL
         propose(q);
#endif
#ifdef COMMAND_COMPACT_BVH
         q.compact=Links(q.base).entries[2].zw;
#endif
         if((header.w&0x01000000u)!=0)continue;
         vec3 offset=uintBitsToFloat(uvec3(b.w[off+7],b.w[off+11],b.w[off+15]));
         bool relative=relativeOrigin(q.base,offset);
         vec3 start=q.origin;
         if(relative)start-=uintBitsToFloat(uvec3(b.w[off+21],b.w[off+25],b.w[off+29]));
         for(uint j=0;j<3;j++) {
            vec4 row=rows.quad[(off>>2)+1+j];
            q.o[j]=applyRow(row,start,relative?0.:row.w);
            q.d[j]=applyRow(row,q.direction,0.);
         }
         q.inv=reciprocal(q.d);
         continue;
      }
      uint id=off+(kind==0?10:6);
      // Triangles occupy three aligned slots. The last slot carries both IDs.
      uvec4 tail=kind==0?Links(q.base).entries[(off>>2)+2]:uvec4(0,0,b.w[id],b.w[id+1]);
      uint geom=tail.w;
      bool opaque=(geom&0x80000000u)!=0;
      if((q.instFlags&0x80000000u)!=0) opaque=true;
      if((q.instFlags&0x40000000u)==0) opaque=false;
      if((q.flags&1)!=0) opaque=true;
      if((q.flags&2)!=0) opaque=false;
      if((q.flags&(opaque?64u:128u))!=0) continue;
      float t=0; vec2 uv=vec2(0); bool front=false;
      if(kind==0) {
         if((q.flags&256)!=0) continue;
         vec4 v=Quads(q.base).quad[off>>2],w=Quads(q.base).quad[(off>>2)+1];
         vec3 ad=abs(q.d);
         uint k=ad.z>=max(ad.x,ad.y)?2u:(ad.y>ad.x?1u:0u);
         vec3 d=permute(q.d,k);
         if(d.z==0)continue;
         vec3 a=permute(v.xyz-q.o,k),u=permute(vec3(v.w,w.xy)-q.o,k);
         vec3 f=permute(vec3(w.zw,uintBitsToFloat(tail.x))-q.o,k);
         float dz=1.0/d.z;
         vec2 shear=d.xy*dz;
         vec2 A=fma(-shear,vec2(a.z),a.xy),B=fma(-shear,vec2(u.z),u.xy);
         vec2 C=fma(-shear,vec2(f.z),f.xy);
         vec3 area=vec3(edge(B,C),edge(C,A),edge(A,B));
         if(min(min(area.x,area.y),area.z)<0 && max(max(area.x,area.y),area.z)>0)continue;
         float det=area.x+area.y+area.z;
         if(det==0)continue;
         bool reverse=det<0;
         if(any(equal(area,vec3(0)))){
            if((area.x==0&&!owns(B,C,reverse))||(area.y==0&&!owns(C,A,reverse))||
               (area.z==0&&!owns(A,B,reverse)))continue;
         }
         front=((d.z<0)!=reverse)!=((q.instFlags&0x10000000u)!=0);
         if((q.instFlags&0x20000000u)==0 && (q.flags&(front?32u:16u))!=0)continue;
         float scale=1.0/det;
         uv=area.yz*scale;
         // Interpolate depth from the same barycentrics returned to the
         // caller. Constant-depth triangles retain their depth exactly
         // before the single division along the dominant ray axis.
         float depth=fma(uv.y,f.z-a.z,fma(uv.x,u.z-a.z,a.z));
         // The projected depth can round to either side of zero even
         // when the ray starts exactly in a coordinate plane of the
         // triangle. Preserve a true zero without widening the interval.
         bvec2 inPlane=equal(max(max(abs(a.xy),abs(u.xy)),abs(f.xy)),vec2(0));
         t=any(inPlane)?0.0:depth*dz;
#ifdef COMMAND_PROJECTED_DEPTH
         // Weight the three projected depths before normalizing by area.
         // Keep the affine result for constant depths and whenever either
         // formulation would reach or cross the current interval boundary.
         vec3 scaled=vec3(a.z,u.z,f.z)*dz;
         float sum=dot(area,scaled)*scale;
         if(any(notEqual(scaled.xy,scaled.zz)) && t>q.tmin && t<q.committed.t &&
            sum>q.tmin && sum<q.committed.t)t=sum;
#endif
#ifdef COMMAND_OPEN_AXIAL_ORIGIN
         // An optional open boundary when all three original vertex
         // depths equal the ray origin on its dominant axis. Avoid an
         // epsilon or a test on rounded hit distance. Oblique starts
         // and rays with a positive projected separation are unchanged.
         // The shift discards the sign bit of either signed zero.
         uint z=floatBitsToUint(a.z)|floatBitsToUint(u.z)|floatBitsToUint(f.z);
         if((uint(t>=q.tmin)&uint(t<=q.committed.t)&uint((z<<1u)!=0u))==0u)continue;
#else
         if(!(t>=q.tmin && t<=q.committed.t))continue;
#endif
      } else {
         if((q.flags&512)!=0||nearBox(b,off,q.o,q.inv,q.tmin,q.committed.t)==FAR) continue;
      }
#ifdef COMMAND_TEMPORAL
      if(t>q.ceiling)continue;
#endif
      q.candidate=Hit(uint(kind!=0),t,int(q.meta&0xffffffu),q.instance,q.instFlags&0xffffffu,
                      int(geom&0x7fffffffu),int(tail.z),uv,front,opaque
#ifdef TRANSFORMS
                      ,q.base,off
#endif
                      );
      if(kind!=0||!opaque) {
#if defined(SNAPSHOT) && !defined(RELAY)
         Words samples=Words(uvec2(0xf88ab123u,0xf88ab124u));
         if(q.rec!=0)samples.w[q.rec+19]=1;
#endif
         return true;
      }
      cqCommit(q);
#ifdef COMMAND_COMMIT_PRUNE
      // Leaf traversal already advanced node. It either names the deferred
      // box itself or still lies in the opposite subtree. Retire only a
      // matching continuation, never a bit at the same depth in another fork.
      // An explicit shader candidate returns above and forgets the hint.
      if(q.node!=0u && deferred!=0u && t<entrance){
         int delta=findMSB(q.node)-findMSB(deferred);
         bool ready=q.node==deferred;
         uint shift=uint(max(delta,0));
         bool below=delta>=0 && ((q.node>>shift)^1u)==deferred;
         uint bit=0x80000000u>>shift;
#ifdef COMMAND_NODE_METRICS
         if(q.sampled && (ready || (below && (q.todo&bit)!=0u))){
            Words nodeStats=Words(uvec2(0xf88ab123u,0xf88ab124u));
            atomicAdd(nodeStats.w[3],1u);
         }
#endif
         if(ready)advanceNode(q,1u);
         else if(below)q.todo&=~bit;
         deferred=0u;
      }
#endif
   }
   return false;
}
#ifdef TRANSFORMS
// The top-level builder preserves instance slots when ordering leaf links.
// A row-major Vulkan 3x4 transform is four columns of three components here.
mat4x3 instanceMatrix(uvec2 root,int id,uint start) {
   Words t=Words(root);
   uint word=(t.w[9]>>2)+32*uint(id)+start;
   mat4x3 m;
   for(uint c=0;c<4;c++)for(uint r=0;r<3;r++)
      m[c][r]=uintBitsToFloat(t.w[word+4*r+c]);
   return m;
}
mat4x3 cqCommittedForward(inout Query q){return instanceMatrix(q.root,q.committed.instance,18);}
mat4x3 cqCandidateForward(inout Query q){return instanceMatrix(q.root,q.candidate.instance,18);}
mat4x3 cqCommittedInverse(inout Query q){return instanceMatrix(q.root,q.committed.instance,4);}
mat4x3 cqCandidateInverse(inout Query q){return instanceMatrix(q.root,q.candidate.instance,4);}
vec3 objectRay(inout Query q,int id,float w) {
   mat4x3 m=instanceMatrix(q.root,id,4);
   mat3x4 rows=transpose(m);
   vec3 value;
   vec3 v=w==0?q.direction:q.origin;
   if(w!=0){
      Words t=Words(q.root);
      uint i=(t.w[9]>>2)+32*uint(id);
      if(relativeOrigin(uvec2(t.w[i],t.w[i+1]),m[3])){
         v-=instanceMatrix(q.root,id,18)[3];
         w=0.;
      }
   }
   for(uint j=0;j<3;j++)
      value[j]=applyRow(rows[j],v,w==0?0.:rows[j].w);
   return value;
}
vec3 cqCandidateOrigin(inout Query q){return objectRay(q,q.candidate.instance,1);}
vec3 cqCommittedOrigin(inout Query q){return objectRay(q,q.committed.instance,1);}
vec3 cqCandidateDirection(inout Query q){return objectRay(q,q.candidate.instance,0);}
vec3 cqCommittedDirection(inout Query q){return objectRay(q,q.committed.instance,0);}
mat3 positions(Hit h) {
   Words b=Words(h.tree);
   return mat3(read3(b,h.leaf),read3(b,h.leaf+3),read3(b,h.leaf+6));
}
mat3 cqCandidateVertices(inout Query q){return positions(q.candidate);}
mat3 cqCommittedVertices(inout Query q){return positions(q.committed);}
void cqTerminate(inout Query q){q.node=0;q.bottom=false;}
void cqGenerate(inout Query q) {
   if(q.candidate.t>=q.tmin && q.candidate.t<=q.committed.t){
      cqCommit(q);
      q.committed.kind=2;
   }
}
#endif
// This entry is stripped at link time. Only the helper functions are used.
void main() {
   Query q;
   cqStart(q);
   if(cqProceed(q)) cqCommit(q);
#ifdef TRANSFORMS
   mat4x3 m=cqCommittedForward(q)+cqCandidateForward(q)+cqCommittedInverse(q)+cqCandidateInverse(q);
   vec3 o=cqCandidateOrigin(q)+cqCommittedOrigin(q)+cqCandidateDirection(q)+cqCommittedDirection(q);
   mat3 vertices=cqCandidateVertices(q)+cqCommittedVertices(q);
   cqGenerate(q);
   cqTerminate(q);
#endif
}
)glsl",stdout)<0;
}
