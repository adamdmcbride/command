#version 450
#extension GL_EXT_buffer_reference : require
layout(buffer_reference, std430, buffer_reference_align=16) readonly buffer IndirectColor { vec4 value; };
layout(set=0,binding=2) uniform Address { IndirectColor ptr; } a;
layout(set=0,binding=0) uniform VertexColor { vec4 color; } v;
layout(location=0) flat out vec4 tint;
const vec2 local[6]=vec2[6](vec2(0,0),vec2(1,0),vec2(0,1),vec2(1,0),vec2(1,1),vec2(0,1));
void main() {
    vec2 p=local[gl_VertexIndex%6];
    gl_Position=vec4(-1.0+0.5*(p.x+float(gl_VertexIndex/6 + 3*gl_InstanceIndex)),2.0*p.y-1.0,0.0,1.0);
    tint=v.color+a.ptr.value;
}
