#version 450
layout(location = 0) in vec4 a;
layout(location = 0) out uvec4 o;
void main() { o = uvec4(uint(a.x), 1u, 2u, 3u); }
