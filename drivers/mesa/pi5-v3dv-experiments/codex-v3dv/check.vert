#version 450
layout(set=0,binding=0) uniform VertexColor { vec4 color; } v;
layout(location=0) flat out vec4 tint;
const vec2 local[6]=vec2[6](vec2(0,0),vec2(1,0),vec2(0,1),vec2(1,0),vec2(1,1),vec2(0,1));
void main() {
    vec2 p=local[gl_VertexIndex%6];
    gl_Position=vec4(-1.0+0.5*(p.x+float(gl_VertexIndex/6 + 3*gl_InstanceIndex)),2.0*p.y-1.0,0.0,1.0);
    tint=v.color;
}
