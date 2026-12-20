#version 450
// One triangle over the target; uv 0..1 with y down, as the framebuffer.
layout(location = 0) out vec2 uv;
void main() {
	uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
	gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
