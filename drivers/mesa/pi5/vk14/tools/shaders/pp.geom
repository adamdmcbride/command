#version 450
// primprobe.c: two triangles out per triangle in
layout(triangles) in;
layout(triangle_strip, max_vertices = 6) out;
void main()
{
   for (int k = 0; k < 2; k++) {
      for (int i = 0; i < 3; i++) {
         gl_Position = gl_in[i].gl_Position * vec4(0.5, 0.5, 1.0, 1.0);
         EmitVertex();
      }
      EndPrimitive();
   }
}
