#[compute]

#version 450

#extension GL_EXT_samplerless_texture_functions : require

#VERSION_DEFINES

/* AMD FidelityFX frame interpolation 1.1.4, MIT (thirdparty/amd-frame-between/LICENSE.txt), its includes put in one file. */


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
uint ffxBitfieldExtract(uint src, uint off, uint bits)
{
    return bitfieldExtract(src, int(off), int(bits));
}
uint ffxBitfieldInsertMask(uint src, uint ins, uint bits)
{
    return bitfieldInsert(src, ins, 0, int(bits));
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
           const float FFX_FP16_MAX = 65504.0f;
uvec2 ffxRemapForWaveReduction(uint a)
{
    return uvec2(ffxBitfieldInsertMask(ffxBitfieldExtract(a, 2u, 3u), a, 1u), ffxBitfieldInsertMask(ffxBitfieldExtract(a, 3u, 3u), ffxBitfieldExtract(a, 1u, 2u), 2u));
}
 layout (set = 0, binding = 15, std140) uniform cbFI_t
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
    ivec2 DisplaySize()
    {
        return cbFI.displaySize;
    }
    layout (set = 0, binding = 16, std140) uniform cbInpaintingPyramid_t
    {
        uint mips;
        uint numWorkGroups;
        uvec2 workGroupOffset;
    } cbInpaintingPyramid;
    uint NumMips()
    {
        return cbInpaintingPyramid.mips;
    }
    uint NumWorkGroups()
    {
        return cbInpaintingPyramid.numWorkGroups;
    }
    uvec2 WorkGroupOffset()
    {
        return cbInpaintingPyramid.workGroupOffset;
    }
    layout (set = 0, binding = 0) uniform texture2D r_output;
    vec4 LoadFrameInterpolationOutput(in ivec2 iPxInput)
    {
        return texelFetch(r_output, iPxInput, 0);
    }
    layout(set = 0, binding = 1) coherent buffer FrameInterpolationRWCounters_t
    {
        uint data[];
    } rw_counters;
    void StoreCounter(in int iPxPos, in uint counter)
    {
        rw_counters.data[iPxPos] = counter;
    }
    void AtomicIncreaseCounter(in int iPxPos, out uint oldVal)
    {
        oldVal = atomicAdd(rw_counters.data[iPxPos], 1);
    }
    layout(set = 0, binding = 2, rgba16f) uniform image2D rw_inpainting_pyramid0;
    layout(set = 0, binding = 3, rgba16f) uniform image2D rw_inpainting_pyramid1;
    layout(set = 0, binding = 4, rgba16f) uniform image2D rw_inpainting_pyramid2;
    layout(set = 0, binding = 5, rgba16f) uniform image2D rw_inpainting_pyramid3;
    layout(set = 0, binding = 6, rgba16f) uniform image2D rw_inpainting_pyramid4;
    layout(set = 0, binding = 7, rgba16f) coherent uniform image2D rw_inpainting_pyramid5;
    layout(set = 0, binding = 8, rgba16f) uniform image2D rw_inpainting_pyramid6;
    layout(set = 0, binding = 9, rgba16f) uniform image2D rw_inpainting_pyramid7;
    layout(set = 0, binding = 10, rgba16f) uniform image2D rw_inpainting_pyramid8;
    layout(set = 0, binding = 11, rgba16f) uniform image2D rw_inpainting_pyramid9;
    layout(set = 0, binding = 12, rgba16f) uniform image2D rw_inpainting_pyramid10;
    layout(set = 0, binding = 13, rgba16f) uniform image2D rw_inpainting_pyramid11;
    layout(set = 0, binding = 14, rgba16f) uniform image2D rw_inpainting_pyramid12;
    vec4 RWLoadInpaintingPyramid(in ivec2 iPxPos, in uint index)
    {
        if (index == 0) { return imageLoad(rw_inpainting_pyramid0, iPxPos); };
        if (index == 1) { return imageLoad(rw_inpainting_pyramid1, iPxPos); };
        if (index == 2) { return imageLoad(rw_inpainting_pyramid2, iPxPos); };
        if (index == 3) { return imageLoad(rw_inpainting_pyramid3, iPxPos); };
        if (index == 4) { return imageLoad(rw_inpainting_pyramid4, iPxPos); };
        if (index == 5) { return imageLoad(rw_inpainting_pyramid5, iPxPos); };
        if (index == 6) { return imageLoad(rw_inpainting_pyramid6, iPxPos); };
        if (index == 7) { return imageLoad(rw_inpainting_pyramid7, iPxPos); };
        if (index == 8) { return imageLoad(rw_inpainting_pyramid8, iPxPos); };
        if (index == 9) { return imageLoad(rw_inpainting_pyramid9, iPxPos); };
        if (index == 10) { return imageLoad(rw_inpainting_pyramid10, iPxPos); };
        if (index == 11) { return imageLoad(rw_inpainting_pyramid11, iPxPos); };
        if (index == 12) { return imageLoad(rw_inpainting_pyramid12, iPxPos); };
        return vec4(0.0, 0.0, 0.0, 0.0);
    }
    void StoreInpaintingPyramid(in ivec2 iPxPos, in vec4 outValue, in uint index)
    {
        if (index == 0) { imageStore(rw_inpainting_pyramid0, iPxPos, outValue); };
        if (index == 1) { imageStore(rw_inpainting_pyramid1, iPxPos, outValue); };
        if (index == 2) { imageStore(rw_inpainting_pyramid2, iPxPos, outValue); };
        if (index == 3) { imageStore(rw_inpainting_pyramid3, iPxPos, outValue); };
        if (index == 4) { imageStore(rw_inpainting_pyramid4, iPxPos, outValue); };
        if (index == 5) { imageStore(rw_inpainting_pyramid5, iPxPos, outValue); };
        if (index == 6) { imageStore(rw_inpainting_pyramid6, iPxPos, outValue); };
        if (index == 7) { imageStore(rw_inpainting_pyramid7, iPxPos, outValue); };
        if (index == 8) { imageStore(rw_inpainting_pyramid8, iPxPos, outValue); };
        if (index == 9) { imageStore(rw_inpainting_pyramid9, iPxPos, outValue); };
        if (index == 10) { imageStore(rw_inpainting_pyramid10, iPxPos, outValue); };
        if (index == 11) { imageStore(rw_inpainting_pyramid11, iPxPos, outValue); };
        if (index == 12) { imageStore(rw_inpainting_pyramid12, iPxPos, outValue); };
    }
 const float FFX_FRAMEINTERPOLATION_EPSILON = 1e-03f;
struct BilinearSamplingData
{
    ivec2 iOffsets[4];
    float fWeights[4];
    ivec2 iBasePos;
};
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
shared uint spdCounter;
shared float spdIntermediateR[16][16];
shared float spdIntermediateG[16][16];
shared float spdIntermediateB[16][16];
shared float spdIntermediateA[16][16];
vec4 SpdLoadSourceImage(ivec2 tex, uint slice)
{
    vec4 fColor = LoadFrameInterpolationOutput(tex) * float(DisplaySize().x > 0);
    fColor.w = ffxSaturate(1.0f - fColor.w);
    if (tex.x < InterpolationRectBase().x || tex.x >= (InterpolationRectSize().x + InterpolationRectBase().x) || tex.y < InterpolationRectBase().y ||
        tex.y >= (InterpolationRectSize().y + InterpolationRectBase().y))
    {
        fColor.w = 0.0f;
    }
    return fColor;
}
vec4 SpdLoad(ivec2 tex, uint slice)
{
    return RWLoadInpaintingPyramid(tex, 5);
}
void SpdStore(ivec2 pix, vec4 outValue, uint index, uint slice)
{
    StoreInpaintingPyramid(pix, outValue, index);
}
void SpdIncreaseAtomicCounter(uint slice)
{
    AtomicIncreaseCounter(0, spdCounter);
}
uint SpdGetAtomicCounter()
{
    return spdCounter;
}
void SpdResetAtomicCounter(uint slice)
{
    StoreCounter(0, 0);
}
vec4 SpdLoadIntermediate(uint x, uint y)
{
    return vec4(
        spdIntermediateR[x][y],
        spdIntermediateG[x][y],
        spdIntermediateB[x][y],
        spdIntermediateA[x][y]);
}
void SpdStoreIntermediate(uint x, uint y, vec4 value)
{
    spdIntermediateR[x][y] = value.x;
    spdIntermediateG[x][y] = value.y;
    spdIntermediateB[x][y] = value.z;
    spdIntermediateA[x][y] = value.w;
}
vec4 SpdReduce4(vec4 v0, vec4 v1, vec4 v2, vec4 v3)
{
    vec4 w = vec4(v0.w, v1.w, v2.w, v3.w);
    float sum = (w[0] + w[1] + w[2] + w[3]);
    if (sum == 0.0f) {
        return vec4(0.0, 0.0, 0.0, 0.0);
    }
    return (v0 * w[0] + v1 * w[1] + v2 * w[2] + v3 * w[3]) / sum;
}
void ffxSpdWorkgroupShuffleBarrier()
{
    groupMemoryBarrier(); barrier();
}
bool SpdExitWorkgroup(uint numWorkGroups, uint localInvocationIndex, uint slice)
{
    if (localInvocationIndex == 0)
    {
        SpdIncreaseAtomicCounter(slice);
    }
    ffxSpdWorkgroupShuffleBarrier();
    return (SpdGetAtomicCounter() != (numWorkGroups - 1));
}
vec4 SpdReduceIntermediate(uvec2 i0, uvec2 i1, uvec2 i2, uvec2 i3)
{
    vec4 v0 = SpdLoadIntermediate(i0.x, i0.y);
    vec4 v1 = SpdLoadIntermediate(i1.x, i1.y);
    vec4 v2 = SpdLoadIntermediate(i2.x, i2.y);
    vec4 v3 = SpdLoadIntermediate(i3.x, i3.y);
    return SpdReduce4(v0, v1, v2, v3);
}
vec4 SpdReduceLoad4(uvec2 i0, uvec2 i1, uvec2 i2, uvec2 i3, uint slice)
{
    vec4 v0 = SpdLoad(ivec2(i0), slice);
    vec4 v1 = SpdLoad(ivec2(i1), slice);
    vec4 v2 = SpdLoad(ivec2(i2), slice);
    vec4 v3 = SpdLoad(ivec2(i3), slice);
    return SpdReduce4(v0, v1, v2, v3);
}
vec4 SpdReduceLoad4(uvec2 base, uint slice)
{
    return SpdReduceLoad4(uvec2(base + uvec2(0, 0)), uvec2(base + uvec2(0, 1)), uvec2(base + uvec2(1, 0)), uvec2(base + uvec2(1, 1)), slice);
}
vec4 SpdReduceLoadSourceImage4(uvec2 i0, uvec2 i1, uvec2 i2, uvec2 i3, uint slice)
{
    vec4 v0 = SpdLoadSourceImage(ivec2(i0), slice);
    vec4 v1 = SpdLoadSourceImage(ivec2(i1), slice);
    vec4 v2 = SpdLoadSourceImage(ivec2(i2), slice);
    vec4 v3 = SpdLoadSourceImage(ivec2(i3), slice);
    return SpdReduce4(v0, v1, v2, v3);
}
vec4 SpdReduceLoadSourceImage(uvec2 base, uint slice)
{
    return SpdReduceLoadSourceImage4(uvec2(base + uvec2(0, 0)), uvec2(base + uvec2(0, 1)), uvec2(base + uvec2(1, 0)), uvec2(base + uvec2(1, 1)), slice);
}
void SpdDownsampleMips_0_1_LDS(uint x, uint y, uvec2 workGroupID, uint localInvocationIndex, uint mip, uint slice)
{
    vec4 v[4];
    ivec2 tex = ivec2(workGroupID.xy * 64) + ivec2(x * 2, y * 2);
    ivec2 pix = ivec2(workGroupID.xy * 32) + ivec2(x, y);
    v[0] = SpdReduceLoadSourceImage(tex, slice);
    SpdStore(pix, v[0], 0, slice);
    tex = ivec2(workGroupID.xy * 64) + ivec2(x * 2 + 32, y * 2);
    pix = ivec2(workGroupID.xy * 32) + ivec2(x + 16, y);
    v[1] = SpdReduceLoadSourceImage(tex, slice);
    SpdStore(pix, v[1], 0, slice);
    tex = ivec2(workGroupID.xy * 64) + ivec2(x * 2, y * 2 + 32);
    pix = ivec2(workGroupID.xy * 32) + ivec2(x, y + 16);
    v[2] = SpdReduceLoadSourceImage(tex, slice);
    SpdStore(pix, v[2], 0, slice);
    tex = ivec2(workGroupID.xy * 64) + ivec2(x * 2 + 32, y * 2 + 32);
    pix = ivec2(workGroupID.xy * 32) + ivec2(x + 16, y + 16);
    v[3] = SpdReduceLoadSourceImage(tex, slice);
    SpdStore(pix, v[3], 0, slice);
    if (mip <= 1)
        return;
    for (uint i = 0; i < 4; i++)
    {
        SpdStoreIntermediate(x, y, v[i]);
        ffxSpdWorkgroupShuffleBarrier();
        if (localInvocationIndex < 64)
        {
            v[i] = SpdReduceIntermediate(uvec2(x * 2 + 0, y * 2 + 0), uvec2(x * 2 + 1, y * 2 + 0), uvec2(x * 2 + 0, y * 2 + 1), uvec2(x * 2 + 1, y * 2 + 1));
            SpdStore(ivec2(workGroupID.xy * 16) + ivec2(x + (i % 2) * 8, y + (i / 2) * 8), v[i], 1, slice);
        }
        ffxSpdWorkgroupShuffleBarrier();
    }
    if (localInvocationIndex < 64)
    {
        SpdStoreIntermediate(x + 0, y + 0, v[0]);
        SpdStoreIntermediate(x + 8, y + 0, v[1]);
        SpdStoreIntermediate(x + 0, y + 8, v[2]);
        SpdStoreIntermediate(x + 8, y + 8, v[3]);
    }
}
void SpdDownsampleMips_0_1(uint x, uint y, uvec2 workGroupID, uint localInvocationIndex, uint mip, uint slice)
{
    SpdDownsampleMips_0_1_LDS(x, y, workGroupID, localInvocationIndex, mip, slice);
}
void SpdDownsampleMip_2(uint x, uint y, uvec2 workGroupID, uint localInvocationIndex, uint mip, uint slice)
{
    if (localInvocationIndex < 64)
    {
        vec4 v = SpdReduceIntermediate(uvec2(x * 2 + 0, y * 2 + 0), uvec2(x * 2 + 1, y * 2 + 0), uvec2(x * 2 + 0, y * 2 + 1), uvec2(x * 2 + 1, y * 2 + 1));
        SpdStore(ivec2(workGroupID.xy * 8) + ivec2(x, y), v, mip, slice);
        SpdStoreIntermediate(x * 2 + y % 2, y * 2, v);
    }
}
void SpdDownsampleMip_3(uint x, uint y, uvec2 workGroupID, uint localInvocationIndex, uint mip, uint slice)
{
    if (localInvocationIndex < 16)
    {
        vec4 v =
            SpdReduceIntermediate(uvec2(x * 4 + 0 + 0, y * 4 + 0), uvec2(x * 4 + 2 + 0, y * 4 + 0), uvec2(x * 4 + 0 + 1, y * 4 + 2), uvec2(x * 4 + 2 + 1, y * 4 + 2));
        SpdStore(ivec2(workGroupID.xy * 4) + ivec2(x, y), v, mip, slice);
        SpdStoreIntermediate(x * 4 + y, y * 4, v);
    }
}
void SpdDownsampleMip_4(uint x, uint y, uvec2 workGroupID, uint localInvocationIndex, uint mip, uint slice)
{
    if (localInvocationIndex < 4)
    {
        vec4 v = SpdReduceIntermediate(uvec2(x * 8 + 0 + 0 + y * 2, y * 8 + 0),
                                         uvec2(x * 8 + 4 + 0 + y * 2, y * 8 + 0),
                                         uvec2(x * 8 + 0 + 1 + y * 2, y * 8 + 4),
                                         uvec2(x * 8 + 4 + 1 + y * 2, y * 8 + 4));
        SpdStore(ivec2(workGroupID.xy * 2) + ivec2(x, y), v, mip, slice);
        SpdStoreIntermediate(x + y * 2, 0, v);
    }
}
void SpdDownsampleMip_5(uvec2 workGroupID, uint localInvocationIndex, uint mip, uint slice)
{
    if (localInvocationIndex < 1)
    {
        vec4 v = SpdReduceIntermediate(uvec2(0, 0), uvec2(1, 0), uvec2(2, 0), uvec2(3, 0));
        SpdStore(ivec2(workGroupID.xy), v, mip, slice);
    }
}
void SpdDownsampleMips_6_7(uint x, uint y, uint mips, uint slice)
{
    ivec2 tex = ivec2(x * 4 + 0, y * 4 + 0);
    ivec2 pix = ivec2(x * 2 + 0, y * 2 + 0);
    vec4 v0 = SpdReduceLoad4(tex, slice);
    SpdStore(pix, v0, 6, slice);
    tex = ivec2(x * 4 + 2, y * 4 + 0);
    pix = ivec2(x * 2 + 1, y * 2 + 0);
    vec4 v1 = SpdReduceLoad4(tex, slice);
    SpdStore(pix, v1, 6, slice);
    tex = ivec2(x * 4 + 0, y * 4 + 2);
    pix = ivec2(x * 2 + 0, y * 2 + 1);
    vec4 v2 = SpdReduceLoad4(tex, slice);
    SpdStore(pix, v2, 6, slice);
    tex = ivec2(x * 4 + 2, y * 4 + 2);
    pix = ivec2(x * 2 + 1, y * 2 + 1);
    vec4 v3 = SpdReduceLoad4(tex, slice);
    SpdStore(pix, v3, 6, slice);
    if (mips <= 7)
        return;
    vec4 v = SpdReduce4(v0, v1, v2, v3);
    SpdStore(ivec2(x, y), v, 7, slice);
    SpdStoreIntermediate(x, y, v);
}
void SpdDownsampleNextFour(uint x, uint y, uvec2 workGroupID, uint localInvocationIndex, uint baseMip, uint mips, uint slice)
{
    if (mips <= baseMip)
        return;
    ffxSpdWorkgroupShuffleBarrier();
    SpdDownsampleMip_2(x, y, workGroupID, localInvocationIndex, baseMip, slice);
    if (mips <= baseMip + 1)
        return;
    ffxSpdWorkgroupShuffleBarrier();
    SpdDownsampleMip_3(x, y, workGroupID, localInvocationIndex, baseMip + 1, slice);
    if (mips <= baseMip + 2)
        return;
    ffxSpdWorkgroupShuffleBarrier();
    SpdDownsampleMip_4(x, y, workGroupID, localInvocationIndex, baseMip + 2, slice);
    if (mips <= baseMip + 3)
        return;
    ffxSpdWorkgroupShuffleBarrier();
    SpdDownsampleMip_5(workGroupID, localInvocationIndex, baseMip + 3, slice);
}
void SpdDownsample(uvec2 workGroupID, uint localInvocationIndex, uint mips, uint numWorkGroups, uint slice)
{
    uvec2 sub_xy = ffxRemapForWaveReduction(localInvocationIndex % 64);
    uint x = sub_xy.x + 8 * ((localInvocationIndex >> 6) % 2);
    uint y = sub_xy.y + 8 * ((localInvocationIndex >> 7));
    SpdDownsampleMips_0_1(x, y, workGroupID, localInvocationIndex, mips, slice);
    SpdDownsampleNextFour(x, y, workGroupID, localInvocationIndex, 2, mips, slice);
    if (mips <= 6)
        return;
    if (SpdExitWorkgroup(numWorkGroups, localInvocationIndex, slice))
        return;
    SpdResetAtomicCounter(slice);
    SpdDownsampleMips_6_7(x, y, mips, slice);
    SpdDownsampleNextFour(x, y, uvec2(0, 0), localInvocationIndex, 8, mips, slice);
}
void SpdDownsample(uvec2 workGroupID, uint localInvocationIndex, uint mips, uint numWorkGroups, uint slice, uvec2 workGroupOffset)
{
    SpdDownsample(workGroupID + workGroupOffset, localInvocationIndex, mips, numWorkGroups, slice);
}
void computeFrameinterpolationInpaintingPyramid(ivec3 iGroupId, int iLocalIndex)
{
    SpdDownsample(
        uvec2(iGroupId.xy),
        uint(iLocalIndex),
        uint(NumMips()),
        uint(NumWorkGroups()),
        uint(iGroupId.z),
        uvec2(WorkGroupOffset()));
}
layout (local_size_x = 256, local_size_y = 1, local_size_z = 1) in;
void main()
{
    computeFrameinterpolationInpaintingPyramid(ivec3(gl_WorkGroupID), int(gl_LocalInvocationIndex));
}
