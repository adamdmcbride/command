#version 450
// pstess.c (as tl.vert): control points of a triangle larger than the target, one patch
// per 3 vertices.
void main()
{
   const vec2 c[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
   gl_Position = vec4(c[gl_VertexIndex % 3], 0.5, 1.0);
}
