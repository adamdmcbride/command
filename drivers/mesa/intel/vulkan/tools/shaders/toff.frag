#version 460
/* implicit-LOD textureOffset in the fragment shader: a 16x16 target gives LOD 0, a 4x4 one
 * LOD 2 (mip above 0, where a coordinate shift would be wrong); offsets vary per pixel. */
#extension GL_EXT_texture_offset_non_const : require
layout(set = 0, binding = 0) uniform usampler2D s;
layout(push_constant) uniform P { ivec2 u; int div; };
layout(location = 0) out uvec4 c;
void main() {
   ivec2 p = ivec2(gl_FragCoord.xy);
   ivec2 off = ivec2((p.x * 3 + p.y) % 16 - 8, (p.y * 5 + p.x) % 16 - 8);
   c = textureOffset(s, gl_FragCoord.xy / float(div), off);
}
