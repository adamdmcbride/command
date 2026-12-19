#version 450
layout(set=0,binding=1) uniform FragmentColor { vec4 color; } f;
layout(location=0) flat in vec4 tint;
layout(location=0) out vec4 result;
void main() { result=tint+f.color; }
