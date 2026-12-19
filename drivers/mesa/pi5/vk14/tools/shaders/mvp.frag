#version 460
// Viewport index from the geometry shader, and window depth to check each
// viewport's depth range.
layout(location = 0) flat in uvec4 v;
layout(location = 0) out uvec4 o;
void main() { o = uvec4(v.x, uint(gl_FragCoord.z * 1000.0 + 0.5), uint(gl_ViewportIndex), 1u); }
