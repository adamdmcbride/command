# Static uniform readback on Pi 5

Private source for operator review. The earlier j1 build f503a783 is
excluded from hardware use after separate dynamic descriptor tests
found missing allocations. This fixture covers only a single static
uniform binding and a single static storage binding. It cannot clear
dynamic arrays or update-after-bind. The corrected M5 comparison uses
the combined export below, applied by itself to Mesa 5040b58efe.

The compute shader assigns 16 independent uints per dispatch. One command
buffer and descriptor set are reused ten times. Each record selects an
input buffer in order 0101100101. Recording resumes only after the prior
fence and command buffer reset. Each submission ends with a compute-write
to host-read barrier. The buffers require coherent host-visible memory.
Each readback verifies 256 results and 16 untouched words on each side.
The fence wait is limited to three seconds. The process alarm is 45 seconds.

## Build and reproduce offline

Use a fresh ARM64 Linux scratch copy with the reviewed headers, GCC C++17,
Rust 2021 and Vulkan loader. The private M5 build used the Debian arm64
1.4.309.0-1 Vulkan development package and libvulkan1. Generate the header
inside the scratch copy. Keep reference, trace and device distinct.

```sh
set -eu
glslangValidator -V --target-env vulkan1.1 -o uniform.spv uniform.comp
glslangValidator -V --target-env vulkan1.1 --vn shader -o shader.hpp uniform.comp
flags="-std=c++17 -O2 -Wall -Wextra -Werror -Wno-missing-field-initializers"
c++ $flags -I/usr/include/libdrm device.cpp probe.cpp -pthread -l:libvulkan.so.1 -o device
c++ $flags -I/usr/include/libdrm pintest.cpp -pthread -o pintest
c++ $flags reference.cpp -pthread -l:libvulkan.so.1 -o reference
c++ $flags trace.cpp -pthread -l:libvulkan.so.1 -o trace
rustc --edition=2021 -O read.rs -o reader
rustc --edition=2021 -O handles.rs -o handles
c++ -std=c++17 -Wall -Wextra -Werror -O2 sets.cpp -o sets
./pintest
./reader --expected >expected.bin
```

Use two empty output directories for the two CPU-only Lavapipe runs.
Run reference with VK_DRIVER_FILES pointing only at the software ICD.
Check each words.bin with reader and compare against expected.bin.
The protected device executable must exit 64 without /dev/dri/renderD128.

For the separate queue-only test use a guest with no /dev/dri, the
verified V3D no-op shim as sole preload, disabled shader cache and the
private ICD. Reproduce the clean driver hash before instrumentation.
Apply watch.patch and insert this line immediately after the opening
brace of case QUNIFORM_DESC_ADDR in v3dv_uniforms.cpp.

```cpp
printf("TABLE 1\\n");
```

Build again. Use a fresh writable directory for each trace invocation.
Capture stdout to shim1 and shim2, and stderr separately. Invoke handles
on each stdout file. Run `./sets shim1 shim2` for the pinned t2 layout.
The mock queue cannot execute a shader. Its trace client leaves an empty
words.bin and cannot emit the live success token. Restore the clean source,
rebuild and verify its original hash. Never stage an observer or shim on
the device.

## M5 results

The private evidence root is
`~/Developer/command-build/command-os/work/j1live.eMArqGlH`.
See t2.source/guest for exact build flags, t2/review.sha, t2/lengths,
ELF and import reports, and the separate sets.log. The client compiled
twice identically. The driver rebuilt identically after instrumentation.
The role checks covered 33 observations, 357 faults and 28 metadata
checks. Both software runs matched all 2,880 words. Both mock submission
traces passed 160 jobs, with zero descriptor table reads for this shader.

The original t2 command returned 1 at the final byte comparison of
the traces. Preserve this result. In 140 rows the handle enumeration
order differed. The separate C++ replay verified every row and exactly
four distinct handles for each job, including the selected input and
the output and excluding the stale input. It checked the other two
handles against the pinned shim allocation sequence. It rejected 960
mutations. The prior raw traces and release checks are unchanged.

| File | SHA-256 |
|---|---|
| Corrected integrated.patch | `1bac08a4c2bbfd4900f1a152d0fc5d1c7c4708c96b3fd4f9c79c52b4b70a9818` |
| driver.so | `d668a21d33393cac3d906758393167f57d2c2b8c5ee4278b4649c82e65830908` |
| device | `80486c993bc0e0a332e6456d3543d49bf1a6786796601f32859a35966c9b0212` |
| icd.json | `7e86c706fe086d4e5c3b4cad39a475c8ec963f8af6814d43b62981e52eaf93ed` |
| uniform.spv | `29c46bb8579239705d7ca0fc47a66bec26ea5eb61e2d3c88e55b71e5923d7482` |
| expected.bin | `b8ebf3987ec0edbe5b150c62f43bccc277504e6941ae07627566e9947b5f5158` |
| t2.receipt, 65 items | `e384acaf5f2db51118e29eafe322e24b45ef5f5bc2f36d9bc0ab206b4923bacc` |

## Operator contract

Only the independent operator can authorize a run with the coordinator.
Use separate clean processes and protected namespaces for each reviewed
provider. Verify each arm's actual hash, ABI, Vulkan manifest version,
loader, dependency closure, mapping and ownership independently. The
provided manifest describes the candidate. The archived donor needs
its own manifest and version. No override or fallback. Worker UID/GID
1000 requires read-only mounts of device (0555), icd.json and driver.so
(0444) under /run/command-clear40, VK_DRIVER_FILES pointing at that
manifest, only renderD128 (226,128), and an empty private working directory.

Expect DEVICE with actual vendor and version, CLEAR_READY and a two-second
hold, ten CASE rows in order, CLEAR_OBSERVE and a two-second hold, then
J1_PASS. That final token identifies this workload. It does not identify
the driver. Verify 31 RESET_CHECK rows on the independent stderr stream,
a stable physical and distinct submitting DRM client, and rising CSD
time. Every global and per-context reset sample must be zero. Stop on
any nonzero value including a historical device reset. Retain external
cooling, health, observation and restoration checks.

Compare words.bin (11,520 bytes, ten little-endian rows of 288 words)
against expected.bin using the independent reader. Require successful
exit and all safety checks before using timings. Record zero is the
first use after pipeline creation. Samples 1 through 9 are subsequent
uses. Compare equivalent records across arms in balanced process order.
record_ns covers descriptor changes and recording. submit_wait_ns
measures CPU wall time from submit through fence completion, including
host overhead. Neither measures isolated GPU cycles or cold pipeline
compilation. Hardware timings and validation are pending.
