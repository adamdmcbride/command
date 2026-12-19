#version 460
// VK_EXT_vertex_input_dynamic_state: one pipeline, vertex formats set with
// vkCmdSetVertexInputEXT. mode 0: float a (x255), 1: uint b, 2: bits of c,
// 3: bits of a.
layout(location = 0) in vec4 a;
layout(location = 1) in uvec4 b;
layout(location = 2) in vec4 c;
layout(push_constant) uniform P { uint mode, row, inst; } p;
layout(location = 0) flat out uvec4 v;
void main() {
   if (p.mode == 0u) v = uvec4(a * 255.0 + 0.5);
   else if (p.mode == 1u) v = b;
   else if (p.mode == 3u) v = floatBitsToUint(a);
   else v = floatBitsToUint(c);
   float x = float(p.inst != 0u ? gl_InstanceIndex : gl_VertexIndex);
   gl_Position = vec4((x + 0.5) / 16.0 - 1.0, (float(p.row) + 0.5) / 4.0 - 1.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
