#[compute]

#version 450

#extension GL_EXT_samplerless_texture_functions : require

#VERSION_DEFINES

/* AMD FidelityFX frame interpolation 1.1.4, MIT (thirdparty/amd-frame-between/LICENSE.txt), its includes put in one file. */


uint ffxAsUInt32(float x)
{
    return floatBitsToUint(x);
}
uvec2 ffxAsUInt32(vec2 x)
{
    return floatBitsToUint(x);
}
uvec3 ffxAsUInt32(vec3 x)
{
    return floatBitsToUint(x);
}
uvec4 ffxAsUInt32(vec4 x)
{
    return floatBitsToUint(x);
}
float ffxFract(float x)
{
    return fract(x);
}
vec2 ffxFract(vec2 x)
{
    return fract(x);
}
vec3 ffxFract(vec3 x)
{
    return fract(x);
}
vec4 ffxFract(vec4 x)
{
    return fract(x);
}
           const float FFX_FP16_MAX = 65504.0f;
 layout (set = 0, binding = 5, std140) uniform cbFI_t
    {
        ivec2 renderSize;
        ivec2 displaySize;
        vec2 displaySizeRcp;
        float cameraNear;
        float cameraFar;
        ivec2 upscalerTargetSize;
        int Mode;
        int reset;
        vec4 fDeviceToViewDepth;
        float deltaTime;
        int HUDLessAttachedFactor;
        ivec2 distortionFieldSize;
        vec2 opticalFlowScale;
        int opticalFlowBlockSize;
        uint dispatchFlags;
        ivec2 maxRenderSize;
        int opticalFlowHalfResMode;
        int NumInstances;
        ivec2 interpolationRectBase;
        ivec2 interpolationRectSize;
        vec3 debugBarColor;
        uint backBufferTransferFunction;
        vec2 minMaxLuminance;
        float fTanHalfFOV;
        int _pad1;
        vec2 fJitter;
        vec2 fMotionVectorScale;
    } cbFI;
    ivec2 RenderSize()
    {
        return cbFI.renderSize;
    }
layout (set = 0, binding = 20) uniform sampler s_LinearClamp;
    layout (set = 0, binding = 0) uniform texture2D r_dilated_motion_vectors;
    vec2 LoadDilatedMotionVector(in ivec2 iPxPos)
    {
        return texelFetch(r_dilated_motion_vectors, iPxPos, 0).xy;
    }
    layout (set = 0, binding = 1) uniform texture2D r_dilated_depth;
    float LoadDilatedDepth(in ivec2 iPxPos)
    {
        return texelFetch(r_dilated_depth, iPxPos, 0).x;
    }
    layout(set = 0, binding = 3) uniform texture2D r_input_distortion_field;
    vec2 SampleDistortionField(in vec2 fUv)
    {
        return textureLod(sampler2D(r_input_distortion_field, s_LinearClamp), fUv, 0.0).xy;
    }
 layout(set = 0, binding = 4, r32ui) uniform uimage2D rw_reconstructed_depth_interpolated_frame;
    void UpdateReconstructedDepthInterpolatedFrame(ivec2 iPxSample, float fDepth)
    {
        uint uDepth = ffxAsUInt32(fDepth);
        imageAtomicMax(rw_reconstructed_depth_interpolated_frame, iPxSample, uDepth);
    }
 const float FFX_FRAMEINTERPOLATION_EPSILON = 1e-03f;
           const float fReconstructedDepthBilinearWeightThreshold = FFX_FRAMEINTERPOLATION_EPSILON;
struct BilinearSamplingData
{
    ivec2 iOffsets[4];
    float fWeights[4];
    ivec2 iBasePos;
};
BilinearSamplingData GetBilinearSamplingData(vec2 fUv, ivec2 iSize)
{
    BilinearSamplingData data;
    vec2 fPxSample = (fUv * iSize) - vec2(0.5f, 0.5f);
    data.iBasePos = ivec2(floor(fPxSample));
    vec2 fPxFrac = ffxFract(fPxSample);
    data.iOffsets[0] = ivec2(0, 0);
    data.iOffsets[1] = ivec2(1, 0);
    data.iOffsets[2] = ivec2(0, 1);
    data.iOffsets[3] = ivec2(1, 1);
    data.fWeights[0] = (1 - fPxFrac.x) * (1 - fPxFrac.y);
    data.fWeights[1] = (fPxFrac.x) * (1 - fPxFrac.y);
    data.fWeights[2] = (1 - fPxFrac.x) * (fPxFrac.y);
    data.fWeights[3] = (fPxFrac.x) * (fPxFrac.y);
    return data;
}
bool IsOnScreen(ivec2 pos, ivec2 size)
{
    return all(lessThan(uvec2(pos), uvec2(size)));
}
           const uint MOTION_VECTOR_FIELD_ENTRY_BIT_COUNT = 32;
           const uint MOTION_VECTOR_FIELD_VECTOR_COEFFICIENT_BIT_COUNT = 16;
           const uint MOTION_VECTOR_FIELD_PRIORITY_LOW_BIT_COUNT = 5;
           const uint MOTION_VECTOR_FIELD_PRIORITY_HIGH_BIT_COUNT = 10;
           const uint PRIORITY_LOW_OFFSET = MOTION_VECTOR_FIELD_VECTOR_COEFFICIENT_BIT_COUNT;
           const uint PRIORITY_HIGH_OFFSET = PRIORITY_LOW_OFFSET + MOTION_VECTOR_FIELD_PRIORITY_LOW_BIT_COUNT;
struct VectorFieldEntry
{
    vec2 fMotionVector;
    float uHighPriorityFactor;
    float uLowPriorityFactor;
    bool bValid;
    bool bPrimary;
    bool bSecondary;
    bool bInPainted;
    float fVelocity;
    bool bNegOutside;
    bool bPosOutside;
};
void ReconstructPrevDepth(ivec2 iPxPos, uint depthTarget, float fDepth, vec2 fMotionVector, ivec2 iPxDepthSize)
{
    const vec2 fUv = (iPxPos + float(0.5)) / iPxDepthSize;
    BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fUv + fMotionVector, RenderSize());
    for (int iSampleIndex = 0; iSampleIndex < 4; iSampleIndex++)
    {
        const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
        const ivec2 iSamplePos = bilinearInfo.iBasePos + iOffset;
        const float fSampleWeight = bilinearInfo.fWeights[iSampleIndex];
        if (fSampleWeight > fReconstructedDepthBilinearWeightThreshold)
        {
            if (IsOnScreen(iSamplePos, RenderSize()))
            {
                if (depthTarget != 0) {
                    UpdateReconstructedDepthInterpolatedFrame(iSamplePos, fDepth);
                }
            }
        }
    }
}
void reconstructPreviousDepth(ivec2 iPxPos)
{
    const vec2 fUv = (iPxPos + float(0.5f)) / RenderSize();
    const vec2 fDistortionFieldUv = SampleDistortionField(fUv);
    ivec2 iDistortionPixelOffset = ivec2(fDistortionFieldUv.xy * RenderSize());
    vec2 fMotionVector = LoadDilatedMotionVector(iPxPos + iDistortionPixelOffset);
    float fDilatedDepth = LoadDilatedDepth(iPxPos + iDistortionPixelOffset);
    ReconstructPrevDepth(iPxPos, 1, fDilatedDepth, fMotionVector * 0.5f, RenderSize());
}
layout (local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
void main()
{
    reconstructPreviousDepth(ivec2(gl_GlobalInvocationID.xy));
}
