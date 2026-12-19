# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
set(name "command-v3dv-probe-${ARCH}")
set(dir "${ROOT}/${name}")
file(MAKE_DIRECTORY "${dir}")
file(READ "${ICD}" manifest)
string(JSON lib GET "${manifest}" ICD library_path)
file(COPY_FILE "${lib}" "${dir}/libvulkan_broadcom.so" ONLY_IF_DIFFERENT)
string(JSON manifest SET "${manifest}" ICD library_path "\"./libvulkan_broadcom.so\"")
file(WRITE "${dir}/command-broadcom.json" "${manifest}\n")
file(COPY "${SRC}/docs/license.rst" "${SRC}/licenses/" DESTINATION "${dir}/licenses")
file(COPY "${PROBE}" "${ORDER_PROBE}" DESTINATION "${dir}" USE_SOURCE_PERMISSIONS)
execute_process(COMMAND "${PROBE}" --shader OUTPUT_FILE "${ROOT}/address.comp" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GLSLANG}" -V --target-env vulkan1.2 "${ROOT}/address.comp" -o "${dir}/address.spv"
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${VALIDATOR}" --target-env vulkan1.2 "${dir}/address.spv" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PROBE}" --binding-shader OUTPUT_FILE "${ROOT}/binding.comp" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GLSLANG}" -V --target-env vulkan1.2 "${ROOT}/binding.comp" -o "${dir}/binding.spv"
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${VALIDATOR}" --target-env vulkan1.2 "${dir}/binding.spv" COMMAND_ERROR_IS_FATAL ANY)
file(WRITE "${dir}/SHA256SUMS" "")
foreach(file probe order-probe command-broadcom.json address.spv binding.spv libvulkan_broadcom.so)
  file(SHA256 "${dir}/${file}" digest)
  file(APPEND "${dir}/SHA256SUMS" "${digest}  ${file}\n")
endforeach()
file(WRITE "${dir}/README.txt" [=[Private V3D 7.1 test, Linux ARM64. Keep queued until explicit handback.
This driver-internal experiment defaults to a prepacked scene. The supplied
ICD has an incomplete KHR opt-in. Do not install it system-wide.
After handback and the agreed memory, display, ownership and device checks,
verify the archive hash and inspect dependencies first. Use this directory
as the working directory in a regular user session. One diagnostic only.

unset COMMAND_MESA_COMPUTE_AS COMMAND_MESA_ORDER COMMAND_ORDER_STATIC
sha256sum -c SHA256SUMS &&
  VK_DRIVER_FILES=./command-broadcom.json COMMAND_PRIVATE_PROBE=packed-address \
  COMMAND_MESA_RT_LOG=1 MESA_SHADER_CACHE_DISABLE=true timeout 15s ./probe --private-v3dv

Require a real V3D 7.1 device, backend=v3dv event=lower_ray_query, exit 0 and
V3DV_PACKED_PASS. Capture memory and display state after the check. A timeout,
allocation or display fault is a stop condition. No game or desktop changes.
Only after a clean packed result and a separate readiness check under the
same handback, the next isolated diagnostic uses real KHR builds and a
typed descriptor. This uses a 16 KiB application buffer plus driver memory.

sha256sum -c SHA256SUMS &&
  VK_DRIVER_FILES=./command-broadcom.json COMMAND_PRIVATE_PROBE=khr-binding \
  COMMAND_MESA_COMPUTE_AS=1 COMMAND_MESA_RT_LOG=1 MESA_SHADER_CACHE_DISABLE=true \
  timeout 15s ./probe --private-v3dv-khr

Require the same physical V3D driver, compute_as kind 0 and 2, query lowering,
exit 0 and V3DV_BINDING_PASS rays=8 hits=2 misses=6 masked_instance=1.
Apply the same stop conditions. No automatic continuation.
Only after both earlier stages pass and the operator has cleared memory and
display health again, the optional third diagnostic checks the 257-triangle
spatial sort. Its mapped buffer is 512 KiB. Driver allocations are additional.
This remains queued, with no automatic launch or installation.

sha256sum -c SHA256SUMS &&
  VK_DRIVER_FILES=./command-broadcom.json COMMAND_PRIVATE_PROBE=ordered-binding \
  COMMAND_MESA_ORDER=1 COMMAND_ORDER_COUNT=257 COMMAND_MESA_COMPUTE_AS=1 \
  COMMAND_MESA_RT_LOG=1 MESA_SHADER_CACHE_DISABLE=true timeout 15s ./order-probe --private-v3dv-khr

Require event=ordered primitives=257 dispatches=7, ORDER_PASS primitives=257,
V3DV_BINDING_PASS rays=8 hits=2 misses=6 masked_instance=1, and exit 0.
Check memory, display and driver logs before any further activity.
Mesa revision 4e819fcaa252b5de6d726d714fe49602a6001f6a.
]=])
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar czf "${name}.tar.gz" --format=gnutar "${name}"
                WORKING_DIRECTORY "${ROOT}" COMMAND_ERROR_IS_FATAL ANY)
