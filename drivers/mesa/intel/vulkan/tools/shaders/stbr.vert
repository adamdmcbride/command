#version 460
#extension GL_EXT_nonuniform_qualifier : require
/* storage texel buffer reads (imageLoad) from the vertex stage, nonuniform index */
layout(set = 0, binding = 0, rgba32f) uniform readonly imageBuffer tb[8];
layout(location = 0) flat out vec4 c;
void main() {
   uint g = uint(gl_VertexIndex);
   c = imageLoad(tb[nonuniformEXT(g % 8u)], int(g / 8u));
   gl_Position = vec4((float(g) + 0.5) / 32.0 - 1.0, 0.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
