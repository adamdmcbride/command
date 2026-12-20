// SPDX-License-Identifier: MIT
// Input is the raw ray stream with relocated acceleration structure handles.
// Candidates that need the application's any-hit code are reported separately.
#include <cstdio>
#include "relay_layout.h"
int main(){
    return std::printf(R"glsl(#version 460
#extension GL_EXT_ray_query : require
#if defined(TILED) || defined(OFFSET_GRID)
layout(local_size_x=8,local_size_y=8) in;
#else
layout(local_size_x=64) in;
#endif
layout(set=0,binding=0,std430) readonly buffer Rays { uvec4 rows[]; } rays;
layout(set=0,binding=1,std430) writeonly buffer Hits { uvec4 rows[]; } hits;
void main(){
    uint i=gl_GlobalInvocationID.x;
#ifdef OFFSET_GRID
    // The offset-dispatch test starts at group (1,0,0). Reject a group
    // incorrectly moved across the boundary, leaving its output unwritten.
    if(i<8u || i>=520u)return;
    i-=8u;
#endif
#if defined(TILED) || defined(OFFSET_GRID)
    i+=(gl_GlobalInvocationID.y+gl_GlobalInvocationID.z*gl_NumWorkGroups.y*8)*gl_NumWorkGroups.x*8;
#endif
    vec4 a=uintBitsToFloat(rays.rows[i*3]),b=uintBitsToFloat(rays.rows[i*3+1]);
    uvec4 c=rays.rows[i*3+2];
    rayQueryEXT q;
    rayQueryInitializeEXT(q,accelerationStructureEXT(c.zw),c.x,c.y,a.xyz,a.w,b.xyz,b.w);
    uint needsShader=0;
#ifdef RELAY
    // Save the visible opaque hit at each suspension and the triangle
    // offered to application code. Never fabricate a procedural candidate.
    const uint stride=%uu;
    uint entries=0;
    while(rayQueryProceedEXT(q)){
        if(entries>=%uu || rayQueryGetIntersectionTypeEXT(q,false)!=gl_RayQueryCandidateIntersectionTriangleEXT){
            needsShader=1;
            break;
        }
        uint off=stride*i+2+4*entries;
        uvec4 best=uvec4(0),data=uvec4(0);
        if(rayQueryGetIntersectionTypeEXT(q,true)==gl_RayQueryCommittedIntersectionTriangleEXT){
            best=uvec4(1,rayQueryGetIntersectionInstanceIdEXT(q,true),
                rayQueryGetIntersectionGeometryIndexEXT(q,true),rayQueryGetIntersectionPrimitiveIndexEXT(q,true));
            data=uvec4(floatBitsToUint(vec3(rayQueryGetIntersectionTEXT(q,true),
                rayQueryGetIntersectionBarycentricsEXT(q,true))),rayQueryGetIntersectionFrontFaceEXT(q,true)?2:0);
        }
        hits.rows[off]=best;
        hits.rows[off+1]=data;
        hits.rows[off+2]=uvec4(1,rayQueryGetIntersectionInstanceIdEXT(q,false),
            rayQueryGetIntersectionGeometryIndexEXT(q,false),rayQueryGetIntersectionPrimitiveIndexEXT(q,false));
        hits.rows[off+3]=uvec4(floatBitsToUint(vec3(rayQueryGetIntersectionTEXT(q,false),
            rayQueryGetIntersectionBarycentricsEXT(q,false))),rayQueryGetIntersectionFrontFaceEXT(q,false)?2:0);
        entries++;
    }
    if(needsShader==0)needsShader=entries<<2;
#else
    while(rayQueryProceedEXT(q))needsShader=1;
#endif
    uvec4 id=uvec4(0),detail=uvec4(0,0,0,needsShader);
    if(rayQueryGetIntersectionTypeEXT(q,true)==gl_RayQueryCommittedIntersectionTriangleEXT){
        id=uvec4(1,rayQueryGetIntersectionInstanceIdEXT(q,true),
                 rayQueryGetIntersectionGeometryIndexEXT(q,true),
                 rayQueryGetIntersectionPrimitiveIndexEXT(q,true));
#ifdef RELAY
        if(rayQueryGetIntersectionFrontFaceEXT(q,true))detail.w|=2;
#endif
        detail.xyz=floatBitsToUint(vec3(rayQueryGetIntersectionTEXT(q,true),
                                        rayQueryGetIntersectionBarycentricsEXT(q,true)));
    }
#ifdef RELAY
    hits.rows[i*stride]=id;
    hits.rows[i*stride+1]=detail;
#else
    hits.rows[i*2]=id;
    hits.rows[i*2+1]=detail;
#endif
}
)glsl",relay_layout::replyWords/4,relay_layout::maxEvents)<0;
}
