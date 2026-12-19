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
        layout (set = 0, binding = 0) uniform itexture2D r_optical_flow_previous;
        layout (set = 0, binding = 1, rg16i) uniform iimage2D rw_optical_flow;
ivec2 LoadPreviousOpticalFlow(ivec2 iPxPos)
{
    return texelFetch(r_optical_flow_previous, iPxPos, 0).xy;
}
void StoreOpticalFlow(ivec2 iPxPos, ivec2 motionVector)
{
    imageStore(rw_optical_flow, iPxPos, ivec4(motionVector, 0, 0));
}
void FilterOpticalFlow(ivec2 iGlobalId, ivec2 iLocalId, ivec2 iGroupId, int iLocalIndex)
{
    ivec2 tmpMV[9];
    int idx = 0;
    for (int xx = -1; xx < 2; xx++)
    {
        for (int yy = -1; yy < 2; yy++)
        {
            tmpMV[idx] = LoadPreviousOpticalFlow(iGlobalId + ivec2(xx, yy));
            idx++;
        }
    }
    uint ret = 0xFFFFFFFF;
    for (int i = 0; i < 9; ++i)
    {
        uint tmp = 0;
        for (int j = 0; j < 9; ++j)
        {
            ivec2 delta = tmpMV[i] - tmpMV[j];
            tmp = delta.x * delta.x + (delta.y * delta.y + tmp);
        }
        ret = min(((tmp) << 4) | i, ret);
    }
    uint minIdx = ret & 0xF;
    StoreOpticalFlow(iGlobalId, tmpMV[minIdx]);
}
layout (local_size_x = 16, local_size_y = 4, local_size_z = 1) in;
void main()
{
    FilterOpticalFlow(ivec2(gl_GlobalInvocationID.xy), ivec2(gl_LocalInvocationID.xy), ivec2(gl_WorkGroupID.xy), int(gl_LocalInvocationIndex));
}
