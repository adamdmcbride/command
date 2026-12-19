# Turn Command's Godot canvas upscalers (godot/foundation/upscale_shaders_v1.gd) into GLSL compute.
import re, sys
src = open(sys.argv[1]).read()
consts = dict(re.findall(r'const (\w+) := """(.*?)"""', src, re.S))
consts["BILINEAR"] = "void fragment() { COLOR = vec4(stored(at(UV)), 1.0); }\n"
HEAD = """#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(binding = 0) uniform sampler2D picture;
layout(binding = 1, rgba8) uniform writeonly image2D shownImage;
layout(push_constant) uniform P { vec2 pixel; vec2 outSize; float sharpness; } pc;
#define pixel pc.pixel
#define sharpness pc.sharpness
vec2 UV; vec4 COLOR;
vec3 shown(vec3 c) { return c; }
vec3 stored(vec3 c) { return c; }
vec3 at(vec2 uv) { return textureLod(picture, uv, 0.0).rgb; }
"""
TAIL = """
void main() {
	uvec2 g = gl_GlobalInvocationID.xy;
	if (any(greaterThanEqual(g, uvec2(pc.outSize)))) return;
	UV = (vec2(g) + 0.5) / pc.outSize;
	fragment_();
	imageStore(shownImage, ivec2(g), COLOR);
}
"""
for name in ["BILINEAR", "SHARP", "CATMULL", "EDGE", "SGSR1", "EASU", "RCAS", "CAS"]:
    body = consts[name]
    body = body.replace("void fragment()", "void fragment_()")
    body = re.sub(r"\ball\b", "allw", body)
    body = body.replace("fwidth(place)", "(1.0 / (pc.outSize * pixel))")
    open(name.lower() + ".comp", "w").write(HEAD + body + TAIL)
    print(name.lower())
