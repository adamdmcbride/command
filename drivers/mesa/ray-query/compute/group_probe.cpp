// SPDX-License-Identifier: MIT
// Exercise the transform through the ordinary Vulkan loader and the same
// eight-result storage buffer used by the query tests.
#include <cstdio>
int main(){
    return std::fputs(R"glsl(#version 460
layout(local_size_x=24,local_size_y=24) in;
layout(set=0,binding=0,std430) writeonly buffer Output { uvec4 result[]; };
shared uint tile[24][24];
void main() {
    uint id=gl_LocalInvocationIndex;
    uvec2 logical=gl_GlobalInvocationID.xy;
    tile[gl_LocalInvocationID.y][gl_LocalInvocationID.x]=id+1;
    barrier();
    if(gl_LocalInvocationIndex>=8)return;
    bool ok=id==gl_LocalInvocationIndex&&all(equal(logical,uvec2(id,0)))&&
            all(equal(gl_WorkGroupSize,uvec3(24,24,1)));
    for(uint i=id;i<576;i+=8)
        if(tile[i/24][i%24]!=i+1)ok=false;
    result[id]=!ok?uvec4(999):id%4==0?uvec4(1,1,17+id/4,0x40000000u):uvec4(0);
}
)glsl",stdout)<0;
}
