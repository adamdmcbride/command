# OpenCL on the Pi 5 GPU: every extension and optional feature

Inventory of 2026-12-19. Sources:
- **Reported**: the M5 shim run of the next-bundle build (build-gl2-egl, `probes/clext.c`). The shim proves reporting only, not values.
- **Khronos-defined**: every `cl_khr_*`/`cl_ext_*` macro in OpenCL-Headers main (87).
- **rusticl-known**: every `add_ext` in rusticl's core/device.rs.

Status words:
- **done**: reported.
- **doable**: can be made to work natively. Hardware first, otherwise GPU emulation; the order below is the work order.
- **impossible**: with the reason.

## Reported now (60 extensions)

**Base and compiler**
- cl_khr_byte_addressable_store
- cl_khr_create_command_queue
- cl_khr_extended_versioning
- cl_khr_il_program
- SPIR-V 1.0 to 1.6
- cl_khr_spirv_queries
- cl_khr_spirv_extended_debug_info
- cl_khr_spirv_linkonce_odr
- cl_khr_spirv_no_integer_wrap_decoration
- cl_khr_expect_assume
- cl_khr_extended_bit_ops
- cl_khr_integer_dot_product (4x8bit and 4x8bit_packed)
- cl_khr_kernel_clock (device, work-group and sub-group scope)
- cl_khr_suggested_local_work_size
- cl_khr_device_uuid
- cl_khr_priority_hints
- cl_khr_throttle_hints

**Types and atomics**
- cl_khr_fp16
- cl_khr_fp64 (soft-fp64, on by default)
- cl_khr_global_int32_base_atomics and cl_khr_global_int32_extended_atomics
- cl_khr_local_int32_base_atomics and cl_khr_local_int32_extended_atomics
- cl_khr_int64_base_atomics and cl_khr_int64_extended_atomics
- cl_ext_float_atomics (fp32 add and min/max, global and local)

**Subgroups and work-groups**
- cl_khr_subgroups
- cl_khr_subgroup_ballot
- cl_khr_subgroup_clustered_reduce
- cl_khr_subgroup_extended_types
- cl_khr_subgroup_non_uniform_arithmetic
- cl_khr_subgroup_non_uniform_vote
- cl_khr_subgroup_rotate
- cl_khr_subgroup_shuffle
- cl_khr_subgroup_shuffle_relative
- cl_khr_work_group_uniform_arithmetic

**Images**
- cl_khr_3d_image_writes
- cl_khr_depth_images
- cl_khr_srgb_image_writes
- cl_khr_image2d_from_buffer
- cl_khr_mipmap_image and cl_khr_mipmap_image_writes
- cl_ext_image_unorm_int_2_101010

**Memory**
- cl_ext_buffer_device_address
- cl_ext_immutable_memory_objects
- cl_arm_import_memory and cl_arm_import_memory_dma_buf
- cl_arm_shared_virtual_memory
- cl_khr_external_memory, with dma_buf and opaque_fd

**Command buffers**
- cl_khr_command_buffer
- cl_khr_command_buffer_mutable_dispatch

**Sync and interop**
- cl_khr_semaphore
- cl_khr_external_semaphore, with sync_fd and opaque_fd
- cl_khr_gl_sharing
- cl_khr_gl_event
- cl_khr_egl_event
- cl_khr_egl_image

**Platform**
- cl_khr_icd

**OpenCL C 3.0 features reported**
- __opencl_c_images, __opencl_c_read_write_images, __opencl_c_3d_image_writes
- __opencl_c_fp64, __opencl_c_int64
- __opencl_c_subgroups
- __opencl_c_generic_address_space
- __opencl_c_program_scope_global_variables
- __opencl_c_work_group_collective_functions
- __opencl_c_device_enqueue, __opencl_c_pipes
- __opencl_c_atomic_order_acq_rel, __opencl_c_atomic_order_seq_cst, __opencl_c_atomic_scope_device
- __opencl_c_integer_dot_product_input_4x8bit and _4x8bit_packed
- __opencl_c_kernel_clock_scope_device, _work_group and _sub_group
- __opencl_c_ext_fp32_global_atomic_add, __opencl_c_ext_fp32_local_atomic_add
- __opencl_c_ext_fp32_global_atomic_min_max, __opencl_c_ext_fp32_local_atomic_min_max
- __opencl_c_ext_image_unorm_int_2_101010

**Other queries**
- Coarse- and fine-grained buffer SVM (SVM 0x3).
- Non-uniform work-groups, pipes, device enqueue (0x3).
- 64 subgroups.
- FULL_PROFILE under the shim on the b1220 base, once GL's 0020 adds 16384-texel images. Needs the GPU to confirm.

## Doable, in work order

(`__opencl_c_fp16` was on the first draft. It is not an OpenCL C 3.0 feature macro: clang and the CTS do not define it, and half is covered by cl_khr_fp16.)

