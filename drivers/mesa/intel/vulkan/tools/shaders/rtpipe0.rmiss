#version 460
#extension GL_EXT_ray_tracing : require
struct Payload { uvec4 a; uvec4 b; };
layout(location = 0) rayPayloadInEXT Payload p;
void main()
{
   p.a = uvec4(0);
   p.b = uvec4(0, 0, 0, 0xaaaa);
}
