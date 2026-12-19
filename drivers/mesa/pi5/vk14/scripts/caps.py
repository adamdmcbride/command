#!/usr/bin/env python3
"""Capability file for the adaptive graph (GRAPH_CAPS_FORMAT.md, owner R-0681/R-0683) from a
vkdump taken on the GPU and the kit's dEQP evidence.

  caps.py VKDUMP.json KIT OUTDIR [--size WxH] [--deqp deqp-summary.json] [--measured FILE.json]

Writes OUTDIR/caps-KIT.graph (one machine line; sample/fail lines only for real graph jobs) and
OUTDIR/caps-KIT.json (API version, extensions, features, renderer limits, evidence, measured costs,
and driver_limits: everything that would take Godot 4.8 off its single clustered path or make the
graph drop a pass; each one is a driver limit to remove).

Rules (format section 3a): core API requirements and limits come straight from the vkdump
(compute, storage_images, sampled_images_N, workgroup_N, render_size_N, msaa_Nx). A feature token
goes on only when the driver reports it AND every dEQP list named for it in reported() is clean on
this kit (deqp-summary.json from scripts/caps-deqp.sh). Reported but unproven tokens stay in the JSON.
"""
import json
import sys

VK11, VK12, VK13 = 'VkPhysicalDeviceVulkan11Features', 'VkPhysicalDeviceVulkan12Features', 'VkPhysicalDeviceVulkan13Features'
FRAG, COMP = 0x10, 0x20
SG = {'vote': 0x2, 'arithmetic': 0x4, 'ballot': 0x8}


def feat(d, struct, name):
    return bool(d['features'].get(struct, {}).get(name))


def prop(d, struct, name, default=None):
    return d['properties'].get(struct, {}).get(name, default)


def reported(d):
    """token -> (driver reports it, the dEQP lists that must be clean)."""
    F = d['features']['VkPhysicalDeviceFeatures']
    exts = set(d['deviceExtensions'])
    st = prop(d, 'VkPhysicalDeviceSubgroupProperties', 'supportedStages', 0) or \
        prop(d, 'VkPhysicalDeviceVulkan11Properties', 'subgroupSupportedStages', 0)
    ops = prop(d, 'VkPhysicalDeviceSubgroupProperties', 'supportedOperations', 0) or \
        prop(d, 'VkPhysicalDeviceVulkan11Properties', 'subgroupSupportedOperations', 0)
    dres = prop(d, 'VkPhysicalDeviceDepthStencilResolveProperties', 'supportedDepthResolveModes', 0) or \
        prop(d, 'VkPhysicalDeviceVulkan12Properties', 'supportedDepthResolveModes', 0)
    r32 = d['formats'].get('VK_FORMAT_R32_UINT', {}).get('optimalTilingFeatures', 0)
    ev = {
        'float16': (feat(d, VK12, 'shaderFloat16') and bool(F.get('shaderInt16')) and feat(d, VK11, 'storageBuffer16BitAccess'), ['f16']),
        'timeline_semaphore': (feat(d, VK12, 'timelineSemaphore'), ['tsem']),
        'descriptor_indexing': (feat(d, VK12, 'descriptorIndexing'), ['descidx']),
        'buffer_device_address': (feat(d, VK12, 'bufferDeviceAddress'), ['bda']),
        'image_atomics_32': (bool(r32 & 0x400), ['imgatom']),  # STORAGE_IMAGE_ATOMIC on R32_UINT
        'vulkan_memory_model': (feat(d, VK12, 'vulkanMemoryModel') and feat(d, VK12, 'vulkanMemoryModelDeviceScope'), ['vmm']),
        'vertex_pipeline_stores': (bool(F.get('vertexPipelineStoresAndAtomics')), ['vps']),
        'shader_clock': (feat(d, 'VkPhysicalDeviceShaderClockFeaturesKHR', 'shaderDeviceClock'), ['clock']),
        'depth_resolve': (bool(dres & 1), ['dres']),
        'multiview': (feat(d, VK11, 'multiview'), ['mview']),
        'float64': (bool(F.get('shaderFloat64')), ['f64']),
        'int64': (bool(F.get('shaderInt64')), ['i64']),
        'geometry_shader': (bool(F.get('geometryShader')), ['geom']),
        'tessellation': (bool(F.get('tessellationShader')), ['tess']),
        'multi_draw_indirect': (bool(F.get('multiDrawIndirect')), ['mdi']),
        'draw_indirect_count': (feat(d, VK12, 'drawIndirectCount'), ['drawcount']),
        'dynamic_rendering': (feat(d, VK13, 'dynamicRendering'), ['dynr']),
        'tex_bc': (bool(F.get('textureCompressionBC')), ['bc']),
        'tex_etc2': (bool(F.get('textureCompressionETC2')), ['etc2']),
        'tex_astc': (bool(F.get('textureCompressionASTC_LDR')), ['astc']),
        'ray_query': ('VK_KHR_ray_query' in exts and 'VK_KHR_acceleration_structure' in exts, ['rq']),
        'ray_tracing_pipeline': ('VK_KHR_ray_tracing_pipeline' in exts, ['rt']),
        'fragment_shading_rate': (feat(d, 'VkPhysicalDeviceFragmentShadingRateFeaturesKHR', 'pipelineFragmentShadingRate'), ['fsr']),
        'shading_rate_attachment': (feat(d, 'VkPhysicalDeviceFragmentShadingRateFeaturesKHR', 'attachmentFragmentShadingRate'), ['fsr']),
    }
    for name, bit in SG.items():
        short = 'sg' + name[0]
        ev[f'subgroup_{name}'] = (bool(st & COMP) and bool(ops & bit), [short])
        ev[f'subgroup_{name}_fragment'] = (bool(st & FRAG) and bool(ops & bit), [short + 'f'])
    return ev


