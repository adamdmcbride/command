# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
project(command_mesa_ray_query LANGUAGES CXX)
include(CTest)
find_package(Vulkan REQUIRED)
find_program(MESON meson REQUIRED)
find_program(NINJA ninja REQUIRED)
find_program(PATCH patch REQUIRED)
find_program(GLSLANG glslangValidator REQUIRED)
find_program(VALIDATOR spirv-val REQUIRED)
set(ARCHIVE "${CMAKE_CURRENT_SOURCE_DIR}/../../../work/mesa27/deckard-mesa-4e819fca.tar.gz" CACHE FILEPATH "Valve Deckard source tarball")
set(JOBS 6 CACHE STRING "Mesa compile jobs")
option(WITH_NVK "Build the Linux NVIDIA compiler and simulator" ON)
option(WITH_V3DV "Build the Broadcom compiler and simulator" ON)
set(VKQUAKE "" CACHE PATH "vkQuake build with .comp.spv modules")
set(QUAKE_DATA "" CACHE FILEPATH "Quake shareware pak0.pak")
set(Q2RTX "" CACHE PATH "Quake II RTX directory with executable and baseq2 assets")
set(REFERENCE_ICD "" CACHE FILEPATH "Optional unmodified traversal Lavapipe development ICD")
set(pin 4e819fcaa252b5de6d726d714fe49602a6001f6a)
file(SHA256 "${ARCHIVE}" archive_hash)
if(NOT archive_hash STREQUAL "ace01e01ab90dffff26fe755256a8df9feb3b9d8a082be6d3e45565e72174f81")
  message(FATAL_ERROR "Unexpected Mesa source archive")
