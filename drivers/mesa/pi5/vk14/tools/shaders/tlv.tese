#version 450
#extension GL_ARB_shader_viewport_layer_array : require
// tesslast.c: the TES selects the viewport (patch N -> viewport N).
layout(triangles, equal_spacing, ccw) in;
layout(location = 0) flat out uint v;
void main()
{
   vec3 c = gl_TessCoord;
   gl_Position = c.x * gl_in[0].gl_Position + c.y * gl_in[1].gl_Position +
                 c.z * gl_in[2].gl_Position;
   gl_ViewportIndex = gl_PrimitiveID;
   v = 10u * uint(gl_PrimitiveID) + 7u;
}
