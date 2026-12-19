#[compute]

#version 450

#extension GL_EXT_samplerless_texture_functions : require

#VERSION_DEFINES

/* AMD FidelityFX frame interpolation 1.1.4, MIT (thirdparty/amd-frame-between/LICENSE.txt), its includes put in one file. */

float ffxAsFloat(uint x)
{
    return uintBitsToFloat(x);
}
vec2 ffxAsFloat(uvec2 x)
{
    return uintBitsToFloat(x);
}
vec3 ffxAsFloat(uvec3 x)
{
    return uintBitsToFloat(x);
}
vec4 ffxAsFloat(uvec4 x)
{
    return uintBitsToFloat(x);
}
vec2 ffxBroadcast2(float value)
{
    return vec2(value, value);
}
vec3 ffxBroadcast3(float value)
{
    return vec3(value, value, value);
}
vec4 ffxBroadcast4(float value)
{
    return vec4(value, value, value, value);
}
ivec2 ffxBroadcast2(int value)
{
    return ivec2(value, value);
}
ivec3 ffxBroadcast3(int value)
{
    return ivec3(value, value, value);
}
ivec4 ffxBroadcast4(int value)
{
    return ivec4(value, value, value, value);
}
uvec2 ffxBroadcast2(uint value)
{
    return uvec2(value, value);
}
uvec3 ffxBroadcast3(uint value)
{
    return uvec3(value, value, value);
}
uvec4 ffxBroadcast4(uint value)
{
    return uvec4(value, value, value, value);
}
float ffxLerp(float x, float y, float t)
{
    return mix(x, y, t);
}
vec2 ffxLerp(vec2 x, vec2 y, float t)
{
    return mix(x, y, t);
}
vec2 ffxLerp(vec2 x, vec2 y, vec2 t)
{
    return mix(x, y, t);
}
vec3 ffxLerp(vec3 x, vec3 y, float t)
{
    return mix(x, y, t);
}
vec3 ffxLerp(vec3 x, vec3 y, vec3 t)
{
    return mix(x, y, t);
}
vec4 ffxLerp(vec4 x, vec4 y, float t)
{
    return mix(x, y, t);
}
vec4 ffxLerp(vec4 x, vec4 y, vec4 t)
{
    return mix(x, y, t);
}
float ffxSaturate(float x)
{
    return clamp(x, float(0.0), float(1.0));
}
vec2 ffxSaturate(vec2 x)
{
    return clamp(x, ffxBroadcast2(0.0), ffxBroadcast2(1.0));
}
vec3 ffxSaturate(vec3 x)
{
    return clamp(x, ffxBroadcast3(0.0), ffxBroadcast3(1.0));
}
vec4 ffxSaturate(vec4 x)
{
    return clamp(x, ffxBroadcast4(0.0), ffxBroadcast4(1.0));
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
vec2 ffxUnpackF32(uint u){
    return unpackHalf2x16(u);
}
           const float FFX_FP16_MAX = 65504.0f;
float ffxMin(float x, float y)
{
    return min(x, y);
}
vec2 ffxMin(vec2 x, vec2 y)
{
    return min(x, y);
}
vec3 ffxMin(vec3 x, vec3 y)
{
    return min(x, y);
}
vec4 ffxMin(vec4 x, vec4 y)
{
    return min(x, y);
}
int ffxMin(int x, int y)
{
    return min(x, y);
}
ivec2 ffxMin(ivec2 x, ivec2 y)
{
    return min(x, y);
}
ivec3 ffxMin(ivec3 x, ivec3 y)
{
    return min(x, y);
}
ivec4 ffxMin(ivec4 x, ivec4 y)
{
    return min(x, y);
}
uint ffxMin(uint x, uint y)
{
    return min(x, y);
}
uvec2 ffxMin(uvec2 x, uvec2 y)
{
    return min(x, y);
}
uvec3 ffxMin(uvec3 x, uvec3 y)
{
    return min(x, y);
}
uvec4 ffxMin(uvec4 x, uvec4 y)
{
    return min(x, y);
}
 layout (set = 0, binding = 8, std140) uniform cbFI_t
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
    vec4 DeviceToViewSpaceTransformFactors()
    {
        return cbFI.fDeviceToViewDepth;
    }
layout (set = 0, binding = 20) uniform sampler s_LinearClamp;
    layout (set = 0, binding = 3) uniform texture2D r_dilated_depth;
    float LoadDilatedDepth(in ivec2 iPxPos)
    {
        return texelFetch(r_dilated_depth, iPxPos, 0).x;
    }
    layout (set = 0, binding = 2) uniform utexture2D r_reconstructed_depth_previous_frame;
    float LoadReconstructedDepthPreviousFrame(in ivec2 iPxInput)
    {
        return ffxAsFloat(texelFetch(r_reconstructed_depth_previous_frame, iPxInput, 0).x);
    }
    layout (set = 0, binding = 4) uniform utexture2D r_reconstructed_depth_interpolated_frame;
    float LoadEstimatedInterpolationFrameDepth(in ivec2 iPxInput)
    {
        return ffxAsFloat(texelFetch(r_reconstructed_depth_interpolated_frame, iPxInput, 0).x);
    }
    layout (set = 0, binding = 0) uniform utexture2D r_game_motion_vector_field_x;
    layout (set = 0, binding = 1) uniform utexture2D r_game_motion_vector_field_y;
    uvec2 LoadGameFieldMv(in ivec2 iPxSample)
    {
        uint packedX = texelFetch(r_game_motion_vector_field_x, iPxSample, 0).x;
        uint packedY = texelFetch(r_game_motion_vector_field_y, iPxSample, 0).x;
        return uvec2(packedX, packedY);
    }
    layout (set = 0, binding = 5) uniform texture2D r_inpainting_pyramid;
    vec4 LoadInpaintingPyramid(in int mipLevel, in uvec2 iPxInput)
    {
        return texelFetch(r_inpainting_pyramid, ivec2(iPxInput), mipLevel);
    }
    layout(set = 0, binding = 6) uniform texture2D r_input_distortion_field;
    vec2 SampleDistortionField(in vec2 fUv)
    {
        return textureLod(sampler2D(r_input_distortion_field, s_LinearClamp), fUv, 0.0).xy;
    }
 layout(set = 0, binding = 7, rg8) uniform image2D rw_disocclusion_mask;
    void StoreDisocclusionMask(in ivec2 iPxPos, in vec2 val)
    {
        imageStore(rw_disocclusion_mask, iPxPos, vec4(val, 0.0, 0.0));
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
float ConvertFromDeviceDepthToViewSpace(float fDeviceDepth)
{
    const vec4 deviceToViewDepth = DeviceToViewSpaceTransformFactors();
    return deviceToViewDepth[1] / (fDeviceDepth - deviceToViewDepth[0]);
}
vec2 ComputeNdc(vec2 fPxPos, ivec2 iSize)
{
    return fPxPos / vec2(iSize) * vec2(2.0f, -2.0f) + vec2(-1.0f, 1.0f);
}
vec3 GetViewSpacePosition(ivec2 iViewportPos, ivec2 iViewportSize, float fDeviceDepth)
{
    const vec4 fDeviceToViewDepth = DeviceToViewSpaceTransformFactors();
    const float Z = ConvertFromDeviceDepthToViewSpace(fDeviceDepth);
    const vec2 fNdcPos = ComputeNdc(iViewportPos, iViewportSize);
    const float X = fDeviceToViewDepth[2] * fNdcPos.x * Z;
    const float Y = fDeviceToViewDepth[3] * fNdcPos.y * Z;
    return vec3(X, Y, Z);
}
bool IsOnScreen(ivec2 pos, ivec2 size)
{
    return all(lessThan(uvec2(pos), uvec2(size)));
}
bool IsUvInside(vec2 fUv)
{
    return (fUv.x > 0.0f && fUv.x < 1.0f) && (fUv.y > 0.0f && fUv.y < 1.0f);
}
           const uint MOTION_VECTOR_FIELD_ENTRY_BIT_COUNT = 32;
           const uint MOTION_VECTOR_FIELD_VECTOR_COEFFICIENT_BIT_COUNT = 16;
           const uint MOTION_VECTOR_FIELD_PRIORITY_LOW_BIT_COUNT = 5;
           const uint MOTION_VECTOR_FIELD_PRIORITY_HIGH_BIT_COUNT = 10;
           const uint MOTION_VECTOR_FIELD_PRIMARY_VECTOR_INDICATION_BIT = (1U << (MOTION_VECTOR_FIELD_ENTRY_BIT_COUNT - 1));
           const uint PRIORITY_LOW_MAX = (1U << MOTION_VECTOR_FIELD_PRIORITY_LOW_BIT_COUNT) - 1;
           const uint PRIORITY_HIGH_MAX = (1U << MOTION_VECTOR_FIELD_PRIORITY_HIGH_BIT_COUNT) - 1;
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
bool PackedVectorFieldEntryIsPrimary(uint packedEntry)
{
    return ((packedEntry & MOTION_VECTOR_FIELD_PRIMARY_VECTOR_INDICATION_BIT) != 0);
}
void UnpackVectorFieldEntries(uvec2 packed, out VectorFieldEntry vfElement)
{
    vfElement.uHighPriorityFactor = float((packed.x >> PRIORITY_HIGH_OFFSET) & PRIORITY_HIGH_MAX) / PRIORITY_HIGH_MAX;
    vfElement.uLowPriorityFactor = float((packed.x >> PRIORITY_LOW_OFFSET) & PRIORITY_LOW_MAX) / PRIORITY_LOW_MAX;
    vfElement.bPrimary = PackedVectorFieldEntryIsPrimary(packed.x);
    vfElement.bValid = (vfElement.uHighPriorityFactor > 0.0f);
    vfElement.bSecondary = vfElement.bValid && !vfElement.bPrimary;
    if (vfElement.bSecondary)
    {
        vfElement.uHighPriorityFactor = 1.0f - vfElement.uHighPriorityFactor;
    }
    vfElement.fMotionVector.x = ffxUnpackF32(packed.x).x;
    vfElement.fMotionVector.y = ffxUnpackF32(packed.y).x;
    vfElement.bInPainted = false;
}
vec4 ComputeMvInpaintingLevel(vec2 fUv, const int iMipLevel, const ivec2 iTexSize)
{
    BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fUv, iTexSize);
    float fSum = 0.0f;
    vec4 fColor = vec4(0.0, 0.0, 0.0, 0.0);
    fColor.z = 0;
    for (int iSampleIndex = 0; iSampleIndex < 4; iSampleIndex++)
    {
        const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
        const ivec2 iSamplePos = bilinearInfo.iBasePos + iOffset;
        if (IsOnScreen(iSamplePos, iTexSize))
        {
            vec4 fSample = LoadInpaintingPyramid(iMipLevel, iSamplePos);
            const float fPriorityFactor = fSample.z;
            const float fValidMvFactor = float(fSample.z > 0);
            const float fSampleWeight = bilinearInfo.fWeights[iSampleIndex] * fValidMvFactor * fPriorityFactor;
            fSum += fSampleWeight;
            fColor += fSample * fSampleWeight;
        }
    }
    fColor /= (fSum > 0.0f) ? fSum : 1.0f;
    return fColor;
}
// Where nothing landed, something moved away, and what was behind it shows: its motion is that of the farthest thing around.
ivec2 FarthestAround(ivec2 iPos)
{
    ivec2 iBest = iPos;
    float fLeast = 2.0;
    const ivec2 iWays[8] = { ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1), ivec2(1, 1), ivec2(-1, -1), ivec2(1, -1), ivec2(-1, 1) };
    for (int iWay = 0; iWay < 8; iWay++)
    {
        for (int iStep = 1; iStep <= 48; iStep++)
        {
            const ivec2 iAt = iPos + iWays[iWay] * iStep;
            if (any(lessThan(iAt, ivec2(0))) || any(greaterThanEqual(iAt, RenderSize()))) { break; }
            VectorFieldEntry one;
            UnpackVectorFieldEntries(LoadGameFieldMv(iAt), one);
            if (one.bValid && one.bPrimary)
            {
                if (one.uHighPriorityFactor < fLeast) { fLeast = one.uHighPriorityFactor; iBest = iAt; }
                break;
            }
        }
    }
    return iBest;
}
void LoadInpaintedGameFieldMv(vec2 fUv, out VectorFieldEntry vfElement)
{
    ivec2 iPxSample = ivec2(fUv * RenderSize());
    uvec2 packedGameFieldMv = LoadGameFieldMv(iPxSample);
    UnpackVectorFieldEntries(packedGameFieldMv, vfElement);
    if (!vfElement.bValid)
    {
        UnpackVectorFieldEntries(LoadGameFieldMv(FarthestAround(iPxSample)), vfElement);
    }
    if (!vfElement.bValid)
    {
        ivec2 iTexSize = RenderSize();
        vec4 fInPaintedVector = vec4(0.0, 0.0, 0.0, 0.0);
        for (int iMipLevel = 0; iMipLevel < 11 && (fInPaintedVector.w == 0.0f); iMipLevel++)
        {
            iTexSize /= 2;
            fInPaintedVector = ComputeMvInpaintingLevel(fUv, iMipLevel, iTexSize);
        }
        vfElement.fMotionVector = fInPaintedVector.xy;
        vfElement.uHighPriorityFactor = fInPaintedVector.z;
        vfElement.uLowPriorityFactor = fInPaintedVector.w;
        vfElement.bInPainted = true;
    }
    vfElement.bNegOutside = !IsUvInside(fUv - vfElement.fMotionVector);
    vfElement.bPosOutside = !IsUvInside(fUv + vfElement.fMotionVector);
    vfElement.fVelocity = length(vfElement.fMotionVector);
}
float LoadEstimatedDepth(uint estimatedIndex, ivec2 iSamplePos)
{
    const vec2 fUv = vec2(iSamplePos + 0.5f) / RenderSize();
    const vec2 fDistortionFieldUv = SampleDistortionField(fUv);
    ivec2 iDistortionPixelOffset = ivec2(fDistortionFieldUv.xy * RenderSize());
    if (estimatedIndex == 0)
    {
        return LoadReconstructedDepthPreviousFrame(iSamplePos + iDistortionPixelOffset);
    }
    else if (estimatedIndex == 1)
    {
        return LoadDilatedDepth(iSamplePos + iDistortionPixelOffset);
    }
    return 0;
}
float ComputeDepthClip(uint estimatedIndex, vec2 fUvSample, float fCurrentDepthSample)
{
    float fCurrentDepthViewSpace = ConvertFromDeviceDepthToViewSpace(fCurrentDepthSample);
    BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fUvSample, RenderSize());
    float fDilatedSum = 0.0f;
    float fDepth = 0.0f;
    float fWeightSum = 0.0f;
    for (int iSampleIndex = 0; iSampleIndex < 4; iSampleIndex++) {
        const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
        const ivec2 iSamplePos = bilinearInfo.iBasePos + iOffset;
        if (IsOnScreen(iSamplePos, RenderSize())) {
            const float fWeight = bilinearInfo.fWeights[iSampleIndex];
            if (fWeight > fReconstructedDepthBilinearWeightThreshold) {
                const float fPrevDepthSample = LoadEstimatedDepth(estimatedIndex, iSamplePos);
                const float fPrevNearestDepthViewSpace = ConvertFromDeviceDepthToViewSpace(fPrevDepthSample);
                const float fDepthDiff = fCurrentDepthViewSpace - fPrevNearestDepthViewSpace;
                if (fDepthDiff > 0.0f) {
                    const float fPlaneDepth = ffxMin(fPrevDepthSample, fCurrentDepthSample);
                    const vec3 fCenter = GetViewSpacePosition(ivec2(RenderSize() * 0.5f), RenderSize(), fPlaneDepth);
                    const vec3 fCorner = GetViewSpacePosition(ivec2(0, 0), RenderSize(), fPlaneDepth);
                    const float fHalfViewportWidth = length(vec2(RenderSize()));
                    const float fDepthThreshold = ffxMin(fCurrentDepthViewSpace, fPrevNearestDepthViewSpace);
                    const float Ksep = 1.37e-05f;
                    const float Kfov = length(fCorner) / length(fCenter);
                    const float fRequiredDepthSeparation = Ksep * Kfov * fHalfViewportWidth * fDepthThreshold;
                    const float fResolutionFactor = ffxSaturate(length(vec2(RenderSize())) / length(vec2(1920.0f, 1080.0f)));
                    fDepth += float((fRequiredDepthSeparation / fDepthDiff) >= 1.0f) * fWeight;
                    fWeightSum += fWeight;
                }
            }
        }
    }
    return (fWeightSum > 0.0f) ? ffxSaturate(1.0f - fDepth / fWeightSum) : 0.0f;
}
void computeDisocclusionMask(ivec2 iPxPos)
{
    VectorFieldEntry here;
    UnpackVectorFieldEntries(LoadGameFieldMv(iPxPos), here);
    float fDilatedDepth = LoadEstimatedInterpolationFrameDepth(here.bValid ? iPxPos : FarthestAround(iPxPos));
    vec2 fDepthUv = (iPxPos + 0.5f) / RenderSize();
    float fCurrentDepthViewSpace = ConvertFromDeviceDepthToViewSpace(fDilatedDepth);
    VectorFieldEntry gameMv;
    LoadInpaintedGameFieldMv(fDepthUv, gameMv);
    const float fDepthClipInterpolatedToPrevious = 1.0f - ComputeDepthClip(0, fDepthUv + gameMv.fMotionVector, fDilatedDepth);
    const float fDepthClipInterpolatedToCurrent = 1.0f - ComputeDepthClip(1, fDepthUv - gameMv.fMotionVector, fDilatedDepth);
    vec2 fDisocclusionMask = vec2(fDepthClipInterpolatedToPrevious, fDepthClipInterpolatedToCurrent);
    fDisocclusionMask = vec2(greaterThanEqual(fDisocclusionMask, ffxBroadcast2(FFX_FRAMEINTERPOLATION_EPSILON)));
    const vec2 fSrcMotionVector = gameMv.fMotionVector * 2.0f;
    const ivec2 iSamplePosPrevious = ivec2((fDepthUv + fSrcMotionVector) * RenderSize());
    fDisocclusionMask.x = ffxSaturate(fDisocclusionMask.x + float(!IsOnScreen(iSamplePosPrevious, RenderSize())));
    const ivec2 iSamplePosCurrent = ivec2((fDepthUv - fSrcMotionVector) * RenderSize());
    fDisocclusionMask.y = ffxSaturate(fDisocclusionMask.y + float(!IsOnScreen(iSamplePosCurrent, RenderSize())));
    StoreDisocclusionMask(iPxPos, fDisocclusionMask);
}
layout (local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
void main()
{
    computeDisocclusionMask(ivec2(gl_GlobalInvocationID.xy));
}
