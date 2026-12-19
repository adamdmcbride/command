#[compute]

#version 450

#extension GL_EXT_samplerless_texture_functions : require

#VERSION_DEFINES

/* AMD FidelityFX frame interpolation 1.1.4, MIT (thirdparty/amd-frame-between/LICENSE.txt), its includes put in one file. */


           const float FFX_FP16_MAX = 65504.0f;
 layout (set = 0, binding = 2, std140) uniform cbOF_t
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
        layout (set = 0, binding = 0) uniform utexture2D r_optical_flow_input;
        layout (set = 0, binding = 1, r32ui) uniform uimage2D rw_optical_flow_scd_histogram;
uint LoadOpticalFlowInput(ivec2 iPxPos)
{
    return texelFetch(r_optical_flow_input, iPxPos, 0).x;
}
void AtomicIncrementSCDHistogram(int iIndex, uint valueToAdd)
{
    imageAtomicAdd(rw_optical_flow_scd_histogram, ivec2(iIndex, 0), valueToAdd);
}
shared uint scdBuffer[256 * 10];
void GenerateSceneChangeDetectionHistogram(ivec3 iGlobalId, ivec2 iLocalId, int iLocalIndex, ivec2 iGroupId, ivec2 iGroupSize)
{
               const uint HistogramsPerDim = 3;
    uint divX = DisplaySize().x / HistogramsPerDim;
    uint divY = DisplaySize().y / HistogramsPerDim;
    uint nx = iGlobalId.z % HistogramsPerDim;
    uint ny = iGlobalId.z / HistogramsPerDim;
    uint startX = divX * nx;
    uint startY = divY * ny;
    uint stopX = startX + divX;
    uint stopY = startY + divY;
    const uint bufferOffset = iLocalIndex * 10;
    for (int i = 0; i < 10; i++)
    {
        scdBuffer[bufferOffset + i] = 0;
    }
    groupMemoryBarrier(); barrier();
    ivec2 coord = ivec2(startX + (4 * iGlobalId.x), startY + iGlobalId.y);
    if (coord.x < stopX)
    {
        for (; coord.y < stopY; coord.y += 128)
        {
            uvec4 color = uvec4(
                LoadOpticalFlowInput(coord + ivec2(0, 0)),
                LoadOpticalFlowInput(coord + ivec2(1, 0)),
                LoadOpticalFlowInput(coord + ivec2(2, 0)),
                LoadOpticalFlowInput(coord + ivec2(3, 0))
            );
            color *= 10;
            uint scramblingOffset = iLocalIndex % 10;
            atomicAdd(scdBuffer[color.x + scramblingOffset], 1);
            atomicAdd(scdBuffer[color.y + scramblingOffset], 1);
            atomicAdd(scdBuffer[color.z + scramblingOffset], 1);
            atomicAdd(scdBuffer[color.w + scramblingOffset], 1);
        }
    }
    groupMemoryBarrier(); barrier();
    uint value = 0;
    for (int i = 0; i < 10; i++)
    {
        value += scdBuffer[bufferOffset + i];
    }
    uint histogramStart = (iGroupSize.x * iGroupSize.y) * iGlobalId.z;
    AtomicIncrementSCDHistogram(int(histogramStart + iLocalIndex), value);
}
layout (local_size_x = 32, local_size_y = 8, local_size_z = 1) in;
void main()
{
    ivec2 iGroupSize = ivec2(32, 8);
    GenerateSceneChangeDetectionHistogram(ivec3(gl_GlobalInvocationID.xyz), ivec2(gl_LocalInvocationID.xy), int(gl_LocalInvocationIndex), ivec2(gl_WorkGroupID.xy), iGroupSize);
}