| # | Item | How (learned from) |
|---|------|--------------------|
| 1 | cl_ext_migrate_memobject | clEnqueueMigrateMemObjectEXT wraps the core clEnqueueMigrateMemObjects (PoCL has the same). |
| 3 | cl_khr_gl_depth_images | GL depth (and depth-stencil) textures share as CL_DEPTH / CL_DEPTH_STENCIL. Format mapping in rusticl gl.rs; depth images already work. |
| 4 | cl_ext_float_atomics fp16 and fp64 | atomic add/min/max on half and double, global and local. CAS loops: 32-bit CAS on the containing word for half, the existing 64-bit atomics for double (Mesa's nir_lower_atomics_to_cas-style, as cl_atomic_float.cpp does for fp32). |
| 5 | cl_khr_async_work_group_copy_fence, cl_khr_extended_async_copies | Fence: a work-group barrier/fence between copy groups. 2D2D/3D3D copies: libclc-style loops over the work-group (PoCL kernel library). |
| 6 | cl_khr_initialize_memory | Context property: zero local and private memory at kernel start (a NIR prologue; PoCL implements the same property). |
| 7 | cl_khr_terminate_context | clTerminateContextKHR. Queued work is dropped and later calls return CL_CONTEXT_TERMINATED_KHR. Jobs already on the GPU run to completion, because V3D has no job cancel (allowed by the spec text "may complete"). |
| 8 | cl_ext_image_requirements_info, then cl_ext_image_from_buffer | Report pitch/size/base alignment and max sizes per format. Extend image2d_from_buffer's copy-around path (cl_tex2d_buf.cpp) to 1D, 1D/2D arrays and 3D. |
| 9 | cl_ext_image_unsigned_10x6_12x4_14x2 | Formats in 16-bit containers with the data in the high bits (P010-style). TMU reads them as R16UI; the shader shifts on read and on write. |
| 10 | cl_intel_required_subgroup_size, cl_intel_subgroups | V3D's subgroup size is fixed at 16, so required size 16 is accepted. intel_subgroups needs SubgroupBufferBlockIOINTEL/ImageBlockIOINTEL, lowered to per-lane loads/stores (Mesa's vtn lowering for iris). Today rusticl only reports it behind RUSTICL_FEATURES=intel. |
| 11 | CL_FP_CORRECTLY_ROUNDED_DIVIDE_SQRT (fp32) | For -cl-fp32-correctly-rounded-divide-sqrt: Newton refinement plus a final exact-residual correction (as Mesa's lowering for drivers without exact division: nir_lower_fdiv / Intel's precise sqrt sequence). |
| 12 | cl_ext_cxx_for_opencl | clang already parses C++ for OpenCL 2021; rusticl must accept -cl-std=CLC++2021/CLC++1.0 and report CL_DEVICE_CXX_FOR_OPENCL_NUMERIC_VERSION_EXT (as PoCL does). |
| 13 | cl_khr_command_buffer_multi_device | One device, several queues: clRemapCommandBufferKHR copies the recorded commands to other queues of the same device. Builds on the lane's command buffer code. |
| 14 | cl_khr_subgroup_named_barrier | Named barriers for subsets of subgroups, emulated with local-memory counters and spin waits. Safe because V3D subgroups (QPU threads) make independent forward progress (the cap subgroup_independent_forward_progress). |
| 15 | cl_khr_unified_svm | Report only the SVM types V3D can honour: device and host-visible device allocations (device-placed SVM, write-combined on the CPU). Not system or coherent-atomic types. |
| 16 | cl_khr_spir | SPIR 1.2 is LLVM bitcode. rusticl already links LLVM: parse the bitcode and translate it to SPIR-V with the SPIRV-LLVM-Translator it already uses. |
| 17 | cl_khr_gl_msaa_sharing | GL multisample textures as image2d_msaa_t, read per sample. V3D's TMU fetches single samples (GL texelFetch on sampler2DMS works). Needs MSAA image types in rusticl and v3d's CL image path. |
| 18 | cl_ext_image_raw10_raw12 | Packed 10/12-bit camera formats, read only. Shader unpack from a buffer-backed image (no TMU format). |
| 19 | cl_khr_cooperative_matrix | Lower SPIR-V cooperative matrix ops to subgroup loops (Mesa's lowering for drivers without matrix hardware, as anv's brw_nir_lower_cmat does on its subgroup path). Large. Check whether the vk14 lane does VK_KHR_cooperative_matrix first, to share it. |
| 20 | cl_khr_icd_unloadable | CL_PLATFORM_UNLOADABLE_KHR. Needs rusticl to stop its worker threads and free its screens at the last release, so the loader can dlclose it. Report CL_FALSE until that is proven. |
| 21 | cl_khr_device_enqueue_local_arg_types | Needs a clang change (clang 19 accepts only `local void *` block arguments) and an LLVM rebuild of the deps. |
| 22 | cl_ext_device_fission / core sub-devices | V3D 7.1 has one core. A sub-device has to own a disjoint set of QPUs, and the CSD submit ioctl has no QPU mask. Possible only through a kernel change that programs the QPU reservation registers per job; needs the hw lane and the owner. |

## Impossible, with reasons

| Item | Reason |
|------|--------|
| cl_khr_d3d10_sharing, cl_khr_d3d11_sharing, cl_khr_dx9_media_sharing, cl_khr_external_memory_win32, cl_khr_external_semaphore_win32, cl_khr_external_semaphore_dx_fence | Direct3D and Win32 handles exist only on Windows. Command OS is Linux. |
| cl_khr_external_memory_android_hardware_buffer | AHardwareBuffer exists only on Android. |
| cl_khr_pci_bus_info | V3D is a platform device on the SoC bus, not on PCI, so there is no PCI domain/bus/device/function to report. |
| cles_khr_int64 | Embedded-profile extension; the device is FULL_PROFILE and has full int64. |
| cl_khr_select_fprounding_mode | Removed in OpenCL 1.1; clang has no pragma for it. |
| __opencl_c_atomic_scope_all_devices, fine-grained SVM atomics | V3D's L2T is not coherent with the CPU (no snooping, flushed only at job boundaries), so CPU and GPU cannot see each other's atomics while a kernel runs. |
| CL_DEVICE_SVM_FINE_GRAIN_SYSTEM | See STATUS "Fine-grained system SVM". With r29's userptr it is at most an opt-in mode with a cache-line rule, never a reported capability. |
