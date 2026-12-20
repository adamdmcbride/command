# V3DV dynamic push constants

This private regression uses Mesa `5040b58efe5f8b3894ef58aafa6b9ea67698f25f` with
the December 19 release3 Pi5-GL46-VK14.patch, SHA-256
`0a51120b097cd656d5f2e92d6d56785ec2dad50fec987e5104e7ab81f479cdae`.
The test changes no version, selected series or installation.

## What went wrong

An indexed shader read requires a buffer upload. The old code checked the end of
the previous range, advanced by the new size and copied there. With 128 bytes
per update the 33rd copy would start at byte 4096 in a 4096-byte buffer.
The diagnostic build stops before the copy. The previous code also added
the buffer to the job only at allocation, although the next job could read
the same buffer. Each new job needlessly marked the upload dirty.

[change.patch](change.patch) tracks the first free byte separately from
the current uniform address. It reserves space before copying, retains old
buffers until command buffer reset and records membership for each consuming
job. Jobs still re-emit uniform addresses. Equal data can reuse the upload.
Internal compute writes explicitly dirty the upload. Allocation, mapping or
retirement failure leaves command recording in the out-of-memory state.

## Reproduction

Use a disposable ARM64 Linux guest without a DRM device. Use the matching
command build SDK, Expat headers and library, V3D no-op shim and a private
build directory. All paths below are absolute. Run from scratch outside
the Mesa tree. Use the original release3 build settings and working paths
when comparing binary hashes.

```sh
set -eu
test ! -e /dev/dri
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$src/include" "$testdir/probe.cpp" -ldl -o probe
c++ -std=c++17 -O2 -Wall -Wextra -Werror "$testdir/verify.cpp" -o verify
glslangValidator -V --target-env vulkan1.3 -o dyn.spv "$testdir/probe.comp"
glslangValidator -V --target-env vulkan1.3 -DDIRECT=1 -o direct.spv "$testdir/probe.comp"
mkdir records
cp "$testdir/probe.inc" "$src/src/broadcom/vulkan/"
```

Set `icd` to the private libvulkan_broadcom.so and `shim` to
libv3d_noop_drm_shim.so. Keep the observers and fault injection out of
clean libraries. After each source change rebuild with
`ninja -C "$build" src/broadcom/vulkan/libvulkan_broadcom.so`.

1. Record the original clean library digest. Apply orig-observe.patch and
   record the prior arm. Reverse that observer.
2. Apply change.patch. Verify the clean library with `ldd -r`. Record
   plain with dyn, change and count 97. Apply new-observe.patch for fixed.
3. Apply fault.patch over new-observe.patch. Record PC_ALLOC_FAIL,
   PC_MAP_FAIL and PC_RETIRE_FAIL separately with just that one variable
   set to 1, dyn, failure and count 33. Each must see host OOM and reset
   twice. The last case simulates failure before the retirement call.
4. Reverse fault.patch, new-observe.patch and change.patch in order.
   Rebuild and compare the original clean digest. Apply orig-observe.patch
   for reverted, then remove it and the private probe.inc. Check that
   the original tree has been restored.

For prior, fixed and reverted use two independent processes per case.
Each process records, ends and resets a command buffer twice unless
the original guard stops it. Name each record `arm.repetition.case`
with repetition 1 or 2. Use the plain and fault names without a prefix.
Capture one invocation as follows.

```sh
rc=0
timeout 20 env -u VKT_GPU MESA_SHADER_CACHE_DISABLE=true LD_PRELOAD="$shim" \
    ./probe "$icd" "$shader.spv" "$mode" "$count" \
    >"records/$name.out" 2>"records/$name.err" || rc=$?
printf '%s\n' "$rc" >"records/$name.rc"
```

| Case | Shader | Mode | Count |
|---|---|---|---:|
| repeat | dyn | repeat | 32 |
| equal | dyn | equal | 32 |
| change | dyn | change | 32 |
| split | dyn | split | 32 |
| direct | direct | repeat | 32 |
| boundary | dyn | change | 97 |
| grow | dyn | grow | 5 on prior and reverted, 97 on fixed |

Run `./verify records`. It expects exit 86 only for prior and reverted
boundary runs. It checks every PC trace row, all written words for each
indexed use, upload positions, residency, exit codes and recording
summaries. The direct shader must emit no dynamic upload trace.
Inspect other stderr separately. The no-op shim reports an unknown
GET_PARAM 4096 even on the baseline.

This test never submits a queue. It checks job construction and CPU writes.
Physical results still require GPU readback, reset checks and matched
performance measurements on the Pi.

The growing case writes 32, 36, 68, 100 and 128 bytes, then keeps changing
128 bytes in the longer run. The sole dispatched workgroup reads only the
first eight words. The first five starting offsets in the old code are
0, 36, 104, 204 and 332. Contiguous packing gives 0, 32, 68, 136 and 236.
The five-dispatch control avoids reaching the original driver's boundary.

