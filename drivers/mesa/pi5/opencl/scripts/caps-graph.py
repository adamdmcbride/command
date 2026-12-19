#!/usr/bin/env python3
# caps-<kit>.json (clcaps output) -> caps-<kit>.graph for the adaptive graph
# (GRAPH_CAPS_FORMAT.md, claude/pi5-driver-source ecae337). One machine line, api=vulkan (the
# graph's API), OpenCL tokens prefixed cl_. No job uses OpenCL yet, so no sample or fail lines.
#  - cl_local_mem_<N>k (16, 32, 64) and cl_workgroup_<N> (64 ... 1024) are cumulative ladders
#    taken from the device query in the JSON.
#  - Every other token is given on the command line, only after its CL CTS part passed on this
#    kit (cl_compute: CTS basic, API and compute-info groups). Names approved 2026-12-19.
#   caps-graph.py caps-kit-s35.json WxH [token ...] > caps-kit-s35.graph
import json, sys
APPROVED = {"cl_compute", "cl_images", "cl_storage_images", "cl_image_mipmaps", "cl_subgroups",
            "cl_int64_atomics", "cl_gl_sharing", "cl_external_memory_vk", "cl_command_buffer",
            "cl_spirv_1_6", "cl_float64", "cl_float16", "cl_sycl", "cl_usm_device", "cl_usm_shared",
            "cl_openvx", "cl_openvx_nn"}
j = json.load(open(sys.argv[1]))
res = sys.argv[2]
toks = set(sys.argv[3:])
for t in toks:
    assert t in APPROVED, "not an approved token: " + t
for n in (16, 32, 64):
    if j["local_mem_bytes"] >= n * 1024:
        toks.add("cl_local_mem_%dk" % n)
for n in (64, 128, 256, 512, 1024):
    if j["max_work_group_size"] >= n:
        toks.add("cl_workgroup_%d" % n)
key = "%s | rusticl %s | %s" % (j["device"], j["kit"], res)
print('machine key="%s" api=vulkan has=%s' % (key, ",".join(sorted(toks))))
