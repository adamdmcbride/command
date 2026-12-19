#[compute]

#version 450

#extension GL_EXT_samplerless_texture_functions : require

#VERSION_DEFINES

/* AMD FidelityFX frame interpolation 1.1.4, MIT (thirdparty/amd-frame-between/LICENSE.txt), its includes put in one file. */


           const float FFX_FP16_MAX = 65504.0f;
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
    bool Reset()
    {
        return cbFI.reset == 1;
    }
    layout (set = 0, binding = 0) uniform utexture2D r_optical_flow_scd;
    bool HasSceneChanged()
    {
        {
            return ((texelFetch(r_optical_flow_scd, ivec2(1, 0), 0).x) & 0xfu) != 0;
        }
    }
 layout(set = 0, binding = 5, rg8) uniform image2D rw_disocclusion_mask;
    void StoreDisocclusionMask(in ivec2 iPxPos, in vec2 val)
    {
        imageStore(rw_disocclusion_mask, iPxPos, vec4(val, 0.0, 0.0));
    }
 layout(set = 0, binding = 1, r32ui) uniform uimage2D rw_game_motion_vector_field_x;
 layout(set = 0, binding = 2, r32ui) uniform uimage2D rw_game_motion_vector_field_y;
    void StoreGameMotionVectorFieldX(in ivec2 iPxPos, in uint val)
    {
        imageStore(rw_game_motion_vector_field_x, iPxPos, uvec4(val, 0, 0, 0));
    }
    void StoreGameMotionVectorFieldY(in ivec2 iPxPos, in uint val)
    {
        imageStore(rw_game_motion_vector_field_y, iPxPos, uvec4(val, 0, 0, 0));
    }
 layout(set = 0, binding = 3, r32ui) uniform uimage2D rw_optical_flow_motion_vector_field_x;
 layout(set = 0, binding = 4, r32ui) uniform uimage2D rw_optical_flow_motion_vector_field_y;
    void StoreOpticalflowMotionVectorFieldX(in ivec2 iPxPos, in uint val)
    {
        imageStore(rw_optical_flow_motion_vector_field_x, iPxPos, uvec4(val, 0, 0, 0));
    }
    void StoreOpticalflowMotionVectorFieldY(in ivec2 iPxPos, in uint val)
    {
        imageStore(rw_optical_flow_motion_vector_field_y, iPxPos, uvec4(val, 0, 0, 0));
    }
    layout(set = 0, binding = 6) coherent buffer FrameInterpolationRWCounters_t
    {
        uint data[];
    } rw_counters;
    uint RWLoadCounter(in int iPxPos)
    {
        return rw_counters.data[iPxPos];
    }
    void StoreCounter(in int iPxPos, in uint counter)
    {
        rw_counters.data[iPxPos] = counter;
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
void setupFrameinterpolationResources(ivec2 iPxPos)
{
    StoreCounter(0, 0);
    if (all(equal(iPxPos, ivec2(0, 0))))
    {
        if(Reset() || HasSceneChanged()) {
            StoreCounter(1, 0);
        } else {
            uint counter = RWLoadCounter(1);
            StoreCounter(1, counter + 1);
        }
    }
    StoreGameMotionVectorFieldX(iPxPos, 0);
    StoreGameMotionVectorFieldY(iPxPos, 0);
    StoreOpticalflowMotionVectorFieldX(iPxPos, 0);
    StoreOpticalflowMotionVectorFieldY(iPxPos, 0);
    StoreDisocclusionMask(iPxPos, vec2(0.0, 0.0));
}
layout (local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
void main()
{
    setupFrameinterpolationResources(ivec2(gl_GlobalInvocationID.xy));
}