## M5 results on release3

The M5 working directory is
`~/Developer/command-build/command-os/work/pcubo1219.hoUCAjrR`.
The exact build inputs, command records and digests are preserved there.
Run `shasum -a256 -c a2.receipt` in that directory. The manifest has 242
entries and SHA-256
`46ae1569c5375de9b7b1dc5e7d75464ce05095a1314d7da0338fca4444c2ddae`.
The earlier a1 had a successful Vulkan replay but failed when the original
NV12 patch met the new PLS code. Its 154 entries remain in a1.receipt
(`5d4a7fb4b1a6a3f4870480a2d3e67f2504e90a5d4d8c011705e2cac763a030ee`).
Use [the paired GL adapter](../../../perf/tests/chroma/release3/README.md)
for the combined build.

Each table row describes one command buffer, repeated twice per process
in two processes except for the intentionally guarded early stops.

| Indexed constants | release3 | With change.patch |
|---|---:|---:|
| Same data, 32 dispatches, one push | 32 copies | 1 copy |
| Same data, 32 pushes and dispatches | 32 copies | 1 copy |
| Changed data or split writes, 32 dispatches | 32 copies | 32 copies |
| Missing buffer membership in each 32-dispatch run | 31 | 0 |
| Constant-index shader, 32 dispatches | 0 dynamic uploads | 0 dynamic uploads |
| 97 changes | Stopped before copy 33 | 97 verified |

The original and rollback stopped with PC_STOP 4096 128 4096.
The fixed longer growing-prefix run also passed all 97 uses. All three
failure injections returned the expected error and reset correctly.
Ten deliberate changes to records were rejected. Clean original and
rollback SHA-256 matched
`141ce73b2e8419b6198311f1d1b5d78aee9a14c7dc665b13254f66c363519298`.
Both the isolated and joined clean fixed builds produced
`c38e75d6f1a4a0c5b4a199ef690fb6aa3810e8e6ef0a7c699dc4ed60d431c8c0`.

## December 20 integration on 651860b

The latest paired test here is a4. Its parent includes the nine fixes from
[followup](../../../perf/bundle/standards-1219/followup/README.md),
[extended](../../../perf/bundle/standards-1219/extended/README.md) and
[bindings](../../../perf/bundle/standards-1219/bindings/README.md).
It excludes the unqualified image-binding experiment.
Use the bindings export SHA-256
`6bbe808eeb97f7645cbb6f501d019969dadcfcbfe4ff65cab6882350c04f9d95`
over the same clean Mesa base. Apply the three GL steps in
[the paired instructions](../../../perf/tests/chroma/release3/README.md)
then change.patch in this directory. Exclude every observer and fault patch
from the exported source. The existing blank line at EOF in the parent
still warns on full patch application. The incremental patches passed
strict whitespace checks.

| Artifact | Identity |
|---|---|
| Parent tree | `4857725c8b24f67ffee4fc50cf92beeae64252f2` |
| Combined tree | `9beeea8f9da3243e54cdacf2a4b2444a37d822e3` |
| a4/delta.patch SHA-256 from parent | `254a87bee6a18992fb425d2577483ccbeaa954c424f840344ed3f2d39f17eb12` |
| a4/whole.patch SHA-256 from clean Mesa | `1cefd588ae15598f63dcacfa23d32c7542fc850d8953c83d4c00ffcf7e0132b5` |
| a4/fixed.so V3DV SHA-256 | `8b11e983cc99b454eb6d4901422ac67342e1d14ca0b65b1724c11577f9bb2e37` |
| a4/fixed-gl.so Gallium SHA-256 | `e382f37d7470fa4025ffbd0e592f6fd2ce163e24d974228f723cf68210d4c833` |
| a4.receipt SHA-256, 256 entries | `e9dbeaba7eb010ae6d642deb9afed2c631110bc01eb2150cd4380ac60dfdc97e` |

Both patch representations reversed and reapplied to the expected Git
trees. Both libraries reproduced the bindings parent digests before the
changes and after reversal. The a4 reader accepted the full targeted
matrix above and rejected ten damaged records. The Vulkan traces matched
a2 across all seven cases and three driver states. The GL traces matched
the earlier masks, hook counts and client summaries. One deliberately
damaged storage mask was rejected. The only additional stderr in the
client runs was the shim's GET_PARAM 4096 diagnostic. The M5 guest had no
DRM device and returned to its prior running state. The source includes
the preceding Rusticl changes. This comparison rebuilt GL and Vulkan only.

Next physical checks require the coordinator and operator 02. Measure
fixed-driver GPU output with distinct destination regions or synchronized
writes, including after rollover, and read back the two-plane and PLS
images. Never exercise the known failing boundary on an unguarded control.
For timing use an identical supported workload on stock and candidate,
verify the active driver, pixels, cooling and reset counters, and compare
cold and warm measurements separately. Full conformance remains deferred
until the port is complete.
