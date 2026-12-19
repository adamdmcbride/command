#version 450
#extension GL_EXT_multiview : require
// tesslast.c: multiview with tessellation; the TES reads gl_ViewIndex.
layout(triangles, equal_spacing, ccw) in;
layout(location = 0) flat out uint v;
void main()
{
   vec3 c = gl_TessCoord;
   gl_Position = c.x * gl_in[0].gl_Position + c.y * gl_in[1].gl_Position +
                 c.z * gl_in[2].gl_Position;
   v = 10u * gl_ViewIndex + 7u;
}
