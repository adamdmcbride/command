#version 450
#extension GL_GOOGLE_include_directive : require
//============================================================================================================
//
//
//                  Copyright (c) 2024, Qualcomm Innovation Center, Inc. All rights reserved.
//                              SPDX-License-Identifier: BSD-3-Clause
//
//============================================================================================================
// Ported for Command Engine Studio by studio/upscale/port_sgsr2.py from snapdragon-gsr
// d926f074bcb9d714e179f1ce0fcb9ee2eeb5074e (glsl_2_pass_fs/sgsr2_convert.fs). See THIRD_PARTY.md.

precision highp float;
precision highp int;
layout(location = 0) out vec4 MotionDepthClipAlphaBuffer;
layout(location = 0) in highp vec2 texCoord;
layout(binding = 0) uniform mediump sampler2D InputDepth;
layout(binding = 1) uniform mediump sampler2D InputVelocity;
layout(push_constant, std430) uniform Params {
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

void main()
{
    uvec2 InputPos = uvec2(texCoord * params.renderSize);
    vec2 gatherCoord = texCoord - vec2(0.5) * params.renderSizeRcp;


    // texture gather to find nearest depth
    //      a  b  c  d
    //      e  f  g  h
    //      i  j  k  l
    //      m  n  o  p
    //btmLeft mnji
    //btmRight oplk
    //topLeft  efba
    //topRight ghdc

    vec4 btmLeft = (1.0 - textureGather(InputDepth, gatherCoord, 0));
    vec2 v10 = vec2(params.renderSizeRcp.x * 2.0f, 0.0);
    vec4 btmRight = (1.0 - textureGather(InputDepth, (gatherCoord+v10), 0));
    vec2 v12 = vec2(0.0, params.renderSizeRcp.y * 2.0f);
	vec4 topLeft = (1.0 - textureGather(InputDepth, (gatherCoord+v12), 0));
	vec2 v14 = vec2(params.renderSizeRcp.x * 2.0f, params.renderSizeRcp.y * 2.0f);
	vec4 topRight = (1.0 - textureGather(InputDepth, (gatherCoord+v14), 0));
	float maxC = min(min(min(btmLeft.z,btmRight.w),topLeft.y),topRight.x);
	float btmLeft4 = min(min(min(btmLeft.y,btmLeft.x),btmLeft.z),btmLeft.w);
	float btmLeftMax9 = min(topLeft.x,min(min(maxC,btmLeft4),btmRight.x));

    float depthclip = 0.0;
    if (maxC < 1.0 - 1.0e-05f)
    {
        float btmRight4 = min(min(min(btmRight.y,btmRight.x),btmRight.z),btmRight.w);
        float topLeft4 = min(min(min(topLeft.y,topLeft.x),topLeft.z),topLeft.w);
        float topRight4 = min(min(min(topRight.y,topRight.x),topRight.z),topRight.w);

        float Wdepth = 0.0;
        float Ksep = 1.37e-05f;
        float Kfov = params.cameraFovAngleHor;
        float diagonal_length = length(params.renderSize);
        float Ksep_Kfov_diagonal = Ksep * Kfov * diagonal_length;

		float Depthsep = Ksep_Kfov_diagonal * (1.0 - maxC);
		float EPSILON = 1.19e-07f;
		Wdepth += clamp((Depthsep / (abs(maxC - btmLeft4) + EPSILON)), 0.0, 1.0);
		Wdepth += clamp((Depthsep / (abs(maxC - btmRight4) + EPSILON)), 0.0, 1.0);
		Wdepth += clamp((Depthsep / (abs(maxC - topLeft4) + EPSILON)), 0.0, 1.0);
		Wdepth += clamp((Depthsep / (abs(maxC - topRight4) + EPSILON)), 0.0, 1.0);
        depthclip = clamp(1.0f - Wdepth * 0.25, 0.0, 1.0);
    }

    //refer to ue/fsr2 PostProcessFFX_FSR2ConvertVelocity.usf, and using nearest depth for dilated motion

    vec2 motion = -2.0 * texelFetch(InputVelocity, ivec2(InputPos), 0).xy;

    MotionDepthClipAlphaBuffer = vec4(motion, depthclip, 0.0);

}