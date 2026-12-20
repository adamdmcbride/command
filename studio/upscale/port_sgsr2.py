#!/usr/bin/env python3
"""Make Studio's SGSR 2 shaders from Qualcomm's (snapdragon-gsr, BSD-3-Clause).

    port_sgsr2.py UPSTREAM_INCLUDE_DIR OUT_DIR

UPSTREAM_INCLUDE_DIR is sgsr/v2/include of https://github.com/SnapdragonStudios/snapdragon-gsr
(commit d926f074bcb9d714e179f1ce0fcb9ee2eeb5074e). The bodies stay Qualcomm's; what changes:
- GLSL 450 for Vulkan; the parameters come in one push-constant block instead of a uniform buffer,
  and the bindings are numbered samplers first, then storage images (upchain's and
  compute_pass_v1.gd's order).
- Motion comes from Command's chain already whole (upscale_chain_v1.gd PREPARE: the camera's own
  motion is put in from the depth there), in UV units, previous minus current. SGSR's motion is
  NDC current minus previous, so motion = -2 * v; the depth reconstruction branch goes.
- Godot's depth is reversed (1 near, 0 far); SGSR's is not, so every depth read is 1 - d.
- FUSED (upscale passes): the display picture is written already tonemapped (post.glsl) instead of
  as HDR for a later tonemap pass to read and write again at the output size.
"""
import pathlib
import re
import sys

src = pathlib.Path(sys.argv[1])
out = pathlib.Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)

NOTICE = """//============================================================================================================
//
//
//                  Copyright (c) 2024, Qualcomm Innovation Center, Inc. All rights reserved.
//                              SPDX-License-Identifier: BSD-3-Clause
//
//============================================================================================================
// Ported for Command Engine Studio by studio/upscale/port_sgsr2.py from snapdragon-gsr
// d926f074bcb9d714e179f1ce0fcb9ee2eeb5074e ({name}). See THIRD_PARTY.md.
"""

PUSH_CS = """layout(push_constant, std430) uniform Params {
    uvec2 renderSize;
    uvec2 displaySize;
    vec2  renderSizeRcp;
    vec2  displaySizeRcp;
    vec2  jitterOffset;
    float preExposure;
    float cameraFovAngleHor;
    float cameraNear;
    float MinLerpContribution;
    uint  sameCameraFrmNum;
    uint  reset;
    float exposure;       // post (FUSED only)
    float glow_strength;  // post (FUSED only)
    vec2  pad;            // (80 bytes: a multiple of 16, as Godot's RenderingDevice wants)
} params;
#define ViewportSizeInverse renderSizeRcp
#define InViewportSizeInverse renderSizeRcp
#define bSameCamera sameCameraFrmNum
"""

PUSH_FS = """layout(push_constant, std430) uniform Params {
    vec2  renderSize;
    vec2  outputSize;
    vec2  renderSizeRcp;
    vec2  outputSizeRcp;
    vec2  jitterOffset;
    vec2  scaleRatio;
    float cameraFovAngleHor;
    float minLerpContribution;
    float reset;
    uint  bSameCamera;
} params;
"""

# (Command's motion, whole, previous minus current in UV) -> SGSR's NDC current minus previous
MOTION = "vec2 motion = -2.0 * texelFetch(InputVelocity, ivec2({pos}), 0).xy;\n"


def body(text: str) -> str:
    """Everything from the first function after the declarations (helpers kept)."""
    lines = text.split("\n")
    keep = []
    started = False
    for line in lines:
        if not started and re.match(r"^(float|vec2|vec3|vec4|uint|void)\s+\w+\s*\(", line):
            started = True
        if started:
            keep.append(line)
    text = "\n".join(keep)
    # (the declarations between the helpers and main are given anew above)
    text = re.sub(r"layout\([^\n]*uniform readonly Params\s*\{.*?\} params;\n", "", text, flags=re.S)
    text = re.sub(r"layout\(std140[^\n]*Params\s*\{.*?\} params;\n", "", text, flags=re.S)
    text = "\n".join(l for l in text.split("\n") if not l.startswith("layout(") and not l.startswith("precision "))
    return text


