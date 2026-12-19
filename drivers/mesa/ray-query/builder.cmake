# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
execute_process(COMMAND "${EMIT}" OUTPUT_FILE build.comp COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GLSLANG}" --target-env vulkan1.2 -V build.comp -o build.spv COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${VALIDATOR}" --target-env vulkan1.2 build.spv COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GLSLANG}" --target-env vulkan1.2 -V build.comp --vn command_bvh_spv -o "${HEADER}.tmp"
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${ORDER}" OUTPUT_FILE order.comp COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GLSLANG}" --target-env vulkan1.2 -V order.comp -o order.spv COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${VALIDATOR}" --target-env vulkan1.2 order.spv COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GLSLANG}" --target-env vulkan1.2 -V order.comp --vn command_order_spv -o "${ORDER_HEADER}.tmp"
                COMMAND_ERROR_IS_FATAL ANY)
file(RENAME "${ORDER_HEADER}.tmp" "${ORDER_HEADER}")
file(APPEND "${HEADER}.tmp" "\n#define COMMAND_MESA_ORDER_KERNEL 1\n")
file(RENAME "${HEADER}.tmp" "${HEADER}")
