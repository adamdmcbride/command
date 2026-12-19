#version 460
#extension GL_EXT_nonuniform_qualifier : require
/* storage texel buffer reads (imageLoad) from the fragment stage, nonuniform index */
layout(set = 0, binding = 0, rgba32f) uniform readonly imageBuffer tb[8];
layout(location = 0) flat in vec4 c;
layout(location = 0) out vec4 o;
layout(set = 0, binding = 1) buffer O { vec4 fs[64]; vec4 vs[64]; };
void main() {
   uint g = uint(gl_FragCoord.x);
   fs[g] = imageLoad(tb[nonuniformEXT(g % 8u)], int(g / 8u));
   vs[g] = c;
   o = vec4(1.0);
}
