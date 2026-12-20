// NIS constants as push constants: the same members, in the same order, as NIS_Main.glsl's
// const_buffer (NVIDIA Image Scaling SDK v1.0.3, MIT; see nis/LICENSE.txt). upchain has no
// uniform buffers; 28 words = 112 bytes, inside the 128 bytes every Vulkan device has.
// The values come from NVScalerUpdateConfig (nis/NIS_Config.h) via nis_params.
layout(push_constant, std430) uniform const_buffer
{
    float kDetectRatio;
    float kDetectThres;
    float kMinContrastRatio;
    float kRatioNorm;

    float kContrastBoost;
    float kEps;
    float kSharpStartY;
    float kSharpScaleY;

    float kSharpStrengthMin;
    float kSharpStrengthScale;
    float kSharpLimitMin;
    float kSharpLimitScale;

    float kScaleX;
    float kScaleY;

    float kDstNormX;
    float kDstNormY;
    float kSrcNormX;
    float kSrcNormY;

    uint kInputViewportOriginX;
    uint kInputViewportOriginY;
    uint kInputViewportWidth;
    uint kInputViewportHeight;

    uint kOutputViewportOriginX;
    uint kOutputViewportOriginY;
    uint kOutputViewportWidth;
    uint kOutputViewportHeight;

    float reserved0;
    float reserved1;
};
