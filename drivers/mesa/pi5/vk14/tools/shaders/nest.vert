#version 460
// Full-screen triangle; the colour is a push constant (nested.c).
layout(push_constant) uniform P { uint c; };
layout(location = 0) flat out uvec4 v;
void main() {
   v = uvec4(c, 0u, 0u, 1u);
   gl_Position = vec4(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
