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
 layout (set = 0, binding = 4, std140) uniform cbOF_t
    {
        ivec2 iInputLumaResolution;
        uint uOpticalFlowPyramidLevel;
        uint uOpticalFlowPyramidLevelCount;
        uint iFrameIndex;
        uint backbufferTransferFunction;
        vec2 minMaxLuminance;
    } cbOF;
bool CrossedSceneChangeThreshold(float sceneChangeValue)
{
    return sceneChangeValue > 0.45f;
}
        layout (set = 0, binding = 0, r32ui) uniform uimage2D rw_optical_flow_scd_histogram;
        layout (set = 0, binding = 1, r32f) uniform image2D rw_optical_flow_scd_previous_histogram;
        layout (set = 0, binding = 2, r32ui) uniform uimage2D rw_optical_flow_scd_temp;
        layout (set = 0, binding = 3, r32ui) uniform uimage2D rw_optical_flow_scd_output;
uint LoadRwSCDHistogram(int iIndex)
{
    return imageLoad(rw_optical_flow_scd_histogram, ivec2(iIndex, 0)).x;
}
void StoreSCDHistogram(int iIndex, uint value)
{
    imageStore(rw_optical_flow_scd_histogram, ivec2(iIndex, 0), uvec4(value, 0, 0, 0));
}
float LoadRwSCDPreviousHistogram(int iIndex)
{
    return imageLoad(rw_optical_flow_scd_previous_histogram, ivec2(iIndex, 0)).x;
}
void StoreSCDPreviousHistogram(int iIndex, float value)
{
    imageStore(rw_optical_flow_scd_previous_histogram, ivec2(iIndex, 0), vec4(value, 0.0, 0.0, 0.0));
}
uint LoadRwSCDTemp(int iIndex)
{
    return imageLoad(rw_optical_flow_scd_temp, ivec2(iIndex, 0)).x;
}
void AtomicIncrementSCDTemp(int iIndex, uint valueToAdd)
{
    imageAtomicAdd(rw_optical_flow_scd_temp, ivec2(iIndex, 0), valueToAdd);
}
void ResetSCDTemp()
{
    imageStore(rw_optical_flow_scd_temp, ivec2(0, 0), uvec4(0, 0, 0, 0));
    imageStore(rw_optical_flow_scd_temp, ivec2(1, 0), uvec4(0, 0, 0, 0));
    imageStore(rw_optical_flow_scd_temp, ivec2(2, 0), uvec4(0, 0, 0, 0));
}
uint LoadRwSCDOutput(int iIndex)
{
    return imageLoad(rw_optical_flow_scd_output, ivec2(iIndex, 0)).x;
}
void StoreSCDOutput(int iIndex, uint value)
{
    imageStore(rw_optical_flow_scd_output, ivec2(iIndex, 0), uvec4(value, 0, 0, 0));
}
uint AtomicIncrementSCDOutput(int iIndex, uint valueToAdd)
{
    return imageAtomicAdd(rw_optical_flow_scd_output, ivec2(iIndex, 0), valueToAdd);
}
shared float sourceHistogram[256];
shared float filteredHistogram[256];
shared float tempBuffer[256];
shared vec2 tempBuffer2[256];
void ComputeSCDHistogramsDivergence(ivec3 iGlobalId, ivec2 iLocalId, int iLocalIndex, ivec2 iGroupId, ivec2 iGroupSize)
{
               const float Factor = 1000000.0;
               const int WhereToStop = 3*9 - 1;
               const int HistogramCount = 3 * 3;
               const float Kernel[] = {
        0.0088122291, 0.027143577, 0.065114059, 0.12164907, 0.17699835, 0.20056541
    };
    sourceHistogram[iLocalIndex] = float(LoadRwSCDHistogram(iGlobalId.x));
    groupMemoryBarrier(); barrier();
    const int kernelShift = -5;
    const int indexToRead = iLocalIndex + kernelShift;
    float val = 0.0;
    val += Kernel[0] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 0)))];
    val += Kernel[1] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 1)))];
    val += Kernel[2] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 2)))];
    val += Kernel[3] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 3)))];
    val += Kernel[4] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 4)))];
    val += Kernel[5] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 5)))];
    val += Kernel[4] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 6)))];
    val += Kernel[3] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 7)))];
    val += Kernel[2] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 8)))];
    val += Kernel[1] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 9)))];
    val += Kernel[0] * sourceHistogram[(ffxMax(0, ffxMin(255, indexToRead + 10)))];
    val += 1.0;
    if (iGlobalId.y == 0)
    {
        if (iLocalIndex == 0)
            filteredHistogram[255] = 1.0;
        else
            filteredHistogram[iLocalIndex - 1] = val;
    }
    else if (iGlobalId.y == 1)
    {
        filteredHistogram[iLocalIndex] = val;
    }
    else if (iGlobalId.y == 2)
    {
        if (iLocalIndex == 255)
            filteredHistogram[0] = 1.0;
        else
            filteredHistogram[iLocalIndex + 1] = val;
    }
    groupMemoryBarrier(); barrier();
    tempBuffer[iLocalIndex] = filteredHistogram[iLocalIndex];
    groupMemoryBarrier(); barrier();
    if (iLocalIndex < 128) tempBuffer[iLocalIndex] += tempBuffer[iLocalIndex + 128];
    groupMemoryBarrier(); barrier();
    if (iLocalIndex < 64) tempBuffer[iLocalIndex] += tempBuffer[iLocalIndex + 64];
    groupMemoryBarrier(); barrier();
    if (iLocalIndex < 32) tempBuffer[iLocalIndex] += tempBuffer[iLocalIndex + 32];
    if (iLocalIndex < 16) tempBuffer[iLocalIndex] += tempBuffer[iLocalIndex + 16];
    if (iLocalIndex < 8 ) tempBuffer[iLocalIndex] += tempBuffer[iLocalIndex + 8];
    if (iLocalIndex < 4 ) tempBuffer[iLocalIndex] += tempBuffer[iLocalIndex + 4];
    if (iLocalIndex < 2 ) tempBuffer[iLocalIndex] += tempBuffer[iLocalIndex + 2];
    if (iLocalIndex < 1 ) tempBuffer[iLocalIndex] += tempBuffer[iLocalIndex + 1];
    groupMemoryBarrier(); barrier();
    filteredHistogram[iLocalIndex] /= tempBuffer[0];
    float currentFilteredHistogramsValue = filteredHistogram[iLocalIndex];
    float previousHistogramsValue = LoadRwSCDPreviousHistogram(iGlobalId.x);
    tempBuffer2[iLocalIndex] = vec2(
        currentFilteredHistogramsValue * log(currentFilteredHistogramsValue / previousHistogramsValue),
        previousHistogramsValue * log(previousHistogramsValue / currentFilteredHistogramsValue)
    );
    groupMemoryBarrier(); barrier();
    if (iLocalIndex < 128) tempBuffer2[iLocalIndex] += tempBuffer2[iLocalIndex + 128];
    groupMemoryBarrier(); barrier();
    if (iLocalIndex < 64) tempBuffer2[iLocalIndex] += tempBuffer2[iLocalIndex + 64];
    groupMemoryBarrier(); barrier();
    if (iLocalIndex < 32) tempBuffer2[iLocalIndex] += tempBuffer2[iLocalIndex + 32];
    if (iLocalIndex < 16) tempBuffer2[iLocalIndex] += tempBuffer2[iLocalIndex + 16];
    if (iLocalIndex < 8 ) tempBuffer2[iLocalIndex] += tempBuffer2[iLocalIndex + 8];
    if (iLocalIndex < 4 ) tempBuffer2[iLocalIndex] += tempBuffer2[iLocalIndex + 4];
    if (iLocalIndex < 2 ) tempBuffer2[iLocalIndex] += tempBuffer2[iLocalIndex + 2];
    if (iLocalIndex == 0)
    {
        vec2 sum = tempBuffer2[0] + tempBuffer2[1];
        float resFloat = 1 - exp(-(abs(sum.x) + abs(sum.y)));
        uint resUInt = uint((resFloat / float(HistogramCount)) * Factor);
        AtomicIncrementSCDTemp(iGlobalId.y, resUInt);
        uint oldFinishedGroupCount = AtomicIncrementSCDOutput(2, 1);
        if (oldFinishedGroupCount == WhereToStop)
        {
            uint res0 = LoadRwSCDTemp(0);
            uint res1 = LoadRwSCDTemp(1);
            uint res2 = LoadRwSCDTemp(2);
            float sceneChangeValue = ffxMin(res0, ffxMin(res1, res2)) / Factor;
            uint history = LoadRwSCDOutput(1) << 1;
            if (CrossedSceneChangeThreshold(sceneChangeValue))
            {
                history |= 1;
            }
            StoreSCDOutput(0, ffxAsUInt32(sceneChangeValue));
            StoreSCDOutput(1, history);
            StoreSCDOutput(2, 0);
            ResetSCDTemp();
        }
    }
    if (iGlobalId.y == 1)
    {
        StoreSCDPreviousHistogram(iGlobalId.x, currentFilteredHistogramsValue);
        StoreSCDHistogram(iGlobalId.x, 0);
    }
}
layout (local_size_x = 256, local_size_y = 1, local_size_z = 1) in;
void main()
{
    ivec2 iGroupSize = ivec2(256, 1);
    ComputeSCDHistogramsDivergence(ivec3(gl_GlobalInvocationID.xyz), ivec2(gl_LocalInvocationID.xy), int(gl_LocalInvocationIndex), ivec2(gl_WorkGroupID.xy), iGroupSize);
}
