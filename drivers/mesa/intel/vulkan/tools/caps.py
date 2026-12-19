#!/usr/bin/env python3
"""caps.py: capability file for the adaptive render graph (R-0681/R-0683).

  caps.py KIT VKDUMP_DEVICE_JSON CTS_SUMMARY [COSTS_JSON] > caps-KIT.json
  caps.py --graph KIT VKDUMP_DEVICE_JSON CTS_SUMMARY [COSTS_JSON] > caps-KIT.graph

--graph writes the graph's own line format (Command-OS components/mesa/pi5/
GRAPH_CAPS_FORMAT.md): one machine line with has= tokens, then sample and fail
lines.  Only tokens already used by the graph are written; new ones are listed
in PROPOSED_TOKENS and go to the coordinator first.  COSTS_JSON entries for the
graph are {"job": .., "impl": .., "gpu": ms, "noise": ms}.

Inputs are files from a run on the real Iris: the device vkdump taken inside the
GPU lock (bin/run-inner.sh) and the chain's cts-summary.txt. COSTS_JSON, if given,
holds measured costs ({"name": {"ms": .., "what": ..}}); without one the file
says that nothing was measured.  Everything reported is what the driver reports:
nothing is filled in by hand.

graph_fallbacks lists every reported limit or missing feature that would make a
renderer drop a pass or take a fallback on this GPU; each is a driver limit to
remove (or to prove impossible).
"""
import json
import re
import sys

# Limits a renderer sizes passes by.
LIMITS = [
    "maxImageDimension2D", "maxImageDimension3D", "maxImageArrayLayers",
    "maxPushConstantsSize", "maxBoundDescriptorSets", "maxPerStageDescriptorSamplers",
    "maxPerStageDescriptorSampledImages", "maxPerStageDescriptorStorageImages",
    "maxPerStageDescriptorStorageBuffers", "maxPerStageResources",
    "maxDescriptorSetSampledImages", "maxStorageBufferRange", "maxUniformBufferRange",
    "maxComputeSharedMemorySize", "maxComputeWorkGroupInvocations", "maxComputeWorkGroupSize",
    "maxComputeWorkGroupCount", "maxColorAttachments", "maxFramebufferWidth",
    "maxFramebufferHeight", "framebufferColorSampleCounts", "maxSamplerAnisotropy",
    "maxDrawIndirectCount", "maxViewports", "timestampPeriod", "maxTessellationGenerationLevel",
    "maxGeometryOutputVertices", "subPixelPrecisionBits", "maxSamplerLodBias",
]

# Features whose absence makes a modern renderer drop or replace a pass.
WANTED_FEATURES = {
    "VkPhysicalDeviceRayTracingPipelineFeaturesKHR.rayTracingPipeline": "RT pipeline passes (reflections, GI) fall back",
    "VkPhysicalDeviceRayQueryFeaturesKHR.rayQuery": "ray-query shadows/AO fall back",
    "VkPhysicalDeviceAccelerationStructureFeaturesKHR.accelerationStructure": "no BVH: every RT pass falls back",
    "VkPhysicalDeviceVulkan12Features.shaderFloat16": "fp16 math paths (upscaler, denoiser) run in fp32",
    "VkPhysicalDeviceVulkan12Features.shaderBufferInt64Atomics": "64-bit atomics (visibility buffer, packed depth+id) unavailable",
    "VkPhysicalDeviceVulkan12Features.descriptorIndexing": "bindless material tables unavailable",
    "VkPhysicalDeviceVulkan12Features.samplerFilterMinmax": "min/max depth pyramid (HiZ culling) needs a shader path",
    "VkPhysicalDeviceVulkan12Features.drawIndirectCount": "GPU-driven culling needs CPU counts",
    "VkPhysicalDeviceVulkan13Features.dynamicRendering": "dynamic rendering missing",
    "VkPhysicalDeviceVulkan13Features.synchronization2": "synchronization2 missing",
    "VkPhysicalDeviceMeshShaderFeaturesEXT.meshShader": "mesh-shader geometry path unavailable",
    "VkPhysicalDeviceMeshShaderFeaturesEXT.taskShader": "task-shader culling unavailable",
    "VkPhysicalDeviceFragmentShadingRateFeaturesKHR.attachmentFragmentShadingRate": "image-based VRS unavailable",
    "VkPhysicalDeviceFragmentShadingRateFeaturesKHR.pipelineFragmentShadingRate": "pipeline VRS unavailable",
    "VkPhysicalDeviceFeatures.shaderFloat64": "fp64 unavailable",
    "VkPhysicalDeviceFeatures.shaderInt64": "int64 unavailable",
    "VkPhysicalDeviceFeatures.geometryShader": "geometry shaders unavailable",
    "VkPhysicalDeviceFeatures.tessellationShader": "tessellation unavailable",
    "VkPhysicalDeviceFeatures.textureCompressionBC": "BC textures unavailable",
    "VkPhysicalDeviceFeatures.multiDrawIndirect": "multi-draw indirect unavailable",
    "VkPhysicalDeviceFeatures.fragmentStoresAndAtomics": "fragment stores unavailable",
    "VkPhysicalDeviceShaderAtomicFloatFeaturesEXT.shaderBufferFloat32AtomicAdd": "float atomics (splatting, histograms) need CAS loops",
    "VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT.fragmentShaderPixelInterlock": "OIT with interlock unavailable",
    "VkPhysicalDeviceCooperativeMatrixFeaturesKHR.cooperativeMatrix": "matrix units for AI upscaling unavailable",
}