endif()
set(here "${CMAKE_CURRENT_SOURCE_DIR}")
set(out "${CMAKE_CURRENT_BINARY_DIR}")
set(inputs 0000-valve-arm-dbus.patch 0001-command-bvh.patch 0002-v3dv-ray-query.patch
    0003-nvk-ray-query.patch 0004-bounded-node-loads.patch 0005-compute-build.patch
    command_ray.cpp command_ray.h command_bvh.h command_bvh.cpp compute/order_steps.h compute/spatial.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${here}/command_bvh_shader.cpp")
file(SHA256 "${here}/command_bvh_shader.cpp" builder_hash)
set(fingerprint "${archive_hash}${builder_hash}")
foreach(input IN LISTS inputs)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${here}/${input}")
  file(SHA256 "${here}/${input}" part)
  string(APPEND fingerprint "${part}")
endforeach()
string(SHA256 key "${fingerprint}")
set(src "${out}/source-${key}/deckard-mesa-${pin}")
if(NOT EXISTS "${src}/.command-rt-ready")
  file(ARCHIVE_EXTRACT INPUT "${ARCHIVE}" DESTINATION "${out}/source-${key}")
  foreach(input IN LISTS inputs)
    if(input MATCHES "[.]patch$")
      execute_process(COMMAND "${PATCH}" --batch --fuzz=0 -p1 -i "${here}/${input}"
                      WORKING_DIRECTORY "${src}" COMMAND_ERROR_IS_FATAL ANY)
    else()
      configure_file("${input}" "${src}/src/gallium/frontends/lavapipe/${input}" COPYONLY)
    endif()
  endforeach()
  file(WRITE "${src}/.command-rt-ready" "${key}")
endif()
set(drivers swrast)
set(arch "${CMAKE_SYSTEM_PROCESSOR}")
set(lvp "src/gallium/targets/lavapipe")
set(targets ${lvp}/libvulkan_lvp.so ${lvp}/lvp_devenv_icd.${arch}.json)
if(WITH_V3DV)
  string(APPEND drivers ",broadcom")
  list(APPEND targets src/broadcom/drm-shim/libv3d_noop_drm_shim.so
       src/broadcom/vulkan/libvulkan_broadcom.so src/broadcom/vulkan/broadcom_devenv_icd.${arch}.json)
endif()
if(WITH_NVK)
  string(APPEND drivers ",nouveau")
  list(APPEND targets src/nouveau/drm-shim/libnouveau_noop_drm_shim.so
       src/nouveau/vulkan/libvulkan_nouveau.so src/nouveau/vulkan/nouveau_devenv_icd.${arch}.json)
endif()
set(mesa "${out}/mesa-${key}")
set(icd "${mesa}/${lvp}/lvp_devenv_icd.${arch}.json")
execute_process(COMMAND "${MESON}" setup --reconfigure "${mesa}" "${src}"
  -Dgallium-drivers=llvmpipe -Dvulkan-drivers=${drivers} -Dplatforms=x11
  -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dgles1=disabled -Dgles2=disabled
  -Dopengl=false -Dllvm=enabled -Dshared-llvm=enabled -Dvideo-codecs=
  -Dbuild-tests=false -Dbuildtype=release -Db_ndebug=true -Dtools=drm-shim
  COMMAND_ERROR_IS_FATAL ANY)
add_executable(emit-builder command_bvh_shader.cpp)
add_executable(emit-order compute/spatial.cpp)
set(order_header "${src}/src/gallium/frontends/lavapipe/command_order_spv.h")
target_compile_features(emit-builder PRIVATE cxx_std_17)
set(builder_header "${src}/src/gallium/frontends/lavapipe/command_bvh_spv.h")
add_custom_command(OUTPUT "${builder_header}" "${order_header}"
  COMMAND "${CMAKE_COMMAND}" -DEMIT=$<TARGET_FILE:emit-builder> -DORDER=$<TARGET_FILE:emit-order> -DORDER_HEADER=${order_header} -DHEADER=${builder_header}
    -DGLSLANG=${GLSLANG} -DVALIDATOR=${VALIDATOR} -P "${here}/builder.cmake"
  DEPENDS emit-builder emit-order "${here}/builder.cmake" VERBATIM)
add_custom_target(command-mesa ALL DEPENDS "${builder_header}" "${order_header}" COMMAND "${NINJA}" -j${JOBS} -C "${mesa}" ${targets}
                  USES_TERMINAL VERBATIM)
file(WRITE "${out}/cpu-icd.txt" "${icd}\n")
add_executable(probe probe.cpp query_readback.cpp)
target_compile_features(probe PRIVATE cxx_std_17)
target_link_libraries(probe PRIVATE Vulkan::Vulkan)
add_executable(order-probe probe.cpp query_readback.cpp)
target_compile_features(order-probe PRIVATE cxx_std_17)
target_compile_definitions(order-probe PRIVATE COMMAND_ORDER_TEST)
target_link_libraries(order-probe PRIVATE Vulkan::Vulkan)
add_executable(command-rt-cpu launch.cpp)
target_compile_features(command-rt-cpu PRIVATE cxx_std_17)
add_custom_target(cpu-package ALL
  COMMAND "${CMAKE_COMMAND}" -DROOT=${out} -DARCH=${arch} -DSRC=${src} -DICD=${icd}
          -DLAUNCHER=$<TARGET_FILE:command-rt-cpu> -P "${here}/package.cmake"
  DEPENDS command-rt-cpu command-mesa VERBATIM)
if(WITH_V3DV AND arch STREQUAL "aarch64")
  set(board_icd "${mesa}/src/broadcom/vulkan/broadcom_devenv_icd.${arch}.json")
  add_custom_target(pi-package ALL
    COMMAND "${CMAKE_COMMAND}" -DROOT=${out} -DARCH=${arch} -DSRC=${src} -DICD=${board_icd}
            -DPROBE=$<TARGET_FILE:probe> -DORDER_PROBE=$<TARGET_FILE:order-probe> -DGLSLANG=${GLSLANG} -DVALIDATOR=${VALIDATOR}
            -P "${here}/pi-package.cmake"
    DEPENDS probe order-probe command-mesa VERBATIM)
endif()
if(BUILD_TESTING)
  include(tests.cmake)
endif()
