#version 450
// pstess.c: levels per patch (gl_PrimitiveID) from table TABLE; outer[3]
// and inner[1] only matter for quads.
layout(vertices = 3) out;
layout(constant_id = 0) const int TABLE = 0;
const vec4 OUTER[5][5] = vec4[5][5](
   vec4[5](vec4(1, 1, 1, 0), vec4(3, 3, 3, 0), vec4(2, 1, 1, 0), vec4(0, 4, 4, 0), vec4(1.2, 1, 1, 0)),
   vec4[5](vec4(1, 1, 1, 1), vec4(2, 2, 2, 2), vec4(1, 1, 1, 2), vec4(1), vec4(1)),
   vec4[5](vec4(1, 1, 1, 1), vec4(3, 3, 3, 3), vec4(1), vec4(1), vec4(1)),
   vec4[5](vec4(1, 1, 0, 0), vec4(3, 4, 0, 0), vec4(2.2, 0, 0, 0), vec4(1), vec4(1)),
   vec4[5](vec4(3, 3, 3, 0), vec4(1, 1, 1, 0), vec4(1), vec4(1), vec4(1)));
const vec2 INNER[5][5] = vec2[5][5](
   vec2[5](vec2(1, 0), vec2(3, 0), vec2(1, 0), vec2(4, 0), vec2(2.5, 0)),
   vec2[5](vec2(1, 1), vec2(2, 2), vec2(1, 1), vec2(1), vec2(1)),
   vec2[5](vec2(1, 1), vec2(3, 5), vec2(1), vec2(1), vec2(1)),
   vec2[5](vec2(1), vec2(1), vec2(1), vec2(1), vec2(1)),
   vec2[5](vec2(3, 0), vec2(1, 0), vec2(1), vec2(1), vec2(1)));
void main()
{
   gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;
   if (gl_InvocationID == 0) {
      vec4 o = OUTER[TABLE][gl_PrimitiveID];
      vec2 i = INNER[TABLE][gl_PrimitiveID];
      gl_TessLevelOuter[0] = o.x; gl_TessLevelOuter[1] = o.y;
      gl_TessLevelOuter[2] = o.z; gl_TessLevelOuter[3] = o.w;
      gl_TessLevelInner[0] = i.x; gl_TessLevelInner[1] = i.y;
   }
}
