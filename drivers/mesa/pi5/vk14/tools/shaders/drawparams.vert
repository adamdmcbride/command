#version 460
// shaderDrawParameters: every point lands at (VertexIndex, InstanceIndex) and
// carries BaseVertex, DrawIndex, BaseInstance and VertexIndex.
layout(location = 0) flat out uvec4 v;
void main() {
   v = uvec4(uint(gl_BaseVertex), uint(gl_DrawID), uint(gl_BaseInstance), uint(gl_VertexIndex));
   gl_Position = vec4((float(gl_VertexIndex) + 0.5) / 32.0 - 1.0,
                      (float(gl_InstanceIndex) + 0.5) / 4.0 - 1.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
