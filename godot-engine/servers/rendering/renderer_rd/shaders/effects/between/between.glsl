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
float ffxMax(float x, float y)
{
    return max(x, y);
}
vec2 ffxMax(vec2 x, vec2 y)
{
    return max(x, y);
}
vec3 ffxMax(vec3 x, vec3 y)
{
    return max(x, y);
}
vec4 ffxMax(vec4 x, vec4 y)
{
    return max(x, y);
}
int ffxMax(int x, int y)
{
    return max(x, y);
}
ivec2 ffxMax(ivec2 x, ivec2 y)
{
    return max(x, y);
}
ivec3 ffxMax(ivec3 x, ivec3 y)
{
    return max(x, y);
}
ivec4 ffxMax(ivec4 x, ivec4 y)
{
    return max(x, y);
}
uint ffxMax(uint x, uint y)
{
    return max(x, y);
}
uvec2 ffxMax(uvec2 x, uvec2 y)
{
    return max(x, y);
}
uvec3 ffxMax(uvec3 x, uvec3 y)
{
    return max(x, y);
}
uvec4 ffxMax(uvec4 x, uvec4 y)
{
    return max(x, y);
}
float ffxPow(float x, float y)
{
    return pow(x, y);
}
vec2 ffxPow(vec2 x, vec2 y)
{
    return pow(x, y);
}
vec3 ffxPow(vec3 x, vec3 y)
{
    return pow(x, y);
}
vec4 ffxPow(vec4 x, vec4 y)
{
    return pow(x, y);
}
float ffxZeroOneSelect(float x, float y, float z)
{
    float r = (-x) * z + z;
    return x * y + r;
}
vec2 ffxZeroOneSelect(vec2 x, vec2 y, vec2 z)
{
    vec2 r = (-x) * z + z;
    return x * y + r;
}
vec3 ffxZeroOneSelect(vec3 x, vec3 y, vec3 z)
{
    vec3 r = (-x) * z + z;
    return x * y + r;
}
vec4 ffxZeroOneSelect(vec4 x, vec4 y, vec4 z)
{
    vec4 r = (-x) * z + z;
    return x * y + r;
}
float ffxZeroOneIsSigned(float x)
{
    return ffxSaturate(x * float(ffxAsFloat(0xff800000u)));
}
vec2 ffxZeroOneIsSigned(vec2 x)
{
    return ffxSaturate(x * ffxBroadcast2(ffxAsFloat(0xff800000u)));
}
vec3 ffxZeroOneIsSigned(vec3 x)
{
    return ffxSaturate(x * ffxBroadcast3(ffxAsFloat(0xff800000u)));
}
vec4 ffxZeroOneIsSigned(vec4 x)
{
    return ffxSaturate(x * ffxBroadcast4(ffxAsFloat(0xff800000u)));
}
float ffxLinearFromPQ(float value)
{
    float p = pow(value, float(0.0126833));
    return pow(ffxSaturate(p - float(0.835938)) / (float(18.8516) - float(18.6875) * p), float(6.27739));
}
vec2 ffxLinearFromPQ(vec2 value)
{
    vec2 p = pow(value, ffxBroadcast2(0.0126833));
    return pow(ffxSaturate(p - ffxBroadcast2(0.835938)) / (ffxBroadcast2(18.8516) - ffxBroadcast2(18.6875) * p), ffxBroadcast2(6.27739));
}
vec3 ffxLinearFromPQ(vec3 value)
{
    vec3 p = pow(value, ffxBroadcast3(0.0126833));
    return pow(ffxSaturate(p - ffxBroadcast3(0.835938)) / (ffxBroadcast3(18.8516) - ffxBroadcast3(18.6875) * p), ffxBroadcast3(6.27739));
}
float ffxLinearFromSrgb(float value)
{
    vec3 j = vec3(0.04045, 1.0 / 12.92, 2.4);
    vec2 k = vec2(1.0 / 1.055, 0.055 / 1.055);
    return ffxZeroOneSelect(ffxZeroOneIsSigned(value - j.x), value * j.y, pow(value * k.x + k.y, j.z));
}
vec2 ffxLinearFromSrgb(vec2 value)
{
    vec3 j = vec3(0.04045, 1.0 / 12.92, 2.4);
    vec2 k = vec2(1.0 / 1.055, 0.055 / 1.055);
    return ffxZeroOneSelect(ffxZeroOneIsSigned(value - j.xx), value * j.yy, pow(value * k.xx + k.yy, j.zz));
}
vec3 ffxLinearFromSrgb(vec3 value)
{
    vec3 j = vec3(0.04045, 1.0 / 12.92, 2.4);
    vec2 k = vec2(1.0 / 1.055, 0.055 / 1.055);
    return ffxZeroOneSelect(ffxZeroOneIsSigned(value - j.xxx), value * j.yyy, pow(value * k.xxx + k.yyy, j.zzz));
}
 layout (set = 0, binding = 10, std140) uniform cbFI_t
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
    ivec2 InterpolationRectBase()
    {
        return cbFI.interpolationRectBase;
    }
    ivec2 InterpolationRectSize()
    {
        return cbFI.interpolationRectSize;
    }
    ivec2 RenderSize()
    {
        return cbFI.renderSize;
    }
    ivec2 DisplaySize()
    {
        return cbFI.displaySize;
    }
    ivec2 GetOpticalFlowSize()
    {
        ivec2 iOpticalFlowSize = ivec2((1.0 / cbFI.opticalFlowScale) / vec2(cbFI.opticalFlowBlockSize.xx));
        return iOpticalFlowSize;
    }
    ivec2 GetOpticalFlowSize2()
    {
        return GetOpticalFlowSize() * 1;
    }
    ivec2 GetMaxRenderSize()
    {
        return cbFI.maxRenderSize;
    }
    uint BackBufferTransferFunction()
    {
        return cbFI.backBufferTransferFunction;
    }
    float MinLuminance()
    {
        return cbFI.minMaxLuminance[0];
    }
    float MaxLuminance()
    {
        return cbFI.minMaxLuminance[1];
    }
