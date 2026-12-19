#version 460
// robustBufferAccess2 vertex input: per-vertex R32G32B32_UINT (3 elements in
// range) and per-instance R32G32B32A32_UINT with divisor 2 (2 elements in range).
layout(location = 0) in uvec4 a;
layout(location = 1) in uvec4 b;
layout(location = 0) flat out uvec4 v;
layout(push_constant) uniform P { uint which; } p;
void main() {
   v = p.which == 0u ? a : b;
   gl_Position = vec4((float(gl_VertexIndex) + 0.5) / 4.0 - 1.0,
                      (float(gl_InstanceIndex) + 0.5) / 4.0 - 1.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
