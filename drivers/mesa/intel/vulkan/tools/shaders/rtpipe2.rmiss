#version 460
#extension GL_EXT_ray_tracing : require
struct P { uint v; uint level; };
layout(location = 0) rayPayloadInEXT P p;
void main()
{
   p.v = 50000u + p.level;
}
