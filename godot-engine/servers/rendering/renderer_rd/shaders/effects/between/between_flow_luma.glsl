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
 layout (set = 0, binding = 2, std140) uniform cbOF_t
    {
        ivec2 iInputLumaResolution;
        uint uOpticalFlowPyramidLevel;
        uint uOpticalFlowPyramidLevelCount;
        uint iFrameIndex;
        uint backbufferTransferFunction;
        vec2 minMaxLuminance;
    } cbOF;
uint BackbufferTransferFunction()
{
    return cbOF.backbufferTransferFunction;
}
vec2 MinMaxLuminance()
{
    return cbOF.minMaxLuminance;
}
        layout (set = 0, binding = 0) uniform texture2D r_input_color;
        layout (set = 0, binding = 1, r8ui) uniform uimage2D rw_optical_flow_input;
vec4 LoadInputColor(uvec2 iPxHistory)
{
    return texelFetch(r_input_color, ivec2(iPxHistory), 0);
}
void StoreOpticalFlowInput(ivec2 iPxPos, uint fLuma)
{
    imageStore(rw_optical_flow_input, iPxPos, uvec4(fLuma, 0, 0, 0));
}
float LuminanceToPerceivedLuminance(float fLuminance)
{
    float fPercievedLuminance = 0;
    if (fLuminance <= 216.0f / 24389.0f) {
        fPercievedLuminance = fLuminance * (24389.0f / 27.0f);
    }
    else {
        fPercievedLuminance = ffxPow(fLuminance, 1.0f / 3.0f) * 116.0f - 16.0f;
    }
    return fPercievedLuminance * 0.01f;
}
float LinearLdrToLuminance(vec3 linearRec709RGB)
{
    float fY = 0.2126 * linearRec709RGB.x + 0.7152 * linearRec709RGB.y + 0.0722 * linearRec709RGB.z;
    return fY;
}
float LinearRec2020ToLuminance(vec3 linearRec2020RGB)
{
    float fY = 0.2627 * linearRec2020RGB.x + 0.678 * linearRec2020RGB.y + 0.0593 * linearRec2020RGB.z;
    return fY;
}
float PQCorrectedHdrToLuminance(vec3 pq, float maxLuminance)
{
    float fY = LinearRec2020ToLuminance(ffxLinearFromPQ(pq) * (10000.0f / maxLuminance));
    return fY;
}
vec3 ffxscRGBToLinear(vec3 value, float minLuminance, float maxLuminance)
{
    vec3 p = value - ffxBroadcast3(minLuminance / 80.0f);
    return p / ffxBroadcast3((maxLuminance - minLuminance) / 80.0f);
}
float SCRGBCorrectedHdrToLuminance(vec3 scRGB, float minLuminance, float maxLuminance)
{
    float fY = LinearLdrToLuminance(ffxscRGBToLinear(scRGB, minLuminance, maxLuminance));
    return fY;
}
void PrepareLuma(ivec2 iGlobalId, int iLocalIndex)
{
#pragma unroll
    for (int y = 0; y < 2; y++)
    {
#pragma unroll
        for (int x = 0; x < 2; x++)
        {
            ivec2 pos = iGlobalId * ivec2(2, 2) + ivec2(x, y);
            ivec2 iPxHrPos = pos;
            float fY = 0.0;
            vec3 inputColor = LoadInputColor(iPxHrPos).rgb;
            uint backbufferTransferFunction = BackbufferTransferFunction();
            if (backbufferTransferFunction == 0)
            {
                fY = LinearLdrToLuminance(inputColor);
            }
            else if (backbufferTransferFunction == 1)
            {
                fY = PQCorrectedHdrToLuminance(inputColor, MinMaxLuminance()[1]);
                fY = LuminanceToPerceivedLuminance(fY);
            }
            else if (backbufferTransferFunction == 2)
            {
                fY = SCRGBCorrectedHdrToLuminance(inputColor, MinMaxLuminance()[0], MinMaxLuminance()[1]);
                fY = LuminanceToPerceivedLuminance(fY);
            }
            StoreOpticalFlowInput(pos, uint(fY * 255));
        }
    }
}
layout (local_size_x = 16, local_size_y = 16, local_size_z = 1) in;
void main()
{
    PrepareLuma(ivec2(gl_GlobalInvocationID.xy), int(gl_LocalInvocationIndex));
}
