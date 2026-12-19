#version 450
// pstess.c
layout(triangles, equal_spacing, point_mode) in;
void main()
{
   vec3 c = gl_TessCoord;
   gl_Position = c.x * gl_in[0].gl_Position + c.y * gl_in[1].gl_Position +
                 (1.0 - c.x - c.y) * gl_in[2].gl_Position;
}
