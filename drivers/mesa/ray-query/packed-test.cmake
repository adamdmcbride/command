# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
set(work "${ROOT}/command-v3dv-probe-${ARCH}")
set(ENV{VK_DRIVER_FILES} "${ICD}")
set(ENV{MESA_SHADER_CACHE_DISABLE} true)
set(ENV{COMMAND_MESA_RT_LOG} 1)
unset(ENV{COMMAND_MESA_COMPUTE_AS})
function(run label expected)
  execute_process(COMMAND "${work}/probe" ${ARGN} WORKING_DIRECTORY "${work}"
                  OUTPUT_VARIABLE log ERROR_VARIABLE log TIMEOUT 30 RESULT_VARIABLE status)
  file(WRITE "${ROOT}/results/packed-${label}.log" "${log}")
  message(STATUS "${log}")
  if(NOT status STREQUAL expected OR log MATCHES "VUID-|Validation Error")
    message(FATAL_ERROR "Unexpected ${label} exit ${status}")
  endif()
  set(result "${log}" PARENT_SCOPE)
endfunction()
file(MAKE_DIRECTORY "${ROOT}/results")
run(control 0 address.spv packed)
if(NOT result MATCHES "CPU_PACKED_PASS rays=8 hits=2 misses=6 masked_instance=1 buffer=8192"
   OR NOT result MATCHES "event=query_groups n=1" OR result MATCHES "event=(blas|tlas)")
  message(FATAL_ERROR "CPU packed-scene traversal failed")
endif()

set(ENV{VK_DRIVER_FILES} "./command-broadcom.json")
set(ENV{LD_PRELOAD} "${MESA}/src/broadcom/drm-shim/libv3d_noop_drm_shim.so")
set(ENV{V3D_GPU_ID} 71)
set(ENV{MESA_LOADER_DRIVER_OVERRIDE} v3d)
set(ENV{XDG_RUNTIME_DIR} "${work}")
set(ENV{COMMAND_PRIVATE_PROBE} packed-address)
run(guard 2 --private-v3dv)
if(NOT result MATCHES "no DRM shim or preload allowed" OR result MATCHES "PASS")
  message(FATAL_ERROR "Emulator reached board mode")
endif()
run(compile 0 address.spv)
if(NOT result MATCHES "backend=v3dv event=lower_ray_query" OR
   NOT result MATCHES "V3DV_COMPILE_ONLY public_rt=off submissions=0" OR result MATCHES "PACKED_PASS")
  message(FATAL_ERROR "Relocated V3DV compile or guard check failed")
endif()

set(ENV{COMMAND_PRIVATE_PROBE} khr-binding)
set(ENV{COMMAND_MESA_COMPUTE_AS} 1)
run(native-guard 2 --private-v3dv-khr)
if(NOT result MATCHES "no DRM shim or preload allowed" OR result MATCHES "PASS")
  message(FATAL_ERROR "Emulator reached the native hardware probe")
endif()
run(native-record 0 binding.spv binding)
if(NOT result MATCHES "backend=v3dv event=lower_ray_query" OR
   NOT result MATCHES "event=compute_as n=1 kind=0 count=2" OR
   NOT result MATCHES "event=compute_as n=1 kind=2 count=3" OR
   NOT result MATCHES "NATIVE_RECORD_ONLY blas=1 tlas=1 descriptor=KHR submissions=0" OR
   result MATCHES "BINDING_PASS")
  message(FATAL_ERROR "Relocated V3DV command recording failed")
endif()
