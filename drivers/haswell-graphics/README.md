# Haswell Graphics

An experimental C++17 library for shader compatibility on Intel Haswell. This is the first standalone part of the XeGfx research project. It works on SPIR-V modules in memory and can run without a GPU. The separate [timing directory](timing/README.md) includes source for an optional macOS kernel extension. The repository excludes Apple shaders, the Metal plug-in and the desktop compositor.

## Build and test

Use CMake 3.18 or later, a C++17 compiler, [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) and [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools) with the optimizer. The tested Vulkan SDK is 1.4.363.1 on macOS. Set VULKAN_SDK to the directory containing include and lib if the SDK is outside the default search paths.

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The fixtures are generated from source. They cover all 65,536 half bit patterns on the CPU, both operand orders, invalid and truncated modules, wraparound and rejection of unproven loops. No download occurs during configuration or tests.

## Use in a translator

Link the haswell_shader target and include [haswell/shader.hpp](include/haswell/shader.hpp). Use native-endian SPIR-V words. The current input limits are 262,144 words and an ID bound of 65,536. The module must validate for Vulkan 1.2.

1. Call `fold_half_infinity` before widening half-precision values. It recognizes a scalar half bit pattern for positive or negative infinity and emits `OpIsInf`. It removes dead operations and unused capabilities, then validates the result. Reject an invalid result. An unchanged result leaves the input intact. A later widening step must preserve the intended numeric behavior.
2. Call `prove_counted_loops` on the final validated fragment module. It recognizes one or two structured loops with unsigned 32-bit unit increments and literal bounds. Each accepted counter takes one to eight increments. The product limits visits to a loop body, including nested loops. A zero result gives no proof. The check rejects remaining cycles and leaves the module unchanged.
3. Keep the caller's checks for device features, buffer ranges, descriptors, synchronization and pipeline compatibility. Validate pixel output separately.

Read the [compatibility report](docs/compatibility.md) for measured results, known failures and the upstream translator probe. See [contributing](CONTRIBUTING.md) for fixture and review guidance.

## License

The original code and fixtures in this repository use the [BSD 2-Clause License](LICENSE). Dependencies and separate research components retain their own licenses.

On macOS, `bash tools/graphics_status.sh` compares the graphics registry with the Metal images visible in WindowServer. See the [provider checks](docs/compatibility.md#identifying-the-active-graphics-provider) for permissions and interpretation.

The [display timing component](timing/README.md) contains the explicit-display CoreVideo fix, XeGfx panel timing fallback and optional Lilu service.

The [shared surface example](presentation/README.md) checks IOSurface reuse across Core Animation updates.