WANTED_EXTENSIONS = {
    "VK_EXT_descriptor_buffer": "descriptor buffers unavailable",
    "VK_EXT_graphics_pipeline_library": "fast pipeline linking unavailable (stutter on new materials)",
    "VK_EXT_mesh_shader": "mesh shaders unavailable",
    "VK_EXT_conservative_rasterization": "conservative raster (voxel GI) unavailable",
    "VK_EXT_shader_stencil_export": "stencil export unavailable",
    "VK_KHR_fragment_shader_barycentric": "barycentrics (visibility buffer) unavailable",
    "VK_EXT_sampler_filter_minmax": "min/max reduction samplers unavailable",
    "VK_EXT_shader_image_atomic_int64": "64-bit image atomics unavailable",
    "VK_KHR_unified_image_layouts": "per-use image layouts needed",
}


def flat_features(feat):
    out = {}
    for struct, fields in feat.items():
        if isinstance(fields, dict):
            for k, v in fields.items():
                if isinstance(v, (int, bool)):
                    out[f"{struct}.{k}"] = bool(v)
    return out


def summary_lists(path):
    lists = {}
    for line in open(path, errors="replace"):
        m = re.match(r"^([\w.-]+): (.*)$", line.strip())
        if not m:
            continue
        name, rest = m.groups()
        counts = {k: int(v) for k, v in re.findall(r"CTS (\w+) (\d+)", rest)}
        bad = len(re.findall(r"\bBAD\b", rest))
        bad_n = re.search(r"bad=(\d+)", rest)
        if bad_n:
            bad = int(bad_n.group(1))
        crash = len(re.findall(r"\bCRASH\b", rest))
        if counts or bad or crash:
            lists[name] = {"counts": counts, "bad": bad, "crash": crash,
                           "clean": bad == 0 and crash == 0 and counts.get("Pass", 0) > 0}
    return lists


# Panel of the Command OS MacBook (MacBookPro11,1, 13" Retina).
PANEL = "2560x1600"

# Approved feature tokens (coordinator 2026-12-19).  A token is written only
# when the driver reports the feature AND the named CTS lists ran clean on the
# Iris for this kit (cts-summary list names).  Lists named here must cover the
# feature's dEQP-VK group, e.g. dEQP-VK.ray_query.* for ray_query.
EVIDENCE = {
    "float16": ("VkPhysicalDeviceVulkan12Features.shaderFloat16", ["f16"]),
    "timeline_semaphore": ("VkPhysicalDeviceVulkan12Features.timelineSemaphore", ["tsem"]),
    "descriptor_indexing": ("VkPhysicalDeviceVulkan12Features.descriptorIndexing", ["di"]),
    "ray_query": ("VkPhysicalDeviceRayQueryFeaturesKHR.rayQuery", ["rq-full"]),
    "ray_tracing_pipeline": ("VkPhysicalDeviceRayTracingPipelineFeaturesKHR.rayTracingPipeline", ["rtp-full"]),
    "float64": ("VkPhysicalDeviceFeatures.shaderFloat64", ["f64"]),
    "int64": ("VkPhysicalDeviceFeatures.shaderInt64", ["i64"]),
    "int64_atomics": ("VkPhysicalDeviceVulkan12Features.shaderBufferInt64Atomics", ["a64"]),
    "geometry_shader": ("VkPhysicalDeviceFeatures.geometryShader", ["geom"]),
    "tessellation": ("VkPhysicalDeviceFeatures.tessellationShader", ["tess"]),
    "multi_draw_indirect": ("VkPhysicalDeviceFeatures.multiDrawIndirect", ["mdi"]),
    "draw_indirect_count": ("VkPhysicalDeviceVulkan12Features.drawIndirectCount", ["dic"]),
    "dynamic_rendering": ("VkPhysicalDeviceVulkan13Features.dynamicRendering", ["dynr"]),
    "fragment_shading_rate": ("VkPhysicalDeviceFragmentShadingRateFeaturesKHR.pipelineFragmentShadingRate", ["fsr"]),
    "subgroup_arithmetic": (None, ["sga"]),
    "subgroup_ballot": (None, ["sgb"]),
    "tex_bc": ("VkPhysicalDeviceFeatures.textureCompressionBC", ["texbc"]),
    "video_decode_h264": ("ext:VK_KHR_video_decode_h264", ["vdec"]),
}


