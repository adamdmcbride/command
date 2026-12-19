# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
execute_process(COMMAND "${EMIT}" OUTPUT_FILE service.comp COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${GLSLANG}" -V --target-env vulkan1.2 -DRELAY service.comp -o service-native.spv
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${TRANSLATE}" service-native.spv service.spv COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${VALIDATE}" --target-env vulkan1.2 service.spv COMMAND_ERROR_IS_FATAL ANY)