def core_tokens(d):
    L = d['properties']['VkPhysicalDeviceProperties']['limits']
    F = d['features']['VkPhysicalDeviceFeatures']
    t = []
    qf = d.get('queueFamilies', [])
    if not qf or any((q.get('VkQueueFamilyProperties', q).get('queueFlags', 0) & 2) for q in qf):
        t.append('compute')
    if L['maxPerStageDescriptorStorageImages'] > 0 and F.get('fragmentStoresAndAtomics'):
        t.append('storage_images')
    t += [f'sampled_images_{n}' for n in (16, 32, 48, 64, 128) if L['maxPerStageDescriptorSampledImages'] >= n]
    inv = min(L['maxComputeWorkGroupInvocations'], L['maxComputeWorkGroupSize'][0])
    t += [f'workgroup_{n}' for n in (128, 256, 512, 1024) if inv >= n]
    rs = min(L.get('maxFramebufferWidth', 0), L.get('maxFramebufferHeight', 0), L['maxImageDimension2D'])
    t += [f'render_size_{n}' for n in (4096, 7680) if rs >= n]
    s = L['framebufferColorSampleCounts'] & L['framebufferDepthSampleCounts']
    t += [f'msaa_{n}x' for n in (2, 4, 8) if s & n]
    return t


def driver_limits(d, core):
    """Everything that takes Godot 4.8 off its clustered path, or makes the graph drop a pass."""
    L = d['properties']['VkPhysicalDeviceProperties']['limits']
    F = d['features']['VkPhysicalDeviceFeatures']
    s = L['framebufferColorSampleCounts'] & L['framebufferDepthSampleCounts']
    out = []

    def lim(ok, what, why):
        if not ok:
            out.append({'limit': what, 'why': why})
    n = L['maxPerStageDescriptorSampledImages']
    lim(n >= 48, 'sampled_images_48', f'{n} < 48: Godot falls back off the clustered path')
    lim(n >= (1 << 20), 'descriptor_indexing_default_0034', f'{n}: patch 0034 limits (1<<20) not in effect')
    lim('workgroup_256' in core, 'workgroup_256', 'Godot sort.glsl uses 256 invocations')
    lim(s & 2, 'msaa_2x', f'framebuffer sample counts 0x{s:x}')
    lim(s & 8, 'msaa_8x', f'framebuffer sample counts 0x{s:x}')
    lim(bool(F.get('tessellationShader')), 'tessellation', 'tessellationShader false (V3D 7.1 has hardware tessellation)')
    rep = reported(d)
    for tok in ('ray_query', 'ray_tracing_pipeline', 'shading_rate_attachment', 'fragment_shading_rate'):
        lim(rep[tok][0], tok, 'not exposed by default')
    for tok in ('subgroup_vote_fragment', 'subgroup_arithmetic_fragment', 'subgroup_ballot_fragment', 'float16',
                'vulkan_memory_model', 'buffer_device_address', 'multiview', 'depth_resolve', 'shader_clock',
                'vertex_pipeline_stores', 'image_atomics_32'):
        lim(rep[tok][0], tok, 'not reported')
    return out


