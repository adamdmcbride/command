#!/bin/bash
# Pi, one queued GPU job per driver kit (KIT=next|lane): the driver features this lane depends on, a Monado
# hello_xr frame loop (Vulkan2), and the Firefox WebGL renderer probe. Output: logs/probe-<KIT>.txt
K=$HOME/claude-khronos; O=$K/logs/probe-${KIT:-next}.txt
{
echo "== kit $KHR_KIT"
vulkaninfo --summary 2>&1 | grep -E "driverInfo|apiVersion|deviceName|conformance"
vulkaninfo 2>/dev/null | grep -E "^\s*(shaderInt64|shaderFloat64|shaderInt16|textureCompressionBC|textureCompressionASTC_HDR|textureCompressionETC2|tessellationShader|geometryShader|multiview|globalPriorityQuery)\s*=" | sort -u
eglinfo -p surfaceless 2>/dev/null | grep -E "OpenGL (core )?(ES )?profile version" | sort -u
eglinfo -p surfaceless 2>/dev/null | grep -oE "GL_(KHR_texture_compression_astc_hdr|ARB_texture_compression_bptc|EXT_texture_compression_bptc|ARB_tessellation_shader|ARB_gpu_shader_fp64|ARB_gl_spirv|EXT_texture_compression_rgtc|ARB_gpu_shader_int64|EXT_texture_compression_s3tc)" | sort | uniq -c
echo "== hello_xr Vulkan2"
XR_EXTRA_ENV="XRT_LOG=debug" timeout 60 $K/openxr/xr-run.sh hello-vk2-${KIT:-next} timeout 25 $K/inst/bin/hello_xr -g Vulkan2
grep -E "Created device|vkCreateDevice|global priority|VK_[A-Z]+_[A-Za-z_0-9]+ +(required|optional)$" $K/logs/openxr/hello-vk2-${KIT:-next}.service.log | tail -40
grep -iE "error|frame" $K/logs/openxr/hello-vk2-${KIT:-next}.client.log | tail -5
echo "== firefox webgl probe"
MOZ_LOG="WebGL:5" $K/webgl/run-webgl.sh probe-${KIT:-next} probe "" 90
cut -c1-800 $K/logs/webgl/probe-${KIT:-next}.txt
grep -iE "webgl|egl|glcontext" $K/logs/webgl/probe-${KIT:-next}.log | sort | uniq -c | sort -rn | head -15 | cut -c1-250
} > $O 2>&1
echo "PROBE ${KIT:-next} done"