def drop_motion(text: str, pos: str) -> str:
    start = text.index("    vec4 EncodedVelocity")
    end_else = text.index("        motion = Position.xy - PreScreen;", start)
    end = text.index("}", end_else) + 1
    return text[:start] + "    " + MOTION.format(pos=pos) + text[end:]


def reversed_depth(text: str) -> str:
    text = re.sub(r"textureGather\(InputDepth,\s*([^;]*?), 0\)", r"(1.0 - textureGather(InputDepth, \1, 0))", text)
    text = text.replace("texelFetch(InputDepth, InputPosBtmRight, 0).x", "(1.0 - texelFetch(InputDepth, InputPosBtmRight, 0).x)")
    return text


def write(name: str, text: str) -> None:
    (out / name).write_text(text)
    print(name)


def read(rel: str) -> str:
    return (src / rel).read_text()


FUSED_STORE = """#ifdef FUSED
    imageStore(DisplayOutput, ivec2(gl_GlobalInvocationID.xy), vec4(post(Upsampledcw.xyz,
            textureLod(Glow, Hruv, 0.0).rgb, params.exposure, params.glow_strength, vec2(gl_GlobalInvocationID.xy) + 0.5), 1.0));
#else
    imageStore(SceneColorOutput, ivec2(gl_GlobalInvocationID.xy), Upsampledcw);
#endif"""

UPSCALE_BINDINGS = """layout(binding = 0) uniform highp sampler2D PrevHistoryOutput;
layout(binding = 1) uniform highp sampler2D MotionDepthClipAlphaBuffer;
layout(binding = 2) uniform highp usampler2D YCoCgColor;
#ifdef FUSED
layout(binding = 3) uniform highp sampler2D Glow;
layout(binding = 4, rgba16f) uniform writeonly mediump image2D HistoryOutput;
layout(binding = 5, rgba8) uniform writeonly mediump image2D DisplayOutput;
#include "post.glsl"
#else
layout(binding = 3, rgba16f) uniform writeonly mediump image2D HistoryOutput;
layout(binding = 4, rgba16f) uniform writeonly mediump image2D SceneColorOutput;
#endif
"""

HEAD = "#version 450\n#extension GL_GOOGLE_include_directive : require\n"

# ---- two passes, compute ----
t = read("glsl_2_pass_cs/sgsr2_convert.comp")
b = reversed_depth(drop_motion(body(t), "gl_GlobalInvocationID.xy"))
write("sgsr2_2cs_convert.comp", HEAD + NOTICE.format(name="glsl_2_pass_cs/sgsr2_convert.comp") + """
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(binding = 0) uniform highp sampler2D InputColor;
layout(binding = 1) uniform highp sampler2D InputDepth;
layout(binding = 2) uniform highp sampler2D InputVelocity;
layout(binding = 3, rgba16f) uniform writeonly mediump image2D MotionDepthClipAlphaBuffer;
layout(binding = 4, r32ui) uniform writeonly highp uimage2D YCoCgColor;
""" + PUSH_CS + "\n" + b[b.index("void main()"):])

t = read("glsl_2_pass_cs/sgsr2_upscale.comp")
b = body(t)
assert b.count("imageStore(SceneColorOutput, ivec2(gl_GlobalInvocationID.xy), Upsampledcw);") == 1
b = b.replace("imageStore(SceneColorOutput, ivec2(gl_GlobalInvocationID.xy), Upsampledcw);", FUSED_STORE)
write("sgsr2_2cs_upscale.comp", HEAD + NOTICE.format(name="glsl_2_pass_cs/sgsr2_upscale.comp") + """
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
""" + UPSCALE_BINDINGS + PUSH_CS + "\n" + b)

# ---- three passes, compute ----
t = read("glsl_3_pass_cs/sgsr2_convert.comp")
b = reversed_depth(drop_motion(body(t), "gl_GlobalInvocationID.xy"))
write("sgsr2_3cs_convert.comp", HEAD + NOTICE.format(name="glsl_3_pass_cs/sgsr2_convert.comp") + """
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(binding = 0) uniform highp sampler2D InputOpaqueColor;
layout(binding = 1) uniform highp sampler2D InputColor;
layout(binding = 2) uniform highp sampler2D InputDepth;
layout(binding = 3) uniform highp sampler2D InputVelocity;
layout(binding = 4, r32ui) uniform writeonly highp uimage2D YCoCgColor;
layout(binding = 5, rgba16f) uniform writeonly mediump image2D MotionDepthAlphaBuffer;
""" + PUSH_CS + "\n" + b[b.index("void main()"):])

