#version 450
// tesslast.c: transform feedback from the TES (the last pre-rasterization
// stage): buffer 0 has a gap and a padded stride, buffer 1 the position.
layout(triangles, equal_spacing, ccw) in;
layout(xfb_buffer = 0, xfb_stride = 32) out;
layout(xfb_buffer = 1, xfb_stride = 16) out;
layout(location = 0, xfb_buffer = 0, xfb_offset = 0) out vec4 a;
layout(location = 1, xfb_buffer = 0, xfb_offset = 20) out float b;
out gl_PerVertex {
   layout(xfb_buffer = 1, xfb_offset = 0) vec4 gl_Position;
};
void main()
{
   vec3 c = gl_TessCoord;
   gl_Position = c.x * gl_in[0].gl_Position + c.y * gl_in[1].gl_Position +
                 c.z * gl_in[2].gl_Position;
   float w = dot(c, vec3(1.0, 2.0, 3.0));
   a = vec4(w, float(gl_PrimitiveID), 7.0, c.x + c.y + c.z);
   b = w + 100.0;
}
