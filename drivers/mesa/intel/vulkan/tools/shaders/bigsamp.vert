#version 460
#extension GL_EXT_nonuniform_qualifier : require
/* vertex-stage (vec4) version of bigsamp.comp: one point per pick */
layout(set = 0, binding = 0) uniform texture2D t;
layout(set = 0, binding = 1) buffer O { vec4 o[]; };
layout(set = 0, binding = 2) uniform sampler s[];
layout(push_constant) uniform P { uint n; uint stage; };
uint pick(uint j) { return j == 0u ? n - 1u : (j * 40961u + 7u) % n; }
void main() {
   uint j = uint(gl_VertexIndex);
   o[1024u + j] = textureLod(sampler2D(t, s[nonuniformEXT(pick(j))]), vec2(1.375, 0.5), 0.0);
   gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
