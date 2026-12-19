# Shared rusticl/NIR fixes (generic, any rusticl driver)

Standalone patches against Mesa 5040b58efe (they also apply to the opencl lane base 350f069).
Apply with `patch -p1` from the Mesa source root. All are also part of `../patches/opencl.patch`.

- `clc-int-convert-rounding.patch` (src/compiler/clc/clc_helpers.cpp): integer-to-integer
  `convert_<T>[_sat]_<rte|rtz|rtp|rtn>(<int T>)` calls are renamed to the plain names before
  llvm-spirv runs. libclc leaves conversions to the translator on SPIR-V targets, and the
  translator only maps the names without a rounding mode, so these stayed unresolved
  ("Unresolved external reference to _Z22convert_uchar4_sat_rteDv4_c") and every CTS
  conversions int->int rounding case failed to build. Rounding has no effect on integer sources.
- `vtn-byval-pointer-width.patch` (src/compiler/spirv/vtn_cfg.c): a `FuncParamAttr ByVal`
  pointer parameter of a called function gets a function-local copy; its pointer had the
  shader's function_temp width (32 bits on V3D) while the SPIR-V type is Physical64, so the
  next OpBitcast failed ("must have the same total number of bits"). The copy's pointer is now
  converted to the parameter type's width. Seen with AdaptiveCpp SSCP modules (spirv64) on a
  32-bit device; 64-bit devices already match.
- `rusticl-spirv64-on-32bit.patch` (rusticl spirv.rs/device.rs/program.rs/kernel.rs,
  rusticl_nir.c/h; new src/compiler/nir/nir_narrow_global_addresses.cpp): Physical64 SPIR-V on
  a 32-bit-address device. rusticl takes the pointer width per build from OpMemoryModel instead
  of the device: address formats, libclc variant, pointer/size_t kernel inputs. When the module
  is wider than the device it calls `nir_narrow_global_addresses`: 64-bit pointers and struct
  layouts stay (matching the host) and each global access address is narrowed to 32 bits.
  Without it, vtn asserts (debug builds) or the backend fails on mismatched widths (release).
  Built from the upstream copies of the touched files; compiled and run as part of the opencl
  lane tree (the lane's own program-scope-global and device-enqueue sites are covered there too).
- `nir-explicit-io-flat-shared.patch` (src/compiler/nir/nir_lower_explicit_io.c): shared-memory
  loads, stores and atomics lowered with a global address format (flat generic addressing, as
  rusticl does for the generic address space on flat devices) now become global ops. The code
  asserted an offset format and emitted load_shared with a flat address, which only worked in
  release builds because a later pass rewrote it. Found by the asserts-on build (kit-s35a).

Tests: `../probes/byval/` (byval.c + mkspv.py-generated Physical64/32 modules, want 26 5 7;
nobyval64 is the same kernel without ByVal; spvtry.cpp builds modules and compiles every kernel) (byval.c + mkspv.py-generated Physical64/32 modules, want 26 5 7) and
`../probes/cvsat.cl`.
