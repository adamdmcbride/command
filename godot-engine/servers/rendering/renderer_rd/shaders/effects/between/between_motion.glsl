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
uint ffxF32ToF16(float value)
{
    return packHalf2x16(vec2(value, 0.0));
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
float ffxRound(float x)
{
    return roundEven(x);
}
vec2 ffxRound(vec2 x)
{
    return roundEven(x);
}
vec3 ffxRound(vec3 x)
{
    return roundEven(x);
}
vec4 ffxRound(vec4 x)
{
    return roundEven(x);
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
 layout (set = 0, binding = 7, std140) uniform cbFI_t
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
    vec4 DeviceToViewSpaceTransformFactors()
    {
        return cbFI.fDeviceToViewDepth;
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
    layout (set = 0, binding = 2) uniform texture2D r_previous_interpolation_source;
    vec3 SamplePreviousBackbuffer(in vec2 fUv)
    {
        return textureLod(sampler2D(r_previous_interpolation_source, s_LinearClamp), fUv, 0.0).xyz;
    }
    layout (set = 0, binding = 3) uniform texture2D r_current_interpolation_source;
    vec3 SampleCurrentBackbuffer(in vec2 fUv)
    {
        return textureLod(sampler2D(r_current_interpolation_source, s_LinearClamp), fUv, 0.0).xyz;
    }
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
    layout(set = 0, binding = 4) uniform texture2D r_input_distortion_field;
    vec2 SampleDistortionField(in vec2 fUv)
    {
        return textureLod(sampler2D(r_input_distortion_field, s_LinearClamp), fUv, 0.0).xy;
    }
 layout(set = 0, binding = 5, r32ui) uniform uimage2D rw_game_motion_vector_field_x;
 layout(set = 0, binding = 6, r32ui) uniform uimage2D rw_game_motion_vector_field_y;
    void UpdateGameMotionVectorField(in ivec2 iPxPos, in uvec2 packedVector)
    {
        imageAtomicMax(rw_game_motion_vector_field_x, iPxPos, packedVector.x);
        imageAtomicMax(rw_game_motion_vector_field_y, iPxPos, packedVector.y);
    }
    uint UpdateGameMotionVectorFieldEx(in ivec2 iPxPos, in uvec2 packedVector)
    {
        uint uPreviousValueX = imageAtomicMax(rw_game_motion_vector_field_x, iPxPos, packedVector.x);
        uint uPreviousValueY = imageAtomicMax(rw_game_motion_vector_field_y, iPxPos, packedVector.y);
        const uint uExistingVectorFieldEntry = ffxMax(uPreviousValueX, uPreviousValueY);
        return uExistingVectorFieldEntry;
    }
 const float FFX_FRAMEINTERPOLATION_EPSILON = 1e-03f;
float RGBToLuma(vec3 fLinearRgb)
{
    return dot(fLinearRgb, vec3(0.2126f, 0.7152f, 0.0722f));
}
float LinearRec2020ToLuminance(vec3 linearRec2020RGB)
{
    float fY = 0.2627 * linearRec2020RGB.x + 0.678 * linearRec2020RGB.y + 0.0593 * linearRec2020RGB.z;
    return fY;
}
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
float RawRGBToLuminance(vec3 fRawRgb)
{
    float fLuminance = 0.0f;
    switch (BackBufferTransferFunction())
    {
    case 0:
        fLuminance = RGBToLuma(RawRGBToLinear(fRawRgb));
        break;
    case 1:
        fLuminance = LinearRec2020ToLuminance(RawRGBToLinear(fRawRgb));
        break;
    case 2:
        fLuminance = RGBToLuma(RawRGBToLinear(fRawRgb));
        break;
    }
    return fLuminance;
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
float ConvertFromDeviceDepthToViewSpace(float fDeviceDepth)
{
    const vec4 deviceToViewDepth = DeviceToViewSpaceTransformFactors();
    return deviceToViewDepth[1] / (fDeviceDepth - deviceToViewDepth[0]);
}
bool IsOnScreen(ivec2 pos, ivec2 size)
{
    return all(lessThan(uvec2(pos), uvec2(size)));
}
bool IsUvInside(vec2 fUv)
{
    return (fUv.x > 0.0f && fUv.x < 1.0f) && (fUv.y > 0.0f && fUv.y < 1.0f);
}
float MinDividedByMax(const float v0, const float v1)
{
    const float m = ffxMax(v0, v1);
    return m != 0 ? ffxMin(v0, v1) / m : 0;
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
uvec2 PackVectorFieldEntries(bool bIsPrimary, uint uHighPriorityFactor, uint uLowPriorityFactor, vec2 fMotionVector)
{
    const uint uPriority =
        (uint(bIsPrimary) * MOTION_VECTOR_FIELD_PRIMARY_VECTOR_INDICATION_BIT)
        | ((uHighPriorityFactor & PRIORITY_HIGH_MAX) << PRIORITY_HIGH_OFFSET)
        | ((uLowPriorityFactor & PRIORITY_LOW_MAX) << PRIORITY_LOW_OFFSET);
    uint packedX = uPriority | ffxF32ToF16(fMotionVector.x);
    uint packedY = uPriority | ffxF32ToF16(fMotionVector.y);
    return uvec2(packedX, packedY);
}
uint getPriorityFactorFromViewSpaceDepth(float fViewSpaceDepthInMeters)
{
    fViewSpaceDepthInMeters = ffxPow(fViewSpaceDepthInMeters, 0.33f);
    uint uPriorityFactor = uint(float(1 - (fViewSpaceDepthInMeters * (1.0f / (1.0f + fViewSpaceDepthInMeters)))) * PRIORITY_HIGH_MAX);
    return ffxMax(1, uPriorityFactor);
}
void computeGameFieldMvs(ivec2 iPxPos)
{
    const vec2 fUvInScreenSpace = (vec2(iPxPos) + 0.5f) / RenderSize();
    const vec2 fDistortionFieldUv = SampleDistortionField(fUvInScreenSpace);
    ivec2 iDistortionPixelOffset = ivec2(fDistortionFieldUv.xy * RenderSize());
    const vec2 fUvInInterpolationRectStart = vec2(InterpolationRectBase()) / DisplaySize();
    const vec2 fUvLetterBoxScale = vec2(InterpolationRectSize()) / DisplaySize();
    const vec2 fUvInInterpolationRect = fUvInInterpolationRectStart + fUvInScreenSpace * fUvLetterBoxScale;
    const float fDepthSample = LoadDilatedDepth(iPxPos + iDistortionPixelOffset);
    const vec2 fGameMotionVector = LoadDilatedMotionVector(iPxPos + iDistortionPixelOffset);
    const vec2 fMotionVectorHalf = fGameMotionVector * 0.5f;
    const vec2 fInterpolatedLocationUv = fUvInScreenSpace + fMotionVectorHalf;
    const float fViewSpaceDepth = ConvertFromDeviceDepthToViewSpace(fDepthSample);
    const uint uHighPriorityFactorPrimary = getPriorityFactorFromViewSpaceDepth(fViewSpaceDepth);
    vec3 prevBackbufferCol = SamplePreviousBackbuffer(fUvInInterpolationRect+ fGameMotionVector * fUvLetterBoxScale).xyz;
    vec3 curBackbufferCol = SampleCurrentBackbuffer(fUvInInterpolationRect).xyz;
    float prevLuma = 0.001f + RawRGBToLuminance(prevBackbufferCol);
    float currLuma = 0.001f + RawRGBToLuminance(curBackbufferCol);
    uint uLowPriorityFactor = uint(ffxRound(ffxPow(MinDividedByMax(prevLuma, currLuma), 1.0f / 1.0f) * PRIORITY_LOW_MAX))
    * uint(IsUvInside(fUvInInterpolationRect + fGameMotionVector * fUvLetterBoxScale));
    {
        const uvec2 packedVectorPrimary = PackVectorFieldEntries(true, uHighPriorityFactorPrimary, uLowPriorityFactor, fMotionVectorHalf);
        BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fInterpolatedLocationUv, RenderSize());
        for (int iSampleIndex = 0; iSampleIndex < 4; iSampleIndex++)
        {
            const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
            const ivec2 iSamplePos = bilinearInfo.iBasePos + iOffset;
            if (IsOnScreen(iSamplePos, RenderSize()))
            {
                UpdateGameMotionVectorField(iSamplePos, packedVectorPrimary);
            }
        }
    }
    const bool bWriteSecondaryVectors = false; // FarthestAround
    const bool bOld = length(fMotionVectorHalf * RenderSize()) > FFX_FRAMEINTERPOLATION_EPSILON;
    if (bWriteSecondaryVectors)
    {
        bool bWriteSecondary = true;
        uint uNumPrimaryHits = 0;
        const float fSecondaryStepScale = length(1.0f / RenderSize());
        const vec2 fStepMv = normalize(fGameMotionVector);
        const float fBreakDist = ffxMin(length(fMotionVectorHalf), length(vec2(0.5f, 0.5f)));
        for (float fMvScale = fSecondaryStepScale; fMvScale <= fBreakDist && bWriteSecondary; fMvScale += fSecondaryStepScale)
        {
            const vec2 fSecondaryLocationUv = fInterpolatedLocationUv - fStepMv * fMvScale;
            BilinearSamplingData bilinearInfo = GetBilinearSamplingData(fSecondaryLocationUv, RenderSize());
            uint uHighPriorityFactorSecondary = ffxMax(1, PRIORITY_HIGH_MAX - uHighPriorityFactorPrimary);
            const vec2 fToCenter = normalize(vec2(0.5f, 0.5f) - fSecondaryLocationUv);
            uLowPriorityFactor = uint(ffxMax(0.0f, dot(fToCenter, fStepMv)) * PRIORITY_LOW_MAX);
            const uvec2 packedVectorSecondary = PackVectorFieldEntries(false, uHighPriorityFactorSecondary, uLowPriorityFactor, fMotionVectorHalf);
            for (int iSampleIndex = 0; iSampleIndex < 1; iSampleIndex++)
            {
                const ivec2 iOffset = bilinearInfo.iOffsets[iSampleIndex];
                const ivec2 iSamplePos = bilinearInfo.iBasePos + iOffset;
                bWriteSecondary = bWriteSecondary && IsOnScreen(iSamplePos, RenderSize());
                if (bWriteSecondary)
                {
                    const uint uExistingVectorFieldEntry = UpdateGameMotionVectorFieldEx(iSamplePos, packedVectorSecondary);
                    uNumPrimaryHits += uint(PackedVectorFieldEntryIsPrimary(uExistingVectorFieldEntry));
                    bWriteSecondary = bWriteSecondary && (uNumPrimaryHits <= 3);
                }
            }
        }
    }
}
layout (local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
void main()
{
    computeGameFieldMvs(ivec2(gl_GlobalInvocationID.xy));
}
