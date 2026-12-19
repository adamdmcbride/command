#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(set = 0, binding = 0) uniform sampler2D world;
layout(location = 0) out vec4 color;
void main() { color = vec4(texture(world, gl_FragCoord.xy / pc.size).rgb, 1.0); } // bilinear, as Godot's default 3D scaler
