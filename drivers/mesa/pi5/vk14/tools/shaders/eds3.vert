#version 460
// One triangle per draw in a 16x16 cell at (p.cell * 16, 0): flat output is
// (vertex index + 1) * 10, so the provoking vertex shows in the colour.
layout(push_constant) uniform P { uint cell; } p;
layout(location = 0) flat out uvec4 v;
void main() {
   const vec2 c[3] = vec2[](vec2(1.5, 1.5), vec2(14.5, 1.5), vec2(1.5, 14.5));
   vec2 px = c[gl_VertexIndex] + vec2(float(p.cell) * 16.0, 0.0);
   uint k = uint(gl_VertexIndex + 1) * 10u;
   v = uvec4(k, k + 1u, k + 2u, k + 3u);
   gl_Position = vec4(px.x / 64.0 - 1.0, px.y / 8.0 - 1.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
