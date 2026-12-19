#version 460
#extension GL_ARB_shader_viewport_layer_array : require
// VK_EXT_shader_viewport_index_layer: the vertex shader selects the viewport
// (no geometry shader). Four quads larger than clip space, one per viewport,
// the same picture mvp.geom makes.
layout(location = 0) flat out uvec4 v;
void main() {
   const int corner[6] = int[](0, 1, 2, 2, 1, 3);
   int i = gl_VertexIndex / 6;
   int k = corner[gl_VertexIndex % 6];
   gl_ViewportIndex = i;
   v = uvec4(uint(i + 1), 0u, 0u, 1u);
   gl_Position = vec4((k & 1) != 0 ? 1.5 : -1.5, (k & 2) != 0 ? 1.5 : -1.5, 0.5, 1.0);
}
