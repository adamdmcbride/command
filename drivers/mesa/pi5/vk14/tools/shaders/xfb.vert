#version 450
/* VK_EXT_transform_feedback check: buffer 0 has a gap and a padded stride,
 * buffer 1 captures the position. */
layout(xfb_buffer = 0, xfb_stride = 32) out;
layout(xfb_buffer = 1, xfb_stride = 16) out;
layout(location = 0, xfb_buffer = 0, xfb_offset = 0) out vec4 a;
layout(location = 1, xfb_buffer = 0, xfb_offset = 20) out float b;
out gl_PerVertex {
   layout(xfb_buffer = 1, xfb_offset = 0) vec4 gl_Position;
   float gl_PointSize;
};
void main()
{
   float v = float(gl_VertexIndex);
   a = vec4(v, v * 2.0, float(gl_InstanceIndex), 7.0);
   b = v + 100.0;
   gl_Position = vec4((v + 0.5) / 16.0 - 1.0, -0.5, 0.25, 1.0);
   gl_PointSize = 1.0;
}