layout (set = 0, binding = 20) uniform sampler s_LinearClamp;
    layout (set = 0, binding = 4) uniform texture2D r_previous_interpolation_source;
    vec3 LoadPreviousBackbuffer(in ivec2 iPxPos)
    {
        return texelFetch(r_previous_interpolation_source, iPxPos, 0).rgb;
    }
    layout (set = 0, binding = 5) uniform texture2D r_current_interpolation_source;
    vec3 LoadCurrentBackbuffer(in ivec2 iPxPos)
    {
        return texelFetch(r_current_interpolation_source, iPxPos, 0).rgb;
    }
    layout (set = 0, binding = 6) uniform texture2D r_disocclusion_mask;
    vec4 SampleDisocclusionMask(in vec2 fUv)
    {
        return textureLod(sampler2D(r_disocclusion_mask, s_LinearClamp), fUv, 0);
    }
    layout (set = 0, binding = 0) uniform utexture2D r_game_motion_vector_field_x;
    layout (set = 0, binding = 1) uniform utexture2D r_game_motion_vector_field_y;
    uvec2 LoadGameFieldMv(in ivec2 iPxSample)
    {
        uint packedX = texelFetch(r_game_motion_vector_field_x, iPxSample, 0).x;
        uint packedY = texelFetch(r_game_motion_vector_field_y, iPxSample, 0).x;
        return uvec2(packedX, packedY);
    }
    layout (set = 0, binding = 2) uniform utexture2D r_optical_flow_motion_vector_field_x;
    layout (set = 0, binding = 3) uniform utexture2D r_optical_flow_motion_vector_field_y;
    uvec2 LoadOpticalFlowFieldMv(in ivec2 iPxSample)
    {
        uint packedX = texelFetch(r_optical_flow_motion_vector_field_x, iPxSample, 0).x;
        uint packedY = texelFetch(r_optical_flow_motion_vector_field_y, iPxSample, 0).x;
        return uvec2(packedX, packedY);
    }
    layout (set = 0, binding = 7) uniform texture2D r_inpainting_pyramid;
    vec4 LoadInpaintingPyramid(in int mipLevel, in uvec2 iPxInput)
    {
        return texelFetch(r_inpainting_pyramid, ivec2(iPxInput), mipLevel);
    }
    layout(set = 0, binding = 8) readonly buffer FrameInterpolationCounters_t
    {
        uint data[];
    } r_counters;
    uint LoadCounter(in int iPxPos)
    {
        return r_counters.data[iPxPos];
    }
    uint FrameIndexSinceLastReset()
    {
        return LoadCounter(1);
    }
 layout(set = 0, binding = 9, rgba16f) uniform image2D rw_output;
    void StoreFrameinterpolationOutput(in ivec2 iPxPos, in vec4 val)
    {
        imageStore(rw_output, iPxPos, val);
    }
 const float FFX_FRAMEINTERPOLATION_EPSILON = 1e-03f;
