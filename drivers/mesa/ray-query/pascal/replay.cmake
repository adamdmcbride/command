# SPDX-License-Identifier: MIT
# A paired, short software replay. The Windows GPU test is --verify-540.
cmake_minimum_required(VERSION 3.22)
find_program(XVFB xvfb-run REQUIRED)
foreach(input "${POST}/VkLayer_command_pascal.json" "${POST}/libcommand_pascal.so"
              "${ROOT}/compare-pixels" "${ROOT}/cpu-icd.txt" "${Q2RTX}/q2rtx")
  if(NOT IS_ABSOLUTE "${input}" OR NOT EXISTS "${input}")
    message(FATAL_ERROR "Missing replay input ${input}")
  endif()
endforeach()
file(STRINGS "${ROOT}/cpu-icd.txt" icd LIMIT_COUNT 1)
file(READ "${icd}" json)
string(JSON lib GET "${json}" ICD library_path)
if(NOT IS_ABSOLUTE "${lib}" OR NOT lib MATCHES "libvulkan_lvp[.]so$")
  message(FATAL_ERROR "Expected a private CPU build")
endif()
file(SHA256 "${lib}" hash)
file(SHA256 "${POST}/libcommand_pascal.so" layer_hash)
string(RANDOM LENGTH 10 nonce)
set(run "${ROOT}/results/paired540-${nonce}")
message(STATUS "CPU replay results in ${run}")
set(ENV{VK_DRIVER_FILES} "${icd}")
set(ENV{VK_ICD_FILENAMES} "${icd}")
set(ENV{COMMAND_MESA_COMPUTE_AS} 1)
set(ENV{COMMAND_MESA_RT_LOG} 1)
set(ENV{LP_NUM_THREADS} 6)
set(ENV{SDL_VIDEODRIVER} x11)
set(ENV{SDL_AUDIODRIVER} dummy)
unset(ENV{VK_INSTANCE_LAYERS})
unset(ENV{COMMAND_PASCAL_PROFILE})
unset(ENV{COMMAND_PASCAL_LOG})
foreach(mode original candidate)
  set(work "${run}/${mode}")
  file(MAKE_DIRECTORY "${work}")
  file(CHMOD "${work}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  foreach(var HOME XDG_RUNTIME_DIR XDG_DATA_HOME XDG_CACHE_HOME XDG_CONFIG_HOME)
    set(ENV{${var}} "${work}")
  endforeach()
  if(mode STREQUAL "candidate")
    set(ENV{VK_LAYER_PATH} "${POST}")
    set(ENV{VK_INSTANCE_LAYERS} VK_LAYER_COMMAND_pascal)
    set(ENV{COMMAND_PASCAL_PROFILE} q2rtx-1.8.1)
    set(ENV{COMMAND_PASCAL_LOG} "${work}/layer.log")
  endif()
  execute_process(COMMAND "${XVFB}" -a -s "-screen 0 1366x768x24" "${Q2RTX}/q2rtx"
    +set vid_geometry 1280x720 +set vid_fullscreen 0 +set vid_vsync 0 +set s_enable 0
    +set ray_tracing_api pipeline +set viewsize 75 +set cl_maxfps 30 +set developer 1
    +set logfile 2 +set basedir "${Q2RTX}" +set vid_rtx 1 +set timedemo 1
    +demo q2demo1 +wait 12 +screenshot +wait 3 +quit
    WORKING_DIRECTORY "${Q2RTX}" TIMEOUT 400 OUTPUT_FILE "${work}/driver.log"
    ERROR_FILE "${work}/driver.log" COMMAND_ERROR_IS_FATAL ANY)
  file(READ "${work}/driver.log" log)
  file(READ "${work}/quake2rtx/baseq2/logs/console.log" console)
  string(APPEND log "\n${console}")
  foreach(check "Picked physical device 0: llvmpipe" "Using VK_KHR_ray_tracing_pipeline"
          "loading demo2" "15 frames, " "event=trace_rays n=1 size=480x540x2"
          "event=compute_as n=1 kind=0 count=[1-9]" "event=compute_as n=1 kind=2 count=[1-9]")
    if(NOT log MATCHES "${check}" OR log MATCHES "Device lost|event=(blas|tlas) ")
      message(FATAL_ERROR "Unexpected ${mode} replay, expected ${check}")
    endif()
  endforeach()
  set(${mode} "${work}/quake2rtx/baseq2/screenshots/quake000.png")
  file(SHA256 "${${mode}}" ${mode}_hash)
endforeach()
file(READ "${work}/layer.log" log)
foreach(kernel asvgf_taau asvgf_temporal asvgf_atrous asvgf_gradient_atrous asvgf_gradient_img
               asvgf_lf bloom_blur bloom_composite bloom_downscale checkerboard_interleave
               tone_mapping_apply tone_mapping_histogram)
  if(NOT log MATCHES "post_kernel=${kernel}\n")
    message(FATAL_ERROR "Missing kernel ${kernel}")
  endif()
endforeach()
if(log MATCHES "_error=" OR NOT log MATCHES "first_vkCmdTraceRaysKHR=480x540x2" OR
   NOT log MATCHES "post_dispatches=375\n" OR NOT log MATCHES "traces=75 shadows=0 ")
  message(FATAL_ERROR "Incomplete post-processing replay")
endif()
execute_process(COMMAND "${ROOT}/compare-pixels" "${original}" "${candidate}"
                OUTPUT_VARIABLE diff RESULT_VARIABLE code)
file(WRITE "${run}/result.txt" "driver=${hash}\nlayer=${layer_hash}\noriginal=${original_hash}\ncandidate=${candidate_hash}\n${diff}")
message(STATUS "${diff}")
# Limit this tolerance to the pinned early demo frame on llvmpipe.
if(NOT diff MATCHES "size=1280x720 pixels=921600 changed=([0-9]+) " OR
   CMAKE_MATCH_1 GREATER 64 OR NOT diff MATCHES "max_channel_delta=[01] " OR
   NOT code MATCHES "^[01]$")
  message(FATAL_ERROR "Unexpected replay difference")
endif()
message(STATUS "CPU_REPLAY_PASS frames=15 traces=75 post_dispatches=375")
