#version 460
// Reads DrawIndex only (no BaseVertex): single-record indirect draws are not split.
layout(location = 0) flat out uvec4 v;
void main() {
   v = uvec4(uint(gl_DrawID) + 500u, uint(gl_InstanceIndex), uint(gl_VertexIndex), 1u);
   gl_Position = vec4((float(gl_VertexIndex) + 0.5) / 32.0 - 1.0,
                      (float(gl_InstanceIndex) + 0.5) / 4.0 - 1.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
