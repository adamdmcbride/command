// SPDX-License-Identifier: MIT
// Offline diagnostics for the shared reference host. Each triplet records the
// closest hit, object ray origin and object ray direction for one world ray.
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
namespace {
const char *shader=R"(#version 460
#ifdef QUERY
#extension GL_EXT_ray_query : require
layout(local_size_x=16,local_size_y=8) in;
#else
#extension GL_EXT_ray_tracing : require
struct Result { vec4 hit; vec4 origin; vec4 dir; };
#endif
#if defined(HIT) || defined(MISS)
layout(location=0) rayPayloadInEXT Result p;
#ifdef HIT
hitAttributeEXT vec2 coords;
void main(){
#ifdef MATRIX
    mat3x4 rows=transpose(gl_WorldToObjectEXT);
    p.hit=rows[0];p.origin=rows[1];p.dir=rows[2];
#else
    p.hit=vec4(coords,gl_HitTEXT,float(gl_InstanceID*32+gl_PrimitiveID+1));
    p.origin=vec4(gl_ObjectRayOriginEXT,p.hit.w);p.dir=vec4(gl_ObjectRayDirectionEXT,p.hit.w);
#endif
}
#else
void main(){p.hit=vec4(0);p.origin=p.dir=vec4(0);}
#endif
#else
layout(binding=0,rgba32f) uniform writeonly image2D outputImage;
layout(binding=1) uniform accelerationStructureEXT scene;
#ifndef QUERY
layout(location=0) rayPayloadEXT Result p;
#endif
void main(){
#ifdef QUERY
    ivec2 pixel=ivec2(gl_GlobalInvocationID.xy);
#else
    ivec2 pixel=ivec2(gl_LaunchIDEXT.xy);
#endif
    ivec2 dim=imageSize(outputImage);
    if(any(greaterThanEqual(pixel,dim)))return;
    int lane=pixel.x%3;
    vec2 s=(vec2(pixel.x/3,pixel.y)+0.5)/vec2(dim.x/3,dim.y);
    vec3 o=vec3(0.25,-0.125,13.25);
#ifdef FIXED_RAYS
    // Same camera and directions up to a constant scale, exactly representable
    // in binary32. Remove differences in normalization between shader stages.
    vec3 d=vec3((float(pixel.x/3)-127.5)*189.,(float(pixel.y)-287.5)*84.,-30528.);
#else
    vec3 d=normalize(vec3((s-0.5)*21.0,-o.z));
#endif
    vec4 value=vec4(0);
#ifdef QUERY
    rayQueryEXT q;
    rayQueryInitializeEXT(q,scene,gl_RayFlagsOpaqueEXT,255,o,0.0,d,1000.0);
    while(rayQueryProceedEXT(q)){}
    if(rayQueryGetIntersectionTypeEXT(q,true)==gl_RayQueryCommittedIntersectionTriangleEXT){
        int id=rayQueryGetIntersectionInstanceIdEXT(q,true)*32+rayQueryGetIntersectionPrimitiveIndexEXT(q,true)+1;
    #ifdef MATRIX
        mat3x4 rows=transpose(rayQueryGetIntersectionWorldToObjectEXT(q,true));
        value=rows[lane];
#else
        value=lane==0?vec4(rayQueryGetIntersectionBarycentricsEXT(q,true),rayQueryGetIntersectionTEXT(q,true),float(id))
             :lane==1?vec4(rayQueryGetIntersectionObjectRayOriginEXT(q,true),float(id))
                     :vec4(rayQueryGetIntersectionObjectRayDirectionEXT(q,true),float(id));
#endif
    }
#else
    traceRayEXT(scene,gl_RayFlagsOpaqueEXT,255,0,0,0,o,0,d,1000,0);
    value=lane==0?p.hit:(lane==1?p.origin:p.dir);
#endif
    imageStore(outputImage,pixel,value);
}
#endif
)";
using Row=std::array<float,12>;
std::vector<Row> load(const char *name){
    std::ifstream f(name,std::ios::binary|std::ios::ate);
    auto bytes=f.tellg();
    if(bytes!=768*576*16)throw std::runtime_error("Expected a 768x576 rgba32f triplet dump");
    std::vector<Row> rows(size_t(bytes)/sizeof(Row));
    f.seekg(0);
    if(!f.read(reinterpret_cast<char*>(rows.data()),bytes))throw std::runtime_error("Read failed");
    for(auto &row:rows){
        for(float x:row)if(!std::isfinite(x))throw std::runtime_error("Invalid value");
        if(row[3]!=row[7]||row[3]!=row[11]||row[3]<0||row[3]>441*32||std::floor(row[3])!=row[3])
            throw std::runtime_error("Inconsistent IDs");
    }
    return rows;
}
}
int main(int argc,char** argv)try{
    if(argc==1){std::cout<<shader;return 0;}
    if(argc!=3)throw std::runtime_error("ray-compare native.rgba compute.rgba");
    auto a=load(argv[1]),b=load(argv[2]);
    int missing=0,extra=0,other=0,same=0;
    std::array<int,4> exact{};
    std::array<double,4> sums{},peak{};
    for(size_t i=0;i<a.size();i++){
        auto &x=a[i],&y=b[i];
        if(!x[3]){extra+=bool(y[3]);continue;}
        if(!y[3]){++missing;continue;}
        if(x[3]!=y[3]){++other;continue;}
        ++same;
        std::array<double,4> error{};
        for(int j=0;j<12;++j){
            int k=j<2?0:j<4?1:j/4+1;
            error[k]=std::max(error[k],std::abs(double(x[j])-y[j]));
        }
        for(int k=0;k<4;++k){exact[k]+=error[k]==0;sums[k]+=error[k];peak[k]=std::max(peak[k],error[k]);}
    }
    if(!same)throw std::runtime_error("No common hits");
    std::cout<<"rays="<<a.size()<<" matched="<<same<<" missing="<<missing<<" extra="<<extra<<" wrong_id="<<other<<"\n";
    int i=0;
    for(auto name:{"barycentric","distance","object_origin","object_direction"}){
        std::cout<<name<<" exact="<<exact[i]<<" mean="<<sums[i]/same<<" max="<<peak[i]<<"\n";++i;
    }
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
