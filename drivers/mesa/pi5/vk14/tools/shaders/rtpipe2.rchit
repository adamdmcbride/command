#version 460
#extension GL_EXT_ray_tracing : require
// Recursion: below level 3 a second ray (2 to the right, down -z) whose
// payload this level combines with its own hit, read before and after the
// trace (the built-ins must survive it).
struct P { uint v; uint level; };
layout(location = 0) rayPayloadInEXT P p;
layout(location = 1) rayPayloadEXT P q;
layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;

void main()
{
   uint lvl = p.level;
   uint here = lvl * 1000u + uint(gl_PrimitiveID) * 100u + uint(gl_HitTEXT + 0.5);
   if (lvl < 3u) {
      q.v = 77777u;
      q.level = lvl + 1u;
      vec3 o = gl_WorldRayOriginEXT + vec3(2.0, 0.0, 0.0);
      traceRayEXT(tlas, gl_RayFlagsOpaqueEXT, 0xff, 0, 1, 0, o, 0.0, vec3(0, 0, -1), 100.0, 1);
      uint after = uint(gl_PrimitiveID) * 7u + uint(gl_HitTEXT + 0.5) + uint(gl_InstanceCustomIndexEXT);
      p.v = q.v * 3u + here + after;
   } else {
      p.v = here;
   }
}
