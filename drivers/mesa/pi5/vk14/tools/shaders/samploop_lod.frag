#version 450
// samploop.c: the dEQP descriptor_indexing.sampler_in_loop shape: a loop with
// push-constant bounds, the index from a texel buffer, a separate SAMPLER
// array indexed non-uniformly, one texture
#extension GL_EXT_nonuniform_qualifier : require
layout(set = 0, binding = 0) uniform texture2D tex;
layout(set = 0, binding = 1) uniform sampler samps[16];
layout(set = 0, binding = 2) uniform isamplerBuffer iter;
layout(push_constant) uniform P { int lo, hi; } pc;
layout(location = 0) out vec4 o;
void main()
{
   vec2 uv = gl_FragCoord.xy / 16.0;
   vec4 s = vec4(0);
   for (int i = pc.lo; i < pc.hi; ++i) {
      int idx = texelFetch(iter, i).x;
      s += textureLod(nonuniformEXT(sampler2D(tex, samps[idx])), uv, 0.0);
   }
   o = s / float(pc.hi - pc.lo);
}
