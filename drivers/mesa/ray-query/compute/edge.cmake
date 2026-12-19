# SPDX-License-Identifier: MIT
execute_process(COMMAND "${EMIT}" OUTPUT_FILE edge.comp COMMAND_ERROR_IS_FATAL ANY)
set(headers "")
foreach(test GRAZING ATTRIBUTES ADDRESS QUERY_ARRAY SHARED_EDGE)
  string(TOLOWER "${test}" name)
  execute_process(COMMAND "${GLSLANG}" -V --target-env vulkan1.2 -D${test} edge.comp -o "${name}.edge.spv"
                  COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${VALIDATE}" --target-env vulkan1.2 "${name}.edge.spv" COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${GLSLANG}" -V --target-env vulkan1.2 -D${test} edge.comp --vn "${name}Shader" -o "${name}.edge.inc"
                  COMMAND_ERROR_IS_FATAL ANY)
  file(READ "${name}.edge.inc" header)
  string(APPEND headers "${header}\n")
endforeach()
file(WRITE edge.inc "${headers}")
