#version 460
#extension GL_EXT_nonuniform_qualifier : require
/* storage texel buffer writes from the fragment stage, nonuniform index */
layout(set = 0, binding = 0, rgba32f) uniform imageBuffer tb[8];
layout(location = 0) out vec4 o;
void main() {
   uint g = uint(gl_FragCoord.x);
   uint i = g % 8u;
   imageStore(tb[nonuniformEXT(i)], int(g / 8u), vec4(float(g), float(i), 0.25, 1.0));
   o = vec4(1.0);
}