def main(argv):
    if len(argv) < 4:
        print(__doc__)
        return 2
    d = json.load(open(argv[1]))
    kit, outdir = argv[2], argv[3]

    def opt(k):
        return argv[argv.index(k) + 1] if k in argv else None
    size = opt('--size') or '1920x1080'
    deqp = json.load(open(opt('--deqp'))) if opt('--deqp') else {}
    measured = json.load(open(opt('--measured'))) if opt('--measured') else {}

    P = d['properties']['VkPhysicalDeviceProperties']
    L = P['limits']
    core = core_tokens(d)
    proven, unproven = [], {}
    for tok, (ok, lists) in sorted(reported(d).items()):
        if not ok:
            continue
        missing = [l for l in lists if not deqp.get(l, {}).get('clean')]
        if missing:
            unproven[tok] = {l: deqp.get(l, 'not run') for l in missing}
        else:
            proven.append(tok)
    tokens = core + proven
    device = P['deviceName']
    driver = prop(d, 'VkPhysicalDeviceDriverProperties', 'driverInfo', '') or ''
    key = f'{device} | v3dv {driver} kit {kit} | {size}'.replace('"', "'")
    lines = [f'machine key="{key}" api=vulkan has={",".join(tokens)}']
    open(f'{outdir}/caps-{kit}.graph', 'w').write('\n'.join(lines) + '\n')

    limits = {k: L[k] for k in (
        'maxImageDimension2D', 'maxFramebufferWidth', 'maxFramebufferHeight',
        'maxPerStageDescriptorSampledImages', 'maxPerStageDescriptorSamplers',
        'maxPerStageDescriptorStorageBuffers', 'maxPerStageDescriptorUniformBuffers',
        'maxPerStageDescriptorStorageImages', 'maxPerStageResources', 'maxBoundDescriptorSets',
        'maxPushConstantsSize', 'maxUniformBufferRange', 'maxStorageBufferRange',
        'maxComputeSharedMemorySize', 'maxComputeWorkGroupInvocations', 'maxComputeWorkGroupSize',
        'maxComputeWorkGroupCount', 'maxVertexOutputComponents', 'maxFragmentInputComponents',
        'maxColorAttachments', 'framebufferColorSampleCounts', 'framebufferDepthSampleCounts',
        'maxViewportDimensions', 'maxSamplerAnisotropy', 'timestampPeriod') if k in L}
    out = {
        'kit': kit, 'device': device, 'driver': driver, 'apiVersion': d.get('apiVersionString'),
        'machineKey': key, 'has': tokens, 'reported_not_proven': unproven,
        'driver_limits': driver_limits(d, core),
        'limits': limits,
        'subgroup': {'size': prop(d, 'VkPhysicalDeviceVulkan11Properties', 'subgroupSize') or
                     prop(d, 'VkPhysicalDeviceSubgroupProperties', 'subgroupSize'),
                     'stages': prop(d, 'VkPhysicalDeviceVulkan11Properties', 'subgroupSupportedStages'),
                     'operations': prop(d, 'VkPhysicalDeviceVulkan11Properties', 'subgroupSupportedOperations')},
        'deqp': deqp,
        'extensions': sorted(d['deviceExtensions']),
        'features': {s: sorted(k for k, v in f.items() if v is True) for s, f in d['features'].items()},
        'measured': measured,
    }
    json.dump(out, open(f'{outdir}/caps-{kit}.json', 'w'), indent=1, sort_keys=True)
    print('\n'.join(lines))
    print('reported, not proven:', ' '.join(sorted(unproven)) or '-')
    print('driver limits:', ' '.join(x['limit'] for x in out['driver_limits']) or '-')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
