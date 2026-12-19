#version 460
// No draw parameters: multi-record indirect draws stay one packet.
layout(location = 0) flat out uvec4 v;
void main() {
   v = uvec4(uint(gl_VertexIndex), uint(gl_InstanceIndex), 77u, 0u);
   gl_Position = vec4((float(gl_VertexIndex) + 0.5) / 32.0 - 1.0,
                      (float(gl_InstanceIndex) + 0.5) / 4.0 - 1.0, 0.0, 1.0);
   gl_PointSize = 1.0;
}
