#version 450
#extension GL_EXT_multiview : require
layout(location = 0) flat in uint v;
layout(location = 0) out uvec4 o;
void main()
{
   o = uvec4(v, uint(gl_ViewIndex), 5u, 1u);
}
