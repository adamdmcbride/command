// SPDX-License-Identifier: MIT
// Eight rays share just two origins. Geometry alone cannot distinguish
// the six misses from the two hits in the regular order-probe oracle.
#include <cstdio>
int main() {
    return std::fputs(R"glsl(#version 460
#extension GL_EXT_ray_query : require
#ifdef ATTRIBUTES
#extension GL_EXT_ray_tracing_position_fetch : require
#endif
#ifdef ADDRESS
layout(push_constant) uniform Root {uvec2 reference;} root;
#endif
layout(local_size_x=8) in;
layout(set=0,binding=0,std430) writeonly buffer Results { uvec4 hits[]; };
layout(set=0,binding=1) uniform accelerationStructureEXT scene;
void main() {
    uint i=gl_GlobalInvocationID.x;
    uint visible=i<4?1u:128u;
    uint masks[4]=uint[4](visible,129u^visible,2u,0u);
#ifdef QUERY_ARRAY
    rayQueryEXT queries[3];
    uint slot=i%3;
#define q queries[slot]
#else
    rayQueryEXT q;
#endif
#ifdef AXIAL_ORIGIN
    // The first ray in each group starts two units in front of the
    // triangle. The other three start on it. The open axial profile must
    // report only the two ordinary hits, including with a zero lower bound.
    bool before=i%4==0;
    vec3 origin=vec3(float(i/4)+0.0625,-0.375,before?0.0:2.0);
    vec3 direction=vec3(0,0,1);
    rayQueryInitializeEXT(q,scene,gl_RayFlagsOpaqueEXT,
        visible,origin,i%4==3?1e-9:0.0,direction,before?3.0:0.01);
#elif defined(ORIGIN_PLANE)
    // Interior start on z=2, oblique enough that the projected depth
    // uses X. Include t=0 in two intervals, exclude it in the others.
    float signX=i<4?1.0:-1.0;
    vec3 origin=vec3(float(i/4)+0.0625,-0.375,2.);
    vec3 direction=vec3(signX*0.875,-0.3125,0.4375);
    rayQueryInitializeEXT(q,scene,gl_RayFlagsOpaqueEXT|gl_RayFlagsTerminateOnFirstHitEXT,
        visible,origin,i%4==0?0.:1e-9,direction,0.01);
#else
#ifdef GRAZING
    // At t=2 this ray hits the lower edge (y=-1) of the near triangle.
    // The reciprocal product rounds to 1.99999988 on an unpadded box.
    vec3 origin=vec3(float(i/4),-0.892578125,0);
    vec3 direction=vec3(0,-0.0537109375,1);
#else
    vec3 origin=vec3(float(i/4),0,0),direction=vec3(0,0,1);
#endif
#ifdef FAR_ORIGIN
    origin.x+=65535.;
#endif
#ifdef SHARED_EDGE
    rayQueryInitializeEXT(q,scene,gl_RayFlagsNoOpaqueEXT,masks[i%4],
#elif defined(ADDRESS)
    rayQueryInitializeEXT(q,accelerationStructureEXT(root.reference),gl_RayFlagsOpaqueEXT,masks[i%4],
#else
    rayQueryInitializeEXT(q,scene,gl_RayFlagsOpaqueEXT,masks[i%4],
#endif
                          origin,0.001,direction,100.0);
#endif
#ifdef QUERY_ARRAY
    // Initializing and terminating a second query must not affect the first.
    uint other=(slot+1)%3;
    rayQueryInitializeEXT(queries[other],scene,gl_RayFlagsNoOpaqueEXT,visible,origin,0.001,direction,100.0);
    if(!rayQueryProceedEXT(queries[other])){hits[i]=uvec4(42);return;}
    rayQueryTerminateEXT(queries[other]);
    if(rayQueryProceedEXT(queries[other])){hits[i]=uvec4(43);return;}
#endif
#ifdef SHARED_EDGE
    // Inspect every candidate. Only the owner of the edge may report a hit.
    uint candidates=0;
    while(rayQueryProceedEXT(q)){
        ++candidates;
        if(rayQueryGetIntersectionPrimitiveIndexEXT(q,false)==1)
            rayQueryConfirmIntersectionEXT(q);
    }
    if(candidates!=uint(i%4==0)){hits[i]=uvec4(42);return;}
#elif defined(PROCEDURAL)
    while(rayQueryProceedEXT(q)){
        if(rayQueryGetIntersectionTypeEXT(q,false)==gl_RayQueryCandidateIntersectionAABBEXT &&
           rayQueryGetIntersectionCandidateAABBOpaqueEXT(q) &&
           rayQueryGetIntersectionPrimitiveIndexEXT(q,false)==1){
            rayQueryGenerateIntersectionEXT(q,2.);
            rayQueryTerminateEXT(q);
        }
    }
#else
    while(rayQueryProceedEXT(q)) {}
#endif
    uvec4 value=uvec4(0);
#ifdef PROCEDURAL
    const uint expected=gl_RayQueryCommittedIntersectionGeneratedEXT;
#else
    const uint expected=gl_RayQueryCommittedIntersectionTriangleEXT;
#endif
    if(rayQueryGetIntersectionTypeEXT(q,true)==expected) {
        value=uvec4(1,rayQueryGetIntersectionPrimitiveIndexEXT(q,true),
                    rayQueryGetIntersectionInstanceCustomIndexEXT(q,true),
                    floatBitsToUint(rayQueryGetIntersectionTEXT(q,true)));

#ifdef FAR_ORIGIN
        if(rayQueryGetIntersectionObjectRayOriginEXT(q,true)!=vec3(0)||
           rayQueryGetIntersectionObjectRayDirectionEXT(q,true)!=direction)value=uvec4(42);
#endif
#ifdef ATTRIBUTES
        vec3 v[3];
        rayQueryGetIntersectionTriangleVertexPositionsEXT(q,true,v);
        if(rayQueryGetWorldRayOriginEXT(q)!=origin||rayQueryGetWorldRayDirectionEXT(q)!=direction||
           rayQueryGetRayFlagsEXT(q)!=gl_RayFlagsOpaqueEXT||rayQueryGetRayTMinEXT(q)!=0.001||
           rayQueryGetIntersectionObjectRayOriginEXT(q,true)!=vec3(0)||
           rayQueryGetIntersectionObjectRayDirectionEXT(q,true)!=direction||
           v[0]!=vec3(-0.35,-1,2)||v[1]!=vec3(0.35,-1,2)||v[2]!=vec3(0,1,2))
            value=uvec4(42);
#endif
    }
    hits[i]=value;
}
)glsl",stdout)<0;
}
