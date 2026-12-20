#version 450
// The input patch size shifts the three output positions along X.
layout(vertices = 3) out;
void main()
{
   vec4 p = gl_in[gl_InvocationID].gl_Position;
   p.x += float(gl_PatchVerticesIn) * (1.0 / 64.0);
   gl_out[gl_InvocationID].gl_Position = p;
   if (gl_InvocationID == 0) {
      gl_TessLevelInner[0] = 1.0;
      gl_TessLevelOuter[0] = 1.0;
      gl_TessLevelOuter[1] = 1.0;
      gl_TessLevelOuter[2] = 1.0;
   }
}
