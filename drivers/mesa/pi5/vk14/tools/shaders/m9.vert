#version 460
// VK_KHR_maintenance9: inputs without vertex attributes read (0, 0, 0, 1).
layout(location = 0) in vec4 a;
layout(location = 1) in uvec4 u;
layout(location = 0) flat out uvec4 v;
void main() {
   v = uvec4(floatBitsToUint(a.x) + floatBitsToUint(a.y) + u.x + u.y,
             floatBitsToUint(a.w), u.w, floatBitsToUint(a.z) + u.z);
   gl_Position = vec4((float(gl_VertexIndex) + 0.5) / 16.0 - 1.0, 0.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
