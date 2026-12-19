#[compute]

#version 450

#extension GL_EXT_samplerless_texture_functions : require

#VERSION_DEFINES

/* AMD FidelityFX frame interpolation 1.1.4, MIT (thirdparty/amd-frame-between/LICENSE.txt), its includes put in one file. */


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
 layout (set = 0, binding = 5, std140) uniform cbOF_t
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
        layout (set = 0, binding = 0) uniform utexture2D r_optical_flow_input;
        layout (set = 0, binding = 1) uniform utexture2D r_optical_flow_previous_input;
        layout (set = 0, binding = 2) uniform itexture2D r_optical_flow;
        layout (set = 0, binding = 3, rg16i) uniform iimage2D rw_optical_flow_next_level;
        layout (set = 0, binding = 4, r32ui) uniform uimage2D rw_optical_flow_scd_output;
uint LoadOpticalFlowInput(ivec2 iPxPos)
{
    return texelFetch(r_optical_flow_input, iPxPos, 0).x;
}
uint LoadOpticalFlowPreviousInput(ivec2 iPxPos)
{
    return texelFetch(r_optical_flow_previous_input, iPxPos, 0).x;
}
ivec2 LoadOpticalFlow(ivec2 iPxPos)
{
    return texelFetch(r_optical_flow, iPxPos, 0).xy;
}
void StoreOpticalFlowNextLevel(ivec2 iPxPos, ivec2 motionVector)
{
    imageStore(rw_optical_flow_next_level, iPxPos, ivec4(motionVector, 0, 0));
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
shared ivec2 nearestVectors[4][4][4];
shared uint localRegion[4][4][4];
shared uint sads[4][4][4];
void ScaleOpticalFlowAdvanced(ivec3 iGlobalId, ivec3 iLocalId)
{
    if (IsSceneChanged())
    {
        StoreOpticalFlowNextLevel(iGlobalId.xy, ivec2(0, 0));
        return;
    }
    int xOffset = (iLocalId.z % 2) - 1 + iGlobalId.x % 2;
    int yOffset = (iLocalId.z / 2) - 1 + iGlobalId.y % 2;
    ivec2 srcOFPos = ivec2(
        (iGlobalId.x / 2) + xOffset,
        (iGlobalId.y / 2) + yOffset
    );
    ivec2 nearestVector = LoadOpticalFlow(srcOFPos);
    nearestVectors[iLocalId.z][iLocalId.y][iLocalId.x] = nearestVector * 2;
    int maxY = 4;
    for (int n = iLocalId.z; n < maxY; n += 4)
    {
        {
            ivec2 lumaPos = ivec2((iGlobalId.x) * 4, iGlobalId.y * maxY + n);
            uint firstPixel = LoadFirstImagePackedLuma(lumaPos);
            localRegion[n][iLocalId.y][iLocalId.x] = firstPixel;
        }
    }
    groupMemoryBarrier(); barrier();
    uint sad = 0;
    for (int n = 0; n < maxY; n++)
    {
        {
            ivec2 lumaPos = ivec2((iGlobalId.x) * 4, (iGlobalId.y * maxY + n)) + nearestVector;
            uint secondPixel = LoadSecondImagePackedLuma(lumaPos);
            sad += Sad(localRegion[n][iLocalId.y][iLocalId.x], secondPixel);
        }
    }
    sads[iLocalId.z][iLocalId.y][iLocalId.x] = sad;
    groupMemoryBarrier(); barrier();
    {
        if (iLocalId.z == 0)
        {
            uint bestSad = 0xffffffff;
            uint bestId = 0;
            for (int n = 0; n < 4; n++)
            {
                if ((sads[n][iLocalId.y][iLocalId.x]) < bestSad)
                {
                    bestSad = sads[n][iLocalId.y][iLocalId.x];
                    bestId = n;
                }
            }
            ivec2 outputVector = nearestVectors[bestId][iLocalId.y][iLocalId.x];
            StoreOpticalFlowNextLevel(iGlobalId.xy, outputVector);
        }
    }
}
layout (local_size_x = 4, local_size_y = 4, local_size_z = 4) in;
void main()
{
    ScaleOpticalFlowAdvanced(ivec3(gl_GlobalInvocationID.xyz), ivec3(gl_LocalInvocationID.xyz));
}
