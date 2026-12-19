#version 450
// tesslast.c: cull distance from the TES with no geometry shader: patch 1
// is culled, patch 0 (v = 7) fills the target.
layout(triangles, equal_spacing, ccw) in;
layout(location = 0) flat out uint v;
out gl_PerVertex { vec4 gl_Position; float gl_CullDistance[1]; };
void main()
{
   vec3 c = gl_TessCoord;
   gl_Position = c.x * gl_in[0].gl_Position + c.y * gl_in[1].gl_Position +
                 c.z * gl_in[2].gl_Position;
   gl_CullDistance[0] = gl_PrimitiveID == 1 ? -1.0 : 1.0;
   v = 10u * uint(gl_PrimitiveID) + 7u;
}
