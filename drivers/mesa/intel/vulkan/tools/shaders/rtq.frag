#version 460
#extension GL_EXT_ray_query : require
// rtq probe, fragment stage: the same ray per pixel as rtq.comp; writes
// (type, primitive, custom index, t bits).
layout(set = 0, binding = 0) uniform accelerationStructureEXT tlas;
layout(push_constant) uniform P { uint w, h; float x0, y0, x1, y1; uint flags, pad; } p;
layout(location = 0) out uvec4 color;
void main()
{
   uvec2 r = uvec2(gl_FragCoord.xy);
   vec2 xy = vec2(p.x0 + (r.x + 0.37) * (p.x1 - p.x0) / p.w, p.y0 + (r.y + 0.61) * (p.y1 - p.y0) / p.h);
   rayQueryEXT rq;
   rayQueryInitializeEXT(rq, tlas, p.flags, 0xFF, vec3(xy, 5.0), 0.0, vec3(0, 0, -1), 100.0);
   while (rayQueryProceedEXT(rq)) {
      if (rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionAABBEXT)
         rayQueryGenerateIntersectionEXT(rq, 4.0);
      else
         rayQueryConfirmIntersectionEXT(rq);
   }
   uint type = rayQueryGetIntersectionTypeEXT(rq, true);
   color = type == 0u ? uvec4(0) :
           uvec4(type, rayQueryGetIntersectionPrimitiveIndexEXT(rq, true),
                 rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true),
                 floatBitsToUint(rayQueryGetIntersectionTEXT(rq, true)));
}
