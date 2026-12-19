#version 460
// shaderCullDistance: one quad per instance in quadrant i (y-major).
// 0: all distances >= 0 -> drawn      1: cd[0] < 0 everywhere -> culled
// 2: cd[0] < 0 at one vertex of each triangle -> drawn
// 3: cd[5] < 0 everywhere (second varying vec4) -> culled
out gl_PerVertex { vec4 gl_Position; float gl_CullDistance[6]; };
layout(location = 0) flat out uvec4 v;
const vec2 c[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(1, 0), vec2(1, 1), vec2(0, 1));
void main() {
   uint k = uint(gl_VertexIndex) % 6u, i = uint(gl_InstanceIndex);
   vec2 o = vec2((i & 1u) != 0u ? 0.0 : -1.0, (i >> 1u) != 0u ? 0.0 : -1.0);
   gl_Position = vec4(o + c[k], 0.0, 1.0);
   for (int d = 0; d < 6; d++)
      gl_CullDistance[d] = 1.0;
   if (i == 1u)
      gl_CullDistance[0] = -1.0;
   if (i == 2u && (k == 0u || k == 3u))
      gl_CullDistance[0] = -1.0;
   if (i == 3u)
      gl_CullDistance[5] = -2.0;
   v = uvec4(i + 1u, 0u, 0u, 1u);
}
