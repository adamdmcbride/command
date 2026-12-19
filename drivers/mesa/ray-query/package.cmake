# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
set(bundle "${ROOT}/command-rt-cpu-${ARCH}")
file(MAKE_DIRECTORY "${bundle}")
file(READ "${ICD}" manifest)
string(JSON lib GET "${manifest}" ICD library_path)
file(COPY_FILE "${lib}" "${bundle}/libvulkan_lvp.so" ONLY_IF_DIFFERENT)
string(JSON manifest SET "${manifest}" ICD library_path "\"./libvulkan_lvp.so\"")
file(WRITE "${bundle}/lvp.json" "${manifest}\n")
file(COPY "${LAUNCHER}" DESTINATION "${bundle}" USE_SOURCE_PERMISSIONS)
file(COPY "${SRC}/docs/license.rst" "${SRC}/licenses/" DESTINATION "${bundle}/licenses")
file(WRITE "${bundle}/README.txt" "Private Command Mesa CPU Vulkan test build for local testing.\nLinux ${ARCH} with LLVM 19, X11 and the Vulkan loader.\nRun ./command-rt-cpu game [args...] to select Lavapipe in a single process.\nSet COMMAND_MESA_RT_LOG=1 for dispatch diagnostics. No GPU acceleration.\nMesa source 4e819fcaa252b5de6d726d714fe49602a6001f6a, Command OS components/mesa/ray-query.\n")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar czf "${bundle}.tar.gz" --format=gnutar
                "command-rt-cpu-${ARCH}" WORKING_DIRECTORY "${ROOT}" COMMAND_ERROR_IS_FATAL ANY)
