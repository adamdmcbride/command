#version 460
#extension GL_EXT_ray_tracing : require
// both hit groups: triangles (barycentrics) and boxes (rtpipe.rint)
struct Payload { uvec4 a; uvec4 b; };
layout(location = 0) rayPayloadInEXT Payload p;
hitAttributeEXT vec2 attr;
void main()
{
   p.a = uvec4(gl_HitKindEXT, floatBitsToUint(gl_HitTEXT), uint(gl_InstanceCustomIndexEXT), uint(gl_PrimitiveID));
   p.b = uvec4(floatBitsToUint(attr.x), floatBitsToUint(attr.y), uint(gl_InstanceID), 0x1234u + uint(gl_GeometryIndexEXT));
}
