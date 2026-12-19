#version 460
/* vec4 (Haswell VS) path of runtime texel offsets */
#extension GL_EXT_texture_offset_non_const : require
layout(set = 0, binding = 0) uniform usampler2D s;
layout(std430, set = 0, binding = 1) buffer I { ivec4 inp[]; };
layout(std430, set = 0, binding = 2) buffer O { uvec4 o[]; };
layout(push_constant) uniform P { ivec2 u; };
void main() {
   uint i = uint(gl_VertexIndex);
   ivec4 v = inp[i];
   int L = int(i % 4u);
   float size = float(16 >> L);
   vec2 uv = (vec2(v.zw) + 0.5) / size;
   o[2048u + i * 2u + 0u] = textureLodOffset(s, uv, float(L), v.xy);
   o[2048u + i * 2u + 1u] = textureLodOffset(s, uv, float(L), u);
   gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
