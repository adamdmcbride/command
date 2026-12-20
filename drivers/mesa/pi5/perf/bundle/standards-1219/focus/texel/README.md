# Dynamic uniform texel buffer readback

Private isolated development client based on the static uniform readback.
The old static client and its evidence stay separate. No device activity
or promotion is authorized by this source.

All three binaries request Vulkan 1.2, require R32_UINT uniform texel buffer
support and explicitly enable shaderUniformTexelBufferArrayDynamicIndexing.
Binding 0 contains two valid 16-byte views. A dynamically uniform push
constant selects the index in order 0101100101. Each of ten recordings
updates the complete array and the storage binding after the prior fence.
The second push word selects the view and the first the 16-word block.
Both inputs and the output must be resident for all 160 dispatches.
The shader does not use nonuniform indexing or partially bound slots.

## Isolated build

Use the [focus export](../README.md) on clean Mesa
`5040b58efe5f8b3894ef58aafa6b9ea67698f25f`. The controls come from
`components/mesa/pi5/vk14/regressions/uniform-buffers/readback`
at Git tree `1e8790801b7a10f874207232a3b0611ac58a8122`.
Verify the 19 file hashes from this directory and copy the listed
files into a new ARM64 scratch directory. Keep reference, trace and
physical binaries separate. The M5 SDK used ARM64 libvulkan1 and
libvulkan-dev 1.4.309.0-1 with the following steps.

```sh
set -eu
sha256sum -c source.sha256
scratch=$(mktemp -d)
mkdir "$scratch/uapi"
while read -r hash file; do
    case "$file" in
        */uapi/*) cp "$file" "$scratch/uapi/" ;;
        *) cp "$file" "$scratch/" ;;
    esac
done < source.sha256
cd "$scratch"
```

```sh
set -eu
glslangValidator -V --target-env vulkan1.1 -o uniform.spv uniform.comp
glslangValidator -V --target-env vulkan1.1 --vn shader -o shader.hpp uniform.comp
flags="-std=c++17 -O2 -Wall -Wextra -Werror -Wno-missing-field-initializers"
c++ $flags -I/usr/include/libdrm device.cpp probe.cpp -pthread -l:libvulkan.so.1 -o device
c++ $flags -I/usr/include/libdrm pintest.cpp -pthread -o pintest
c++ $flags reference.cpp -pthread -l:libvulkan.so.1 -o reference
c++ $flags trace.cpp -pthread -l:libvulkan.so.1 -o trace
c++ $flags sets.cpp -o sets
rustc --edition=2021 -O read.rs -o reader
rustc --edition=2021 -O handles.rs -o handles
rustc --edition=2021 -O receipt.rs -o receipt
rustc --edition=2021 --test receipt.rs -o receipt_tests
rustc --edition=2021 --test handles.rs -o handles_tests
./pintest
./receipt_tests
./handles_tests
./reader --expected >expected.bin
```

Check the generated SPIR-V for push-selected array access. Run the reference
twice in separate empty directories with the software ICD only and no DRM
device. Require each words.bin to match expected.bin and pass reader.
The 11,520-byte oracle SHA-256 is
`b8ebf3987ec0edbe5b150c62f43bccc277504e6941ae07627566e9947b5f5158`.
This covers 2,560 result words and 320 guard words. With no DRM device the
protected executable must exit 64.

For separate no-device recording, instrument the private driver with
watch.patch and insert `printf("TABLE 1\n");` immediately inside
QUNIFORM_DESC_ADDR in v3dv_uniforms.c. Run trace twice with only the
V3D no-op DRM shim and private ICD, shader cache disabled, separate empty
directories and stdout files. Require handles on each and sets on the pair.
Each recorded dispatch contained exactly six IDs. The allocator logged
8, 9 and 10 for the three buffers. We also saw 11, 12 and a job-specific
ID from 13 through 28. TABLE 1 counts table lookups. It does not prove
the identity of the pool. Remove instrumentation and verify the original
build again.

## M5 results

The first job stopped after the client checks because the SDK lacked
Rust. The second used the existing Rust SDK and reproduced the same
client. SPIR-V validation passed with four runtime accesses to the
input array. Both software runs matched the oracle. Both instrumented
runs recorded all six IDs in all 160 jobs with 160 table reads per run.
The verifier rejected 1,280 mutated records. The protected executable
refused the absent GPU with status 64. The shim reported one unknown
DRM parameter 4096 per trace. This result covers recording only.

| Artifact | SHA-256 |
| --- | --- |
| Protected client | `9ff45915a051e4328083e10d40d0a6e4aeb5b657e1b599251edf0d70f4d5b781` |
| SPIR-V | `c553d8c800ab9ad4297afe024d7f161b431dc10e08800c2428c3361d6b01b396` |
| Clean V3DV before and after | `51f391a1af82fb212b0a1bb612e6c9a8931cb5d423788ec84b59f2694aeb989b` |
| Instrumented V3DV, offline only | `187257b58ec5e7c5732c3cc0767c4906c69ffbf22ee4c74c52973c7565da6825` |
| Each trace | `0d4237e439d63282bdd4d8305e6abe246553a94e03eae9f09e2e80930d44f279` |

The dynamic and static tests share a stage path. Tear down and
independently verify cleanup between tests.

## Physical review

The independent operator and coordinator must review the exact clean
client, driver, manifest, loader, all dependencies including Expat and
the real process mappings. No shims, observers, version overrides or
fallbacks. Restrict the private namespace to renderD128 (226,128), UID
and GID 1000, immutable owner-matched mounts of device (0555), driver.so
and icd.json (0444) under /run/command-clear40. VK_DRIVER_FILES must
identify only that manifest. Use an empty private working directory.
The existing 45-second alarm and three-second fence bounds remain.

Check the independent physical and submitting DRM identities, compute
progress, zero resets, cooling, health and restoration. Keep stdout,
stderr and a single decimal exit status with a trailing newline separate.
Use `receipt stdout stderr rc submitting_drm_id lower_mono_us upper_mono_us`
with externally measured client ID and monotonic bounds. Expect CLEAR_READY,
ten CASE rows, CLEAR_OBSERVE, TEXEL_PASS and 31 zero RESET_CHECK rows.
The receipt checks text and timing consistency only. Require reader and
binary comparison on words.bin separately. No hardware result is implied.
