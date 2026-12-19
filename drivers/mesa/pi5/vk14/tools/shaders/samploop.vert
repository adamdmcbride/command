#version 450
// samploop.c: one triangle over the whole target
void main()
{
   vec2 p = vec2((gl_VertexIndex & 1) * 4 - 1, (gl_VertexIndex & 2) * 2 - 1);
   gl_Position = vec4(p, 0, 1);
}
