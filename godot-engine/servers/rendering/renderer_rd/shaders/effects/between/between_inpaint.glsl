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
    ivec2 DisplaySize()
    {
        return cbFI.displaySize;
    }
    bool Reset()
    {
        return cbFI.reset == 1;
    }
    int GetHUDLessAttachedFactor()
    {
        return cbFI.HUDLessAttachedFactor;
    }
    uint GetDispatchFlags()
    {
        return cbFI.dispatchFlags;
    }
    vec3 GetDebugBarColor()
    {
        return cbFI.debugBarColor;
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
    layout (set = 0, binding = 3) uniform texture2D r_current_interpolation_source;
    vec3 LoadCurrentBackbuffer(in ivec2 iPxPos)
    {
        return texelFetch(r_current_interpolation_source, iPxPos, 0).rgb;
    }
    layout (set = 0, binding = 0) uniform utexture2D r_optical_flow_scd;
    bool HasSceneChanged()
    {
        {
            return ((texelFetch(r_optical_flow_scd, ivec2(1, 0), 0).x) & 0xfu) != 0;
        }
    }
    layout (set = 0, binding = 1) uniform texture2D r_inpainting_pyramid;
    vec4 LoadInpaintingPyramid(in int mipLevel, in uvec2 iPxInput)
    {
        return texelFetch(r_inpainting_pyramid, ivec2(iPxInput), mipLevel);
    }
    layout (set = 0, binding = 2) uniform texture2D r_present_backbuffer;
    vec4 LoadPresentBackbuffer(in ivec2 iPxInput)
    {
        return texelFetch(r_present_backbuffer, iPxInput, 0);
    }
 layout(set = 0, binding = 7, rgba16f) uniform image2D rw_output;
    vec4 RWLoadFrameinterpolationOutput(in ivec2 iPxPos)
    {
        return imageLoad(rw_output, iPxPos);
    }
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
float MinDividedByMax(const float v0, const float v1)
{
    const float m = ffxMax(v0, v1);
    return m != 0 ? ffxMin(v0, v1) / m : 0;
}
float CalculateStaticContentFactor(vec3 fCurrentInterpolationSource, vec3 fPresentColor)
{
    const vec3 fFactor = ffxSaturate(vec3(
        ffxSaturate((1.0f - MinDividedByMax(fCurrentInterpolationSource.r, fPresentColor.r)) / 0.1f),
        ffxSaturate((1.0f - MinDividedByMax(fCurrentInterpolationSource.g, fPresentColor.g)) / 0.1f),
        ffxSaturate((1.0f - MinDividedByMax(fCurrentInterpolationSource.b, fPresentColor.b)) / 0.1f)
    ));
    return max(fFactor.x, max(fFactor.y, fFactor.z));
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
vec4 ComputeInpaintingLevel(vec2 fUv, const int iMipLevel, const ivec2 iTexSize)
{
    BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fUv, iTexSize);
    vec4 fColor = vec4(0.0, 0.0, 0.0, 0.0);
    for (int iSampleIndex = 0; iSampleIndex < 4; iSampleIndex++) {
        const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
        const ivec2 iSamplePos = bilinearInfo.iBasePos + iOffset;
        if (IsOnScreen(iSamplePos, iTexSize)) {
            vec4 fSample = LoadInpaintingPyramid(iMipLevel, iSamplePos);
            const float fWeight = bilinearInfo.fWeights[iSampleIndex] * float(fSample.w > 0.0f);
            fColor += vec4(fSample.rgb * fWeight, fWeight);
        }
    }
    return fColor;
}
vec3 ComputeInpainting(ivec2 iPxPos)
{
    vec2 fUv = (iPxPos + 0.5f) / (DisplaySize());
    vec4 fColor = vec4(0.0, 0.0, 0.0, 0.0);
    float fWeightSum = 0.0f;
    ivec2 iTexSize = DisplaySize();
    for (int iMipLevel = 0; iMipLevel < 10; iMipLevel++) {
        iTexSize /= 2;
        vec4 fMipColor = ComputeInpaintingLevel(fUv, iMipLevel, iTexSize);
        if (fMipColor.w > 0.0f) {
            const vec3 fNormalizedMipColor = fMipColor.rgb / fMipColor.w;
            const float fMipWeight = ffxPow(1.0f - iMipLevel / 10.0f, 3.0f) * fMipColor.w;
            fColor += vec4(fNormalizedMipColor, 1.0f) * fMipWeight;
        }
    }
    return fColor.rgb / fColor.w;
}
void drawDebugTearLines(ivec2 iPxPos, inout vec3 fColor, inout bool bWriteColor)
{
    if (iPxPos.x < 16)
    {
        fColor.g = 1.f;
        bWriteColor = true;
    }
    else if (iPxPos.x > DisplaySize().x - 16)
    {
        fColor += GetDebugBarColor();
        bWriteColor = true;
    }
}
void drawDebugResetIndicators(ivec2 iPxPos, inout vec3 fColor, inout bool bWriteColor)
{
    if (iPxPos.y < 32 && Reset())
    {
        fColor.r = 1.f;
        bWriteColor = true;
    }
    else if (iPxPos.y > 32 && iPxPos.y < 64 && HasSceneChanged())
    {
        fColor.b = 1.f;
        bWriteColor = true;
    }
}
void computeInpainting(ivec2 iPxPos)
{
    bool bWriteColor = false;
    vec4 fInterpolatedColor = RWLoadFrameinterpolationOutput(iPxPos);
    const float fInPaintingWeight = fInterpolatedColor.w;
    if (fInPaintingWeight > FFX_FRAMEINTERPOLATION_EPSILON)
    {
        fInterpolatedColor.rgb = ffxLerp(fInterpolatedColor.rgb, ComputeInpainting(iPxPos) * float(DisplaySize().x > 0), fInPaintingWeight);
        bWriteColor = true;
    }
    if (GetHUDLessAttachedFactor() == 1)
    {
        const vec3 fCurrentInterpolationSource = LoadCurrentBackbuffer(iPxPos).rgb;
        const vec3 fPresentColor = LoadPresentBackbuffer(iPxPos).rgb;
        if (any(greaterThan(abs(fCurrentInterpolationSource - fPresentColor), vec3(0.0, 0.0, 0.0))))
        {
            const float fStaticFactor = CalculateStaticContentFactor(RawRGBToLinear(fCurrentInterpolationSource), RawRGBToLinear(fPresentColor));
            if (fStaticFactor > FFX_FRAMEINTERPOLATION_EPSILON)
            {
                fInterpolatedColor.rgb = ffxLerp(fInterpolatedColor.rgb, fPresentColor, fStaticFactor);
                bWriteColor = true;
            }
        }
    }
    if ((GetDispatchFlags() & (1 << 0)) != 0)
    {
        drawDebugTearLines(iPxPos, fInterpolatedColor.rgb, bWriteColor);
    }
    if ((GetDispatchFlags() & (1 << 1)) != 0)
    {
        drawDebugResetIndicators(iPxPos, fInterpolatedColor.rgb, bWriteColor);
    }
    if (bWriteColor)
    {
        StoreFrameinterpolationOutput(iPxPos, vec4(fInterpolatedColor.rgb, 1.0f));
    }
}
layout (local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
void main()
{
    computeInpainting(ivec2(gl_GlobalInvocationID.xy));
}
