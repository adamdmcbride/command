#[compute]

#version 450

#extension GL_EXT_samplerless_texture_functions : require

#VERSION_DEFINES

/* AMD FidelityFX frame interpolation 1.1.4, MIT (thirdparty/amd-frame-between/LICENSE.txt), its includes put in one file. */


vec4 ffxBroadcast4(float value)
{
    return vec4(value, value, value, value);
}
ivec4 ffxBroadcast4(int value)
{
    return ivec4(value, value, value, value);
}
uvec4 ffxBroadcast4(uint value)
{
    return uvec4(value, value, value, value);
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
uint GetPackedLuma(int width, int x, uint luma0, uint luma1, uint luma2, uint luma3)
{
    uint packedLuma = luma0 | (luma1 << 8) | (luma2 << 16) | (luma3 << 24);
    if (x < 0)
    {
        uint outOfScreenFiller = packedLuma & 0xffu;
        if (x <= -1)
            packedLuma = (packedLuma << 8) | outOfScreenFiller;
        if (x <= -2)
            packedLuma = (packedLuma << 8) | outOfScreenFiller;
        if (x <= -3)
            packedLuma = (packedLuma << 8) | outOfScreenFiller;
    }
    else if (x > width - 4)
    {
        uint outOfScreenFiller = packedLuma & 0xff000000u;
        if (x >= width - 3)
            packedLuma = (packedLuma >> 8) | outOfScreenFiller;
        if (x >= width - 2)
            packedLuma = (packedLuma >> 8) | outOfScreenFiller;
        if (x >= width - 1)
            packedLuma = (packedLuma >> 8) | outOfScreenFiller;
    }
    return packedLuma;
}
uint Sad(uint a, uint b)
{
    return abs(int((a >> 0) & 0xffu) - int((b >> 0) & 0xffu)) +
        abs(int((a >> 8) & 0xffu) - int((b >> 8) & 0xffu)) +
        abs(int((a >> 16) & 0xffu) - int((b >> 16) & 0xffu)) +
        abs(int((a >> 24) & 0xffu) - int((b >> 24) & 0xffu));
}
uvec4 QSad(uint a0, uint a1, uint b)
{
    uvec4 sad;
    sad.x = Sad(a0, b);
    a0 = (a0 >> 8) | ((a1 & 0xffu) << 24);
    a1 >>= 8;
    sad.y = Sad(a0, b);
    a0 = (a0 >> 8) | ((a1 & 0xffu) << 24);
    a1 >>= 8;
    sad.z = Sad(a0, b);
    a0 = (a0 >> 8) | ((a1 & 0xffu) << 24);
    sad.w = Sad(a0, b);
    return sad;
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
ivec2 DisplaySize()
{
    return cbOF.iInputLumaResolution;
}
uint FrameIndex()
{
    return cbOF.iFrameIndex;
}
uint OpticalFlowPyramidLevel()
{
    return cbOF.uOpticalFlowPyramidLevel;
}
uint OpticalFlowPyramidLevelCount()
{
    return cbOF.uOpticalFlowPyramidLevelCount;
}
        layout (set = 0, binding = 0) uniform utexture2D r_optical_flow_input;
        layout (set = 0, binding = 1) uniform utexture2D r_optical_flow_previous_input;
        layout (set = 0, binding = 2, rg16i) uniform iimage2D rw_optical_flow;
        layout (set = 0, binding = 3, r32ui) uniform uimage2D rw_optical_flow_scd_output;
uint LoadOpticalFlowInput(ivec2 iPxPos)
{
    return texelFetch(r_optical_flow_input, iPxPos, 0).x;
}
uint LoadOpticalFlowPreviousInput(ivec2 iPxPos)
{
    return texelFetch(r_optical_flow_previous_input, iPxPos, 0).x;
}
ivec2 LoadRwOpticalFlow(ivec2 iPxPos)
{
    return imageLoad(rw_optical_flow, iPxPos).xy;
}
void StoreOpticalFlow(ivec2 iPxPos, ivec2 motionVector)
{
    imageStore(rw_optical_flow, iPxPos, ivec4(motionVector, 0, 0));
}
uint LoadRwSCDOutput(int iIndex)
{
    return imageLoad(rw_optical_flow_scd_output, ivec2(iIndex, 0)).x;
}
bool IsSceneChanged()
{
    if (FrameIndex() <= 5)
    {
        return true;
    }
    else
    {
        return (LoadRwSCDOutput(1) & 0xfu) != 0;
    }
}
uint LoadFirstImagePackedLuma(ivec2 iPxPos)
{
    const int lumaTextureWidth = DisplaySize().x >> OpticalFlowPyramidLevel();
    const int lumaTextureHeight = DisplaySize().y >> OpticalFlowPyramidLevel();
    ivec2 adjustedPos = ivec2(
        (ffxMax(0, ffxMin(lumaTextureWidth - 4, iPxPos.x))),
        (ffxMax(0, ffxMin(lumaTextureHeight - 1, iPxPos.y)))
    );
    uint luma0 = LoadOpticalFlowInput(adjustedPos + ivec2(0, 0));
    uint luma1 = LoadOpticalFlowInput(adjustedPos + ivec2(1, 0));
    uint luma2 = LoadOpticalFlowInput(adjustedPos + ivec2(2, 0));
    uint luma3 = LoadOpticalFlowInput(adjustedPos + ivec2(3, 0));
    return GetPackedLuma(lumaTextureWidth, iPxPos.x, luma0, luma1, luma2, luma3);
}
uint LoadSecondImagePackedLuma(ivec2 iPxPos)
{
    const int lumaTextureWidth = DisplaySize().x >> OpticalFlowPyramidLevel();
    const int lumaTextureHeight = DisplaySize().y >> OpticalFlowPyramidLevel();
    ivec2 adjustedPos = ivec2(
        (ffxMax(0, ffxMin(lumaTextureWidth - 4, iPxPos.x))),
        (ffxMax(0, ffxMin(lumaTextureHeight - 1, iPxPos.y)))
    );
    uint luma0 = LoadOpticalFlowPreviousInput(adjustedPos + ivec2(0, 0));
    uint luma1 = LoadOpticalFlowPreviousInput(adjustedPos + ivec2(1, 0));
    uint luma2 = LoadOpticalFlowPreviousInput(adjustedPos + ivec2(2, 0));
    uint luma3 = LoadOpticalFlowPreviousInput(adjustedPos + ivec2(3, 0));
    return GetPackedLuma(lumaTextureWidth, iPxPos.x, luma0, luma1, luma2, luma3);
}
shared uint pixels[(4 * 2)][(4 * 2) / 4];
shared uint searchBuffer[1][((4 * 2) + (8)*2) * (((4 * 2) + (8)*2)/4)];
shared uint sadMapBuffer[4][(8) * 2][((8) * 2) / 4 + 1];
shared uint group_value;
uint group_sum(uint value, int index)
{
    groupMemoryBarrier(); barrier();
    if (index == 0)
    {
        group_value = 0u;
    }
    groupMemoryBarrier(); barrier();
    atomicAdd(group_value, value);
    groupMemoryBarrier(); barrier();
    return group_value;
}
uint group_min(uint value, int index)
{
    groupMemoryBarrier(); barrier();
    if (index == 0)
    {
        group_value = 0xffffffffu;
    }
    groupMemoryBarrier(); barrier();
    atomicMin(group_value, value);
    groupMemoryBarrier(); barrier();
    return group_value;
}
uint BlockSad64(uint blockSadSum, int iLocalIndex, int iLaneToBlockId, int block)
{
    if (iLaneToBlockId != block)
    {
        blockSadSum = 0u;
    }
    return group_sum(blockSadSum, iLocalIndex);
}
uint SadMapMinReduction256(ivec2 iSearchId, int iLocalIndex)
{
    uint min01 = ffxMin(sadMapBuffer[0][iSearchId.y][iSearchId.x], sadMapBuffer[1][iSearchId.y][iSearchId.x]);
    uint min23 = ffxMin(sadMapBuffer[2][iSearchId.y][iSearchId.x], sadMapBuffer[3][iSearchId.y][iSearchId.x]);
    uint min0123 = ffxMin(min01, min23);
    return group_min(min0123, iLocalIndex);
}
void LoadSearchBuffer(int iLocalIndex, ivec2 iPxPosShifted)
{
    int baseX = (iPxPosShifted.x - (8));
    int baseY = (iPxPosShifted.y - (8));
    for (int id = iLocalIndex; id < (((4 * 2) + (8)*2)/4) * ((4 * 2) + (8)*2); id += (4 * 16))
    {
        int idx = id % (((4 * 2) + (8)*2)/4);
        int idy = id / (((4 * 2) + (8)*2)/4);
        int x = baseX + idx * 4;
        int y = baseY + idy;
        searchBuffer[0][id] = LoadSecondImagePackedLuma(ivec2(x, y));
    }
    groupMemoryBarrier(); barrier();
}
uvec4 CalculateQSads2(ivec2 iSearchId)
{
    uvec4 sad = ffxBroadcast4(0u);
    for (int dy = 0; dy < (4 * 2); dy++)
    {
        int rowOffset = (iSearchId.y + dy) * (((4 * 2) + (8)*2)/4);
        uint a0 = searchBuffer[0][rowOffset + iSearchId.x];
        uint a1 = searchBuffer[0][rowOffset + iSearchId.x + 1];
        uint a2 = searchBuffer[0][rowOffset + iSearchId.x + 2];
        sad += QSad(a0, a1, pixels[dy][0]);
        sad += QSad(a1, a2, pixels[dy][1]);
    }
    return sad;
}
uvec2 abs_2(ivec2 val)
{
    ivec2 tmp = val;
    ivec2 mask = tmp >> 31;
    uvec2 res = (tmp + mask) ^ mask;
    return res;
}
uint EncodeSearchCoord(ivec2 coord)
{
    uvec2 absCoord = uvec2(abs_2(coord - 8));
    return uint(absCoord.y << 12) | uint(absCoord.x << 8) | uint(coord.y << 4) | uint(coord.x);
}
ivec2 DecodeSearchCoord(uint bits)
{
    int dx = int(bits & 0xfu) - (8);
    int dy = int((bits >> 4) & 0xfu) - (8);
    return ivec2(dx, dy);
}
void PrepareSadMap(ivec2 iSearchId, uvec4 qsad)
{
    sadMapBuffer[0][iSearchId.y][iSearchId.x] = (qsad.x << 16) | EncodeSearchCoord(ivec2(iSearchId.x * 4 + 0, iSearchId.y));
    sadMapBuffer[1][iSearchId.y][iSearchId.x] = (qsad.y << 16) | EncodeSearchCoord(ivec2(iSearchId.x * 4 + 1, iSearchId.y));
    sadMapBuffer[2][iSearchId.y][iSearchId.x] = (qsad.z << 16) | EncodeSearchCoord(ivec2(iSearchId.x * 4 + 2, iSearchId.y));
    sadMapBuffer[3][iSearchId.y][iSearchId.x] = (qsad.w << 16) | EncodeSearchCoord(ivec2(iSearchId.x * 4 + 3, iSearchId.y));
    groupMemoryBarrier(); barrier();
}
uint ABfe(uint src, uint off, uint bits) { uint mask = (1u << bits) - 1u; return (src >> off) & mask; }
void MapThreads(in ivec2 iGroupId, in int iLocalIndex,
                out ivec2 iSearchId, out ivec2 iPxPos, out int iLaneToBlockId)
{
    iSearchId = ivec2(ABfe(iLocalIndex, 0u, 2u), ABfe(iLocalIndex, 2u, 4u));
    iLaneToBlockId = int(ABfe(iLocalIndex, 1u, 1u) | (ABfe(iLocalIndex, 5u, 1u) << 1u));
    iPxPos = (iGroupId << 4u) + iSearchId * ivec2(4, 1);
}
void ComputeOpticalFlowAdvanced(ivec2 iGlobalId, ivec2 iLocalId, ivec2 iGroupId, int iLocalIndex)
{
    ivec2 iSearchId;
    ivec2 iPxPos;
    int iLaneToBlockId;
    MapThreads(iGroupId, iLocalIndex, iSearchId, iPxPos, iLaneToBlockId);
    ivec2 currentOFPos = iPxPos >> 3u;
    if (IsSceneChanged())
    {
        if ((iSearchId.y & 0x7) == 0 && (iSearchId.x & 0x1) == 0)
        {
            StoreOpticalFlow(currentOFPos, ivec2(0, 0));
        }
        return;
    }
    const bool bUsePredictionFromPreviousLevel = (OpticalFlowPyramidLevel() != OpticalFlowPyramidLevelCount() - 1);
    uint packedLuma_4blocks = LoadFirstImagePackedLuma(iPxPos);
    uint prevPackedLuma_4blocks = LoadSecondImagePackedLuma(iPxPos);
    uint sad_4blocks = Sad(packedLuma_4blocks, prevPackedLuma_4blocks);
    ivec2 ofGroupOffset = iGroupId << 1u;
    ivec2 pixelGroupOffset = iGroupId << 4u;
    ivec2 blockId;
    for (blockId.y = 0; blockId.y < 2; blockId.y++)
    {
        for (blockId.x = 0; blockId.x < 2; blockId.x++)
        {
            ivec2 currentVector = LoadRwOpticalFlow(ofGroupOffset + blockId);
            if (!bUsePredictionFromPreviousLevel)
            {
                currentVector = ivec2(0, 0);
            }
            if (iLaneToBlockId == blockId.y * 2 + blockId.x)
            {
                pixels[iSearchId.y & 0x7][iSearchId.x & 0x1] = packedLuma_4blocks;
            }
            LoadSearchBuffer(iLocalIndex, pixelGroupOffset + blockId * 8 + currentVector);
            uvec4 qsad = CalculateQSads2(iSearchId);
            PrepareSadMap(iSearchId, qsad);
            uint minSad = SadMapMinReduction256(iSearchId, iLocalIndex);
            ivec2 minSadCoord = DecodeSearchCoord(minSad);
            ivec2 newVector = currentVector + minSadCoord;
            uint blockSadSum = BlockSad64(sad_4blocks, iLocalIndex, iLaneToBlockId, blockId.x + blockId.y * 2);
            if (OpticalFlowPyramidLevel() == 0 && blockSadSum <= (minSad >> 16u))
            {
                newVector = ivec2(0, 0);
            }
            {
                StoreOpticalFlow(ofGroupOffset + blockId, newVector);
            }
        }
    }
}
layout (local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
void main()
{
    ComputeOpticalFlowAdvanced(ivec2(gl_GlobalInvocationID.xy), ivec2(gl_LocalInvocationID.xy), ivec2(gl_WorkGroupID.xy), int(gl_LocalInvocationIndex));
}
