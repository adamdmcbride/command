# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
set(work "${ROOT}/results/readback")
file(MAKE_DIRECTORY "${work}")
set(ENV{VK_DRIVER_FILES} "${ICD}")
set(ENV{COMMAND_MESA_RT_LOG} 1)
unset(ENV{COMMAND_MESA_COMPUTE_AS})
execute_process(COMMAND "${PROBE}" --shader OUTPUT_FILE "${work}/test.comp" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GLSLANG}" -V --target-env vulkan1.2 "${work}/test.comp" -o "${work}/test.spv"
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${VALIDATOR}" --target-env vulkan1.2 "${work}/test.spv" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${PROBE}" "${work}/test.spv" readback OUTPUT_VARIABLE log ERROR_VARIABLE log
                TIMEOUT 40 RESULT_VARIABLE status)
file(WRITE "${work}/check.log" "${log}")
message(STATUS "${log}")
if(NOT status STREQUAL "0" OR log MATCHES "VUID-|Validation Error" OR
   NOT log MATCHES "QUERY_READBACK_PASS" OR NOT log MATCHES "event=query_groups n=1")
  message(FATAL_ERROR "Public ray query check failed")
endif()
