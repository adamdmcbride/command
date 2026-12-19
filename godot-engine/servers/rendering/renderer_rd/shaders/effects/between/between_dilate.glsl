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
    vec2 MotionVectorScale()
    {
        return cbFI.fMotionVectorScale;
    }
    ivec2 RenderSize()
    {
        return cbFI.renderSize;
    }
    ivec2 DisplaySize()
    {
        return cbFI.displaySize;
    }
    layout (set = 0, binding = 1) uniform texture2D r_input_depth;
    float LoadInputDepth(ivec2 iPxPos)
    {
        return texelFetch(r_input_depth, iPxPos, 0).x;
    }
    layout (set = 0, binding = 0) uniform texture2D r_input_motion_vectors;
vec2 derive_motion_vector(vec2 uv, float depth, mat4 reprojection_matrix) {
    vec4 before = reprojection_matrix * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    return 0.5 + (before.xy / before.w) * 0.5 - uv;
}
layout(push_constant, std430) uniform Params {
    highp mat4 reprojection_matrix;
}
params;
    vec2 LoadInputMotionVector(ivec2 iPxDilatedMotionVectorPos)
    {
        vec2 fSrcMotionVector = texelFetch(r_input_motion_vectors, iPxDilatedMotionVectorPos, 0).xy;
        float own_depth = texelFetch(r_input_depth, iPxDilatedMotionVectorPos, 0).x;
        if (fSrcMotionVector.x <= -0.999 || own_depth <= 0.0) {
            fSrcMotionVector = derive_motion_vector((vec2(iPxDilatedMotionVectorPos) + 0.5) / vec2(RenderSize()), own_depth, params.reprojection_matrix);
        }
        vec2 fUvMotionVector = fSrcMotionVector * MotionVectorScale();
        return fUvMotionVector;
    }
 layout(set = 0, binding = 3, rg16f) uniform image2D rw_dilated_motion_vectors;
    void StoreDilatedMotionVectors(in ivec2 iPxPos, in vec2 val)
    {
        imageStore(rw_dilated_motion_vectors, iPxPos, vec4(val, 0.0, 0.0));
    }
 layout(set = 0, binding = 4, r32f) uniform image2D rw_dilated_depth;
    void StoreDilatedDepth(in ivec2 iPxPos, in float val)
    {
        imageStore(rw_dilated_depth, iPxPos, vec4(val, 0.0, 0.0, 0.0));
    }
 layout(set = 0, binding = 2, r32ui) uniform uimage2D rw_reconstructed_depth_previous_frame;
    void UpdateReconstructedDepthPreviousFrame(ivec2 iPxSample, float fDepth)
    {
        uint uDepth = ffxAsUInt32(fDepth);
        imageAtomicMax(rw_reconstructed_depth_previous_frame, iPxSample, uDepth);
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
void ReconstructPrevDepth(ivec2 iPxPos, float fDepth, vec2 fMotionVector, ivec2 iPxDepthSize)
{
    fMotionVector *= float(length(fMotionVector * DisplaySize()) > 0.1f);
    vec2 fUv = (iPxPos + float(0.5)) / iPxDepthSize;
    vec2 fReprojectedUv = fUv + fMotionVector;
    BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fReprojectedUv, RenderSize());
    for (int iSampleIndex = 0; iSampleIndex < 4; iSampleIndex++) {
        const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
        float fWeight = bilinearInfo.fWeights[iSampleIndex];
        if (fWeight > fReconstructedDepthBilinearWeightThreshold) {
            ivec2 iStorePos = bilinearInfo.iBasePos + iOffset;
            if (IsOnScreen(iStorePos, iPxDepthSize)) {
                UpdateReconstructedDepthPreviousFrame(iStorePos, fDepth);
            }
        }
    }
}
void FindNearestDepth(in ivec2 iPxPos, in ivec2 iPxSize, out float fNearestDepth, out ivec2 fNearestDepthCoord)
{
    const int iSampleCount = 9;
    const ivec2 iSampleOffsets[iSampleCount] = {
        ivec2(+0, +0),
        ivec2(+1, +0),
        ivec2(+0, +1),
        ivec2(+0, -1),
        ivec2(-1, +0),
        ivec2(-1, +1),
        ivec2(+1, +1),
        ivec2(-1, -1),
        ivec2(+1, -1),
    };
    float depth[9];
    int iSampleIndex = 0;
    for (iSampleIndex = 0; iSampleIndex < iSampleCount; ++iSampleIndex) {
        ivec2 iPos = iPxPos + iSampleOffsets[iSampleIndex];
        depth[iSampleIndex] = LoadInputDepth(iPos);
    }
    fNearestDepthCoord = iPxPos;
    fNearestDepth = depth[0];
    for (iSampleIndex = 1; iSampleIndex < iSampleCount; ++iSampleIndex) {
        ivec2 iPos = iPxPos + iSampleOffsets[iSampleIndex];
        if (IsOnScreen(iPos, iPxSize)) {
            float fNdDepth = depth[iSampleIndex];
            if (fNdDepth > fNearestDepth) {
                fNearestDepthCoord = iPos;
                fNearestDepth = fNdDepth;
            }
        }
    }
}
void ReconstructAndDilate(ivec2 iPxLrPos)
{
    float fDilatedDepth;
    ivec2 iNearestDepthCoord;
    FindNearestDepth(iPxLrPos, RenderSize(), fDilatedDepth, iNearestDepthCoord);
    ivec2 iSamplePos = iPxLrPos;
    ivec2 iMotionVectorPos = iNearestDepthCoord;
    vec2 fDilatedMotionVector = LoadInputMotionVector(iMotionVectorPos);
    StoreDilatedDepth(iPxLrPos, fDilatedDepth);
    StoreDilatedMotionVectors(iPxLrPos, fDilatedMotionVector);
    ReconstructPrevDepth(iPxLrPos, fDilatedDepth, fDilatedMotionVector, RenderSize());
}
layout (local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
void main()
{
    ReconstructAndDilate(ivec2(gl_GlobalInvocationID.xy));
}