t = read("glsl_3_pass_cs/sgsr2_activate.comp")
b = body(t)
write("sgsr2_3cs_activate.comp", HEAD + NOTICE.format(name="glsl_3_pass_cs/sgsr2_activate.comp") + """
#define EPSILON 1.19e-07f
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(binding = 0) uniform highp usampler2D PrevLumaHistory;
layout(binding = 1) uniform mediump sampler2D MotionDepthAlphaBuffer;
layout(binding = 2) uniform highp usampler2D YCoCgColor;
layout(binding = 3, rgba16f) uniform writeonly mediump image2D MotionDepthClipAlphaBuffer;
layout(binding = 4, r32ui) uniform writeonly highp uimage2D LumaHistory;
""" + PUSH_CS + "\n" + b)

t = read("glsl_3_pass_cs/sgsr2_upscale.comp")
b = body(t)
assert b.count("imageStore(SceneColorOutput, ivec2(gl_GlobalInvocationID.xy), Upsampledcw);") == 1
b = b.replace("imageStore(SceneColorOutput, ivec2(gl_GlobalInvocationID.xy), Upsampledcw);", FUSED_STORE)
write("sgsr2_3cs_upscale.comp", HEAD + NOTICE.format(name="glsl_3_pass_cs/sgsr2_upscale.comp") + """
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
""" + UPSCALE_BINDINGS + PUSH_CS + "\n" + b)

# ---- two passes, fragment ----
t = read("glsl_2_pass_fs/sgsr2_convert.fs")
b = reversed_depth(drop_motion(body(t), "InputPos"))
write("sgsr2_2fs_convert.frag", HEAD + NOTICE.format(name="glsl_2_pass_fs/sgsr2_convert.fs") + """
precision highp float;
precision highp int;
layout(location = 0) out vec4 MotionDepthClipAlphaBuffer;
layout(location = 0) in highp vec2 texCoord;
layout(binding = 0) uniform mediump sampler2D InputDepth;
layout(binding = 1) uniform mediump sampler2D InputVelocity;
""" + PUSH_FS + "\n" + b[b.index("void main()"):])

t = read("glsl_2_pass_fs/sgsr2_upscale.fs")
b = body(t)
write("sgsr2_2fs_upscale.frag", HEAD + NOTICE.format(name="glsl_2_pass_fs/sgsr2_upscale.fs") + """
precision mediump float;
precision highp int;
layout(location = 0) out mediump vec4 Output;
layout(location = 0) in highp vec2 texCoord;
layout(binding = 0) uniform mediump sampler2D PrevOutput;
layout(binding = 1) uniform mediump sampler2D MotionDepthClipAlphaBuffer;
layout(binding = 2) uniform mediump sampler2D InputColor;
""" + PUSH_FS + "\n" + b)


# ---- the Godot chain's copy (godot/foundation/sgsr2_shaders_v1.gd) ----
def gd(name):
    text = (out / name).read_text().replace("#extension GL_GOOGLE_include_directive : require\n", "")
    assert '"""' not in text
    return text

if len(sys.argv) > 3:
    pathlib.Path(sys.argv[3]).write_text("""extends RefCounted
## SGSR 2 (Qualcomm, BSD-3-Clause) as Studio has it: made by studio/upscale/port_sgsr2.py from
## studio/upscale/sgsr2/, do not edit here. Two compute passes, then three (activate).

const CONVERT := \"\"\"""" + gd("sgsr2_2cs_convert.comp") + """\"\"\"
const UPSCALE := \"\"\"""" + gd("sgsr2_2cs_upscale.comp") + """\"\"\"
const CONVERT3 := \"\"\"""" + gd("sgsr2_3cs_convert.comp") + """\"\"\"
const ACTIVATE3 := \"\"\"""" + gd("sgsr2_3cs_activate.comp") + """\"\"\"
const UPSCALE3 := \"\"\"""" + gd("sgsr2_3cs_upscale.comp") + """\"\"\"
""")
    print(sys.argv[3])
