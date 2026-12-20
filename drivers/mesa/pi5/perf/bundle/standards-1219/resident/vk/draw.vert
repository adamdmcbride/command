// SPDX-License-Identifier: MIT
#version 460
layout(push_constant) uniform Args { int enable; int x; } args;
layout(set=0, binding=0) uniform itexture2D images[3];
layout(set=0, binding=1, std430) writeonly buffer Result { int value; } result;
layout(set=0, binding=2) uniform sampler filters[3];

void main() {
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
    gl_PointSize = 1.0;
    if (args.enable == 0) return;
    result.value = textureLod(isampler2D(images[IMAGE_SLOT], filters[FILTER_SLOT]),
                              vec2(float(args.x), 0.5), 0.0).x;
}
