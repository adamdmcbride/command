#version 460
// multiViewport: a quad larger than clip space for each of 4 viewports, so
// each viewport's bounds must cut it (nothing leaks into its neighbours).
layout(points) in;
layout(triangle_strip, max_vertices = 16) out;
layout(location = 0) flat out uvec4 v;
void main() {
   for (int i = 0; i < 4; i++) {
      for (int k = 0; k < 4; k++) {
         gl_ViewportIndex = i;
         v = uvec4(uint(i + 1), 0u, 0u, 1u);
         gl_Position = vec4((k & 1) != 0 ? 1.5 : -1.5, (k & 2) != 0 ? 1.5 : -1.5, 0.5, 1.0);
         EmitVertex();
      }
      EndPrimitive();
   }
}
