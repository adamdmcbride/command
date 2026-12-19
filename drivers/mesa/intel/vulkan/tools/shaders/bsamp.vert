#version 460
/* vec4 (Haswell VS) path of the bindless sampler handle */
layout(set = 0, binding = 0) uniform texture2D tex;
layout(set = 0, binding = 1) uniform sampler samps[200];
layout(push_constant) uniform P { uint k; };
layout(location = 0) flat out vec4 c;
void main() {
   c = textureLod(sampler2D(tex, samps[k]), vec2(1.375, 0.5), 0.0);
   gl_Position = vec4((float(k) + 0.5) / 100.0 - 1.0, 0.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
