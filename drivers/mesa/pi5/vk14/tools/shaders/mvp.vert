#version 460
// multiViewport: one point; the geometry shader makes one quad per viewport.
void main() { gl_Position = vec4(0.0, 0.0, 0.5, 1.0); }
