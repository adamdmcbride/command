#version 450
#extension GL_ARB_shader_viewport_layer_array : require
// tesslast.c: the TES selects the layer (patch N -> layer N & 1); patch 2 is
// culled by gl_CullDistance and must not appear.
layout(triangles, equal_spacing, ccw) in;
layout(location = 0) flat out uint v;
out gl_PerVertex { vec4 gl_Position; float gl_CullDistance[1]; };
void main()
{
   vec3 c = gl_TessCoord;
   gl_Position = c.x * gl_in[0].gl_Position + c.y * gl_in[1].gl_Position +
                 c.z * gl_in[2].gl_Position;
   gl_Layer = gl_PrimitiveID & 1;
   gl_CullDistance[0] = gl_PrimitiveID == 2 ? -1.0 : 1.0;
   v = 10u * uint(gl_PrimitiveID) + 7u;
}
