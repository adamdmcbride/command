#version 460
// Pass-through geometry shader: the cull distances come from this stage.
layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;
in gl_PerVertex { vec4 gl_Position; float gl_CullDistance[6]; } gl_in[];
out gl_PerVertex { vec4 gl_Position; float gl_CullDistance[6]; };
layout(location = 0) flat in uvec4 vin[];
layout(location = 0) flat out uvec4 v;
void main() {
   for (int k = 0; k < 3; k++) {
      gl_Position = gl_in[k].gl_Position;
      for (int d = 0; d < 6; d++)
         gl_CullDistance[d] = gl_in[k].gl_CullDistance[d];
      v = vin[k];
      EmitVertex();
   }
   EndPrimitive();
}
