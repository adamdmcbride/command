#version 450
// The current path's last step, for timing beside the resolve: one bilinear
// sample of the low-resolution frame per output pixel.
layout(set = 0, binding = 0) uniform sampler2D low;
layout(push_constant) uniform Params {
	ivec2 size;
} pc;
layout(location = 0) out vec4 out_color;

void main() {
	out_color = vec4(textureLod(low, gl_FragCoord.xy / vec2(pc.size), 0.0).rgb, 1.0);
}