def graph_lines(kit, d, feats, lists, costs):
    props = d["properties"]["VkPhysicalDeviceProperties"]
    limits = props.get("limits", {})
    has = []
    if any(q.get("VkQueueFamilyProperties", {}).get("queueFlags", 0) & 2
           for q in d["queueFamilies"]):
        has.append("compute")
    for tok, (feat, need) in EVIDENCE.items():
        if feat and feat.startswith("ext:"):
            reported = feat[4:] in d["deviceExtensions"]
        else:
            reported = feat is None or feats.get(feat, False)
        if reported and need and all(lists.get(n, {}).get("clean") for n in need):
            has.append(tok)
    if limits.get("maxPerStageDescriptorStorageImages", 0) > 0 and \
       feats.get("VkPhysicalDeviceFeatures.fragmentStoresAndAtomics"):
        has.append("storage_images")
    n = limits.get("maxPerStageDescriptorSampledImages", 0)
    for t in (16, 32, 48, 64, 128, 256):
        if n >= t:
            has.append(f"sampled_images_{t}")
    dev = props.get("deviceName", "?").replace('"', "'")
    out = [f'machine key="{dev} | hasvk {kit} | {PANEL}" api=vulkan has={",".join(has)}']
    for c in costs.get("graph", []):
        line = f'sample {c["job"]} {c["impl"]} gpu={c["gpu"]}'
        if "noise" in c:
            line += f' noise={c["noise"]}'
        out.append(line)
    for c in costs.get("graph_fail", []):
        out.append(f'fail {c["job"]} {c["impl"]} why="{c["why"]}"')
    return out


def main():
    graph = len(sys.argv) > 1 and sys.argv[1] == "--graph"
    if graph:
        del sys.argv[1]
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    kit, dump_path, summary_path = sys.argv[1:4]
    costs = json.load(open(sys.argv[4])) if len(sys.argv) > 4 else {}
    if graph:
        d = json.load(open(dump_path))
        for line in graph_lines(kit, d, flat_features(d["features"]), summary_lists(summary_path), costs):
            print(line)
        return
    d = json.load(open(dump_path))
    props = d["properties"]["VkPhysicalDeviceProperties"]
    limits = props.get("limits", {})
    feats = flat_features(d["features"])
    exts = sorted(d["deviceExtensions"].keys())

    fallbacks = []
    for key, why in WANTED_FEATURES.items():
        if not feats.get(key, False):
            fallbacks.append({"missing_feature": key, "effect": why})
    for ext, why in WANTED_EXTENSIONS.items():
        if ext not in d["deviceExtensions"]:
            fallbacks.append({"missing_extension": ext, "effect": why})

    lists = summary_lists(summary_path)
    caps = {
        "kit": kit,
        "gpu": props.get("deviceName"),
        "pci": f"{props.get('vendorID', 0):04x}:{props.get('deviceID', 0):04x}",
        "driver": d["properties"].get("VkPhysicalDeviceDriverProperties", {}).get("driverInfo"),
        "apiVersion": d.get("apiVersionString"),
        "source": {"vkdump": dump_path, "cts_summary": summary_path,
                   "note": "vkdump taken on the real Iris inside the GPU lock"},
        "deviceExtensions": exts,
        "features_true": sorted(k for k, v in feats.items() if v),
        "limits": {k: limits[k] for k in LIMITS if k in limits},
        "ray_tracing": {k: v for k, v in d["properties"].items() if "RayTracing" in k or "AccelerationStructure" in k},
        "queueFamilies": d["queueFamilies"],
        "memoryHeaps": d["memoryHeaps"],
        "cts_on_iris": lists,
        "cts_clean_lists": sorted(n for n, l in lists.items() if l["clean"]),
        "cts_lists_with_failures": sorted(n for n, l in lists.items() if not l["clean"]),
        "measured_costs": costs or {"note": "none measured by this lane for this kit"},
        "graph_fallbacks": fallbacks,
    }
    json.dump(caps, sys.stdout, indent=1, sort_keys=False)
    print()


if __name__ == "__main__":
    main()
