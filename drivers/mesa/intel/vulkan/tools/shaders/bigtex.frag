#version 460
// Implicit-LOD sampling (derivatives) of one sampled image picked by a push-constant index
#extension GL_EXT_nonuniform_qualifier : require
layout(set = 0, binding = 1) uniform sampler s;
layout(set = 0, binding = 3) uniform texture2D t[];
layout(push_constant) uniform P { uint n, mt, mc, nc, idx; };
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 o;
void main() {
   vec2 q = uv * vec2(0.35, 1.7) + vec2(0.05 * uv.y * uv.y, 0.0);
   o = texture(sampler2D(t[idx], s), q);
}