vec3 ffxscRGBToLinear(vec3 value, float minLuminance, float maxLuminance)
{
    vec3 p = value - ffxBroadcast3(minLuminance / 80.0f);
    return p / ffxBroadcast3((maxLuminance - minLuminance) / 80.0f);
}
vec3 RawRGBToLinear(vec3 fRawRgb)
{
    vec3 fLinearRgb;
    switch (BackBufferTransferFunction())
    {
    case 0:
        fLinearRgb = ffxLinearFromSrgb(fRawRgb);
        break;
    case 1:
        fLinearRgb = ffxLinearFromPQ(fRawRgb) * (10000.0f / MaxLuminance());
        break;
    case 2:
        fLinearRgb = ffxscRGBToLinear(fRawRgb, MinLuminance(), MaxLuminance());
        break;
    }
    return fLinearRgb;
}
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
bool IsUvInside(vec2 fUv)
{
    return (fUv.x > 0.0f && fUv.x < 1.0f) && (fUv.y > 0.0f && fUv.y < 1.0f);
}
bool IsInRect(ivec2 pos, ivec2 iRectCorner, ivec2 iRectSize)
{
    return (pos.x >= iRectCorner.x && pos.x < (iRectSize.x + iRectCorner.x) && pos.y >= iRectCorner.y && pos.y < (iRectSize.y + iRectCorner.y));
}
float NormalizedDot3(const vec3 v0, const vec3 v1)
{
    float fMaxLength = ffxMax(length(v0), length(v1));
    return fMaxLength > 0.0f ? dot(v0 / fMaxLength, v1 / fMaxLength) : 1.0f;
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
VectorFieldEntry NewVectorFieldEntry()
{
    VectorFieldEntry vfe;
    vfe.fMotionVector = vec2(0.0, 0.0);
    vfe.uHighPriorityFactor = 0.0;
    vfe.uLowPriorityFactor = 0.0;
    vfe.bValid = false;
    vfe.bPrimary = false;
    vfe.bSecondary = false;
    vfe.bInPainted = false;
    vfe.fVelocity = 0.0;
    vfe.bNegOutside = false;
    vfe.bPosOutside = false;
    return vfe;
}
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
void SampleOpticalFlowMotionVectorField(vec2 fUv, out VectorFieldEntry vfElement)
{
    const float scaleFactor = 1.0f;
    BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fUv, ivec2(GetOpticalFlowSize2() * scaleFactor));
    vfElement = NewVectorFieldEntry();
    float fWeightSum = 0.0f;
    for (int iSampleIndex = 0; iSampleIndex < 4; iSampleIndex++)
    {
        const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
        const ivec2 iSamplePos = bilinearInfo.iBasePos + iOffset;
        if (IsOnScreen(iSamplePos, ivec2(GetOpticalFlowSize2() * scaleFactor)))
        {
            const float fWeight = bilinearInfo.fWeights[iSampleIndex];
            VectorFieldEntry fOfVectorSample = NewVectorFieldEntry();
            ivec2 packedOpticalFlowMv = ivec2(LoadOpticalFlowFieldMv(iSamplePos));
            UnpackVectorFieldEntries(packedOpticalFlowMv, fOfVectorSample);
            vfElement.fMotionVector += fOfVectorSample.fMotionVector * fWeight;
            vfElement.uHighPriorityFactor += fOfVectorSample.uHighPriorityFactor * fWeight;
            vfElement.uLowPriorityFactor += fOfVectorSample.uLowPriorityFactor * fWeight;
            fWeightSum += fWeight;
        }
    }
    if (fWeightSum > 0.0f)
    {
        vfElement.fMotionVector /= fWeightSum;
        vfElement.uHighPriorityFactor /= fWeightSum;
        vfElement.uLowPriorityFactor /= fWeightSum;
    }
    vfElement.bNegOutside = !IsUvInside(fUv - vfElement.fMotionVector);
    vfElement.bPosOutside = !IsUvInside(fUv + vfElement.fMotionVector);
    vfElement.fVelocity = length(vfElement.fMotionVector);
}
struct InterpolationSourceColor
{
    vec3 fRaw;
    vec3 fLinear;
    float fBilinearWeightSum;
};
InterpolationSourceColor NewInterpolationSourceColor()
{
    InterpolationSourceColor c;
    c.fRaw = vec3(0.0, 0.0, 0.0);
    c.fLinear = vec3(0.0, 0.0, 0.0);
    c.fBilinearWeightSum = 0.0;
    return c;
}
InterpolationSourceColor SampleTextureBilinear(bool isCurrent, vec2 fUv, vec2 fMotionVector, ivec2 texSize)
{
    InterpolationSourceColor result = NewInterpolationSourceColor();
    vec2 fReprojectedUv = fUv + fMotionVector;
    BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fReprojectedUv, texSize);
    vec3 fColor = vec3(0.0, 0.0, 0.0);
    float fWeightSum = 0.0f;
    for (int iSampleIndex = 0; iSampleIndex < 4; iSampleIndex++) {
        const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
        const ivec2 iSamplePos = bilinearInfo.iBasePos + iOffset;
        if (IsInRect(iSamplePos, InterpolationRectBase(), InterpolationRectSize()))
        {
            float fWeight = bilinearInfo.fWeights[iSampleIndex];
            if (isCurrent)
                fColor += LoadCurrentBackbuffer(iSamplePos).rgb * fWeight;
            else
                fColor += LoadPreviousBackbuffer(iSamplePos).rgb * fWeight;
            fWeightSum += fWeight;
        }
    }
    fColor = (fWeightSum != 0.0f) ? fColor / fWeightSum : vec3(0.0f, 0.0f, 0.0f);
    result.fRaw = fColor;
    result.fLinear = RawRGBToLinear(fColor);
    result.fBilinearWeightSum = fWeightSum;
    return result;
}
void updateInPaintingWeight(inout float fInPaintingWeight, float fFactor)
{
    fInPaintingWeight = ffxSaturate(ffxMax(fInPaintingWeight, fFactor));
}
void computeInterpolatedColor(uvec2 iPxPos, out vec3 fInterpolatedColor, inout float fInPaintingWeight)
{
    const vec2 fUvInInterpolationRect = (vec2(iPxPos - InterpolationRectBase()) + 0.5f) / InterpolationRectSize();
    const vec2 fUvInScreenSpace = (vec2(iPxPos) + 0.5f) / DisplaySize();
    const vec2 fLrUvInInterpolationRect = fUvInInterpolationRect * (vec2(RenderSize()) / GetMaxRenderSize());
    const vec2 fUvLetterBoxScale = vec2(InterpolationRectSize()) / DisplaySize();
    VectorFieldEntry gameMv;
    LoadInpaintedGameFieldMv(fUvInInterpolationRect, gameMv);
    VectorFieldEntry ofMv;
    SampleOpticalFlowMotionVectorField(fUvInScreenSpace, ofMv);
    vec2 fDisocclusionFactor = vec2(equal(ffxSaturate(SampleDisocclusionMask(fLrUvInInterpolationRect).xy), vec2(1.0, 1.0)));
    InterpolationSourceColor fPrevColorGame = SampleTextureBilinear(false, fUvInScreenSpace, +gameMv.fMotionVector * fUvLetterBoxScale, DisplaySize());
    InterpolationSourceColor fCurrColorGame = SampleTextureBilinear(true, fUvInScreenSpace, -gameMv.fMotionVector * fUvLetterBoxScale, DisplaySize());
    InterpolationSourceColor fPrevColorOF = SampleTextureBilinear(false, fUvInScreenSpace, +ofMv.fMotionVector * fUvLetterBoxScale, DisplaySize());
    InterpolationSourceColor fCurrColorOF = SampleTextureBilinear(true, fUvInScreenSpace, -ofMv.fMotionVector * fUvLetterBoxScale, DisplaySize());
    float fDisoccludedFactor = 0.0f;
    {
        fDisocclusionFactor.x *= float(!gameMv.bPosOutside);
        fDisocclusionFactor.y *= float(!gameMv.bNegOutside);
        updateInPaintingWeight(fInPaintingWeight, float(length(fDisocclusionFactor) <= FFX_FRAMEINTERPOLATION_EPSILON));
        float t = 0.5f;
        t += 0.5f * (1 - (fDisocclusionFactor.x));
        t -= 0.5f * (1 - (fDisocclusionFactor.y));
        fInterpolatedColor = ffxLerp(fPrevColorGame.fRaw, fCurrColorGame.fRaw, ffxSaturate(t));
        fDisoccludedFactor = ffxSaturate(1 - ffxMin(fDisocclusionFactor.x, fDisocclusionFactor.y));
        if (fPrevColorGame.fBilinearWeightSum == 0.0f)
        {
            fInterpolatedColor = fCurrColorGame.fRaw;
        }
        else if (fCurrColorGame.fBilinearWeightSum == 0.0f)
        {
            fInterpolatedColor = fPrevColorGame.fRaw;
        }
        if (fPrevColorGame.fBilinearWeightSum == 0 && fCurrColorGame.fBilinearWeightSum == 0)
        {
            fInPaintingWeight = 1.0f;
        }
    }
    {
        float ofT = 0.5f;
        if (fPrevColorOF.fBilinearWeightSum > 0 && fCurrColorOF.fBilinearWeightSum > 0)
        {
            ofT = 0.5f;
        }
        else if (fPrevColorOF.fBilinearWeightSum > 0)
        {
            ofT = 0;
        } else {
            ofT = 1;
        }
        const vec3 ofColor = ffxLerp(fPrevColorOF.fRaw, fCurrColorOF.fRaw, ofT);
        float fOF_Sim = NormalizedDot3(fPrevColorOF.fRaw, fCurrColorOF.fRaw);
        float fGame_Sim = NormalizedDot3(fPrevColorGame.fRaw, fCurrColorGame.fRaw);
        fGame_Sim = ffxLerp(ffxMax(FFX_FRAMEINTERPOLATION_EPSILON, fGame_Sim), 1.0f, ffxSaturate(fDisoccludedFactor));
        float fGameMvBias = ffxPow(ffxSaturate(fGame_Sim / ffxMax(FFX_FRAMEINTERPOLATION_EPSILON, fOF_Sim)), 1.0f);
        const float fFrameIndexFactor = float(FrameIndexSinceLastReset() < 10);
        fGameMvBias = ffxLerp(fGameMvBias, 1.0f, fFrameIndexFactor);
        fInterpolatedColor = ffxLerp(ofColor, fInterpolatedColor, ffxSaturate(fGameMvBias));
        // Where the two pictures show different things (a see-through thing, a shadow: no motion is known), the
        // newer one alone: a mix of both shows it twice, half there.
        const vec3 fMost = ffxMax(fPrevColorGame.fRaw, fCurrColorGame.fRaw) + 0.02f;
        const vec3 fApart = abs(fPrevColorGame.fRaw - fCurrColorGame.fRaw) / fMost;
        const vec3 fFlowApart = abs(fPrevColorOF.fRaw - fCurrColorOF.fRaw) / (ffxMax(fPrevColorOF.fRaw, fCurrColorOF.fRaw) + 0.02f);
        const float fDiffer = ffxMin(ffxMax(fApart.x, ffxMax(fApart.y, fApart.z)), ffxMax(fFlowApart.x, ffxMax(fFlowApart.y, fFlowApart.z)));
        if (fDisoccludedFactor == 0.0f && fPrevColorGame.fBilinearWeightSum > 0.0f && fCurrColorGame.fBilinearWeightSum > 0.0f)
        {
            fInterpolatedColor = ffxLerp(fInterpolatedColor, LoadCurrentBackbuffer(ivec2(iPxPos)), smoothstep(0.2f, 0.5f, fDiffer));
        }
    }
}
void computeFrameinterpolation(ivec2 iPxPos)
{
    vec3 fColor = vec3(0, 0, 0);
    float fInPaintingWeight = 0.0f;
    if (IsInRect(iPxPos, InterpolationRectBase(), InterpolationRectSize()) == false || FrameIndexSinceLastReset() == 0)
    {
        fColor = LoadCurrentBackbuffer(iPxPos);
    }
    else
    {
        computeInterpolatedColor(iPxPos, fColor, fInPaintingWeight);
    }
    StoreFrameinterpolationOutput(ivec2(iPxPos), vec4(fColor, fInPaintingWeight));
}
layout (local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
void main()
{
    computeFrameinterpolation(ivec2(gl_GlobalInvocationID.xy));
}
