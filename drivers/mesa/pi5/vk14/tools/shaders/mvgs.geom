#version 450
#extension GL_EXT_multiview : require
// mvgs.c: an application geometry shader under multiview
layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;
layout(location = 0) flat out uint v;
void main()
{
   for (int i = 0; i < 3; i++) {
      gl_Position = gl_in[i].gl_Position;
      v = uint(gl_ViewIndex) * 10u + 7u;
      EmitVertex();
   }
   EndPrimitive();
}
