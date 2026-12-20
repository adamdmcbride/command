# V3DV uniform recording on Pi 5

This private change converts the Vulkan uniform writer to C++ and keeps
the C entry points used by Mesa. The old path cleared four arrays sized
for all shader stages and scanned them for every shader. The replacement
keeps the last non-null object in each of four categories for one call.
A change adds the object to the job immediately. The existing job set
still determines membership and owns deduplication across stages. Returning
to a previous object can cost an extra set lookup. It cannot remove an
earlier entry. Inline uniform reads use memcpy to avoid unaligned loads.

Apply [uniform.patch](uniform.patch) to the [a4 integration](../constant-uploads/README.md)
over Mesa `5040b58efe5f8b3894ef58aafa6b9ea67698f25f`.
The a4 tree is `9beeea8f9da3243e54cdacf2a4b2444a37d822e3`.
Keep the diagnostic observer out of the export. No changes to the selected
series, version, provider, kernel or installed drivers are required.

## Reproduction

Use a disposable ARM64 Linux build directory with the matching SDK, Expat,
no DRM device and Mesa V3D no-op shim. Use absolute paths for the checkout
`src`, its build directory `build`, this directory `testdir`, and `shim`.
Keep the unmodified driver for the comparison. From a fresh scratch directory
outside the checkout run the following.

```sh
set -eu
test ! -e /dev/dri
target=src/broadcom/vulkan/libvulkan_broadcom.so
vk="$src/src/broadcom/vulkan"
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$src/include" "$testdir/record.cpp" -ldl -o record
rustc --edition=2021 -O "$testdir/verify.rs" -o verify
rustc --edition=2021 -O "$testdir/timing.rs" -o timing
for n in 1 2 4 8 16
do
  glslangValidator -V --target-env vulkan1.3 -DSLOTS="$n" -o "$n.spv" "$testdir/record.comp"
done
glslangValidator -V --target-env vulkan1.3 -DSLOTS=16 -DSAMPLED=1 -o images.spv "$testdir/record.comp"
mkdir records
```

1. Build the clean a4 driver with `ninja -C "$build" "$target"`. Preserve
   it as prior.so. For the observed copy insert [trace.inc](trace.inc)
   immediately after the single `v3dv_job_add_bo(job, uniforms.bo);`
   in the CSD path of v3dv_cmd_buffer.c. Rebuild and run the prior cases.
   Remove the observer before making a clean build.
2. Run `git -C "$src" apply --whitespace=error-all "$testdir/uniform.patch"`.
   Build and run `c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$vk" "$testdir/controls.cpp" -o controls && ./controls`.
   Rebuild with Ninja so Meson registers the renamed source, check the clean
   library with `ldd -r` and save it as fixed.so. Repeat the observed runs
   in separate processes for fixed and repeat.
3. Remove instrumentation, undo the patch with `git -C "$src" apply -R "$testdir/uniform.patch"`.
   Record reverted with the same observer. Restore the clean source,
   rebuild and require byte identity with prior.so.
4. For each observed arm use alias and unique at 1, 2, 4, 8 and 16
   slots. Also use images and shared at 16 slots with images.spv. Set
   `icd` to the observed library and `spv` to the matching shader.
   The executable only records commands. Its images are never submitted
   for execution and the client is restricted to the shim.

```sh
stem=records/$arm.$mode.$slots
timeout 20 env -u VKT_GPU MESA_SHADER_CACHE_DISABLE=true LD_PRELOAD="$shim" \
  ./record "$icd" "$spv" "$mode" 64 >"$stem.out" 2>"$stem.err"
# After collecting all four arms
./verify records
```

Each row contains the sorted job buffer handles and the full uniform
stream. The reader checks the handle count, strict ordering, record
shape, reset count and exact equality against a4. It requires the correct
dispatch index as the only word below 4096 in each row for this shim. Only the shim's known
GET_PARAM 4096 message is accepted alongside these rows.

## CPU comparison

Use clean libraries without the observer. In addition to prior and fixed,
use the [p0 Command default](../../../perf/STATUS.md)
`ef92b30f8f01aa7a4d6ff1daf2127430cc6c79c63466cab93eb2bd338764ddb9`.
This is a previous Command build. A separate stock distribution driver
and current Pi provider still need an on-device comparison. Run unique
at 1, 4 and 16, alias at 4 and 16, and both image cases at 16.
For each case use all six permutations of the three libraries twice.
Keep each triple together under one pair number from 1 through 12.

```sh
timeout 30 env -u VKT_GPU MESA_SHADER_CACHE_DISABLE=true LD_PRELOAD="$shim" TIME_RECORDING=1 \
  ./record "$icd" "$spv" "$mode" 128 >"records/time.$slots.$mode.$pair.$arm"
# After all 12 triples per case, with arms default, prior and fixed
./timing records
```

Time only the loop of 128 push and dispatch calls. Discard four warmups
and use the median of 31 samples per process. Report the median of twelve
paired ratios minus one. A negative value means less CPU time. These
measurements exclude shader compilation, queue submission and GPU execution.

## December 20 results

Private M5 ARM64 guest in `~/Developer/command-build/command-os/work/uniform1220.9FsljjUP`.
The no-device environment returned to its original running state with
private mounts removed. The earlier c2 cached build lacked the C++ target,
c3 stopped on C linkage around a template and c6 stopped linking the packing
helper. The final builds regenerate the Meson graph and give the individual
shared functions C linkage.

| Measurement | c7 | c8 |
|---|---:|---:|
| C++ tracking checks | 262,144 | 262,144 |
| Exact job and uniform comparisons | 4,608 | 4,608 |
| Damaged records refused | 6 | 7 |
| Timing triples | 84 | 84 |

Both runs reproduced every observed trace, the full patch and the clean
Vulkan library byte for byte. The c8 Rust reader also checked all c7 traces
and reproduced the timing summary. It rejected an identical wrong push
index injected into all four arms, in addition to the six truncated inputs.
A separate clean-driver smoke check ran change and grow at 97 dispatches
and repeat, equal and split at 32 on both drivers with two command buffer
resets each. That check covers successful recording only.

GCC stack usage for v3dv_write_uniforms_wg_offsets fell from 4,256 to
240 bytes. The text size reported by size on the uniform object fell
from 4,821 to 4,309 bytes. Objects compiled with stack usage reporting
matched the Ninja objects. The c8 build reproduced the a4 Gallium library
byte for byte after the shared compiler header change.

| Workload | c7 vs a4 | c8 vs a4 | c7 vs p0 | c8 vs p0 |
|---|---:|---:|---:|---:|
| One output | −9.08% | −8.50% | −6.31% | −6.15% |
| Four buffers | −9.16% | −9.62% | −6.51% | −6.29% |
| Four bindings, shared inputs | −11.57% | −11.96% | −6.45% | −6.88% |
| Sixteen buffers | −9.80% | −11.01% | −4.38% | −4.28% |
| Sixteen bindings, shared inputs | −15.41% | −13.30% | −9.97% | −9.34% |
| Eight buffers and eight sampled images | −6.17% | −7.94% | −2.99% | −2.69% |
| Shared input buffer and shared image | −13.37% | −11.45% | −9.53% | −7.83% |

| Item | Identity |
|---|---|
| Incremental patch SHA-256 | `83c201469f56a8b8d49f0a803530aa8c406286643f608f05a4e09c4ac6ba6213` |
| Candidate Mesa tree | `7047f5f2bec6ad8382aa28e354ddf64c1a4744f7` |
| c8/whole.patch SHA-256 | `c03bab2e7d85f95244e5e12584aaa28024f38de8b3ed3e449c021d50720cff0e` |
| c8/fixed.so SHA-256 | `c2fb9faba03163144dd214e736f488cd278360dfadf3f63a3de6fff600477fe5` |
| c7.receipt SHA-256, 425 items | `0bd81b7c27c2afd057f09f11aa7fa5df935b512d398a6075a8b20b047b0670ee` |
| c8.receipt SHA-256, 430 items | `5de578075bd479f8f4a29bb606e5137b5bca52200ba76f55c2619df65ee35b96` |

## Integration with image residency

**Hardware hold.** Subsequent dynamic descriptor tests found missing
allocations on j1. Exclude f503a783 from device trials. See the
[static readback comparison](readback/README.md) for separate offline
evidence on the corrected candidate.

The later j1 build is separate. Apply the [resident export](../../../perf/bundle/standards-1219/resident/README.md)
`ae7487c033375142099a5cc75be29a8a97831df89d46ef046b3d009ca6b18770`
to the clean Mesa base, then the a4 incremental patch
`254a87bee6a18992fb425d2577483ccbeaa954c424f840344ed3f2d39f17eb12`
and finally uniform.patch. The incremental patch comprises the a4 GL
steps and dynamic upload fix. Use only one full export. The rename must
come last so the descriptor-table path retains v3dv_track_image_binding.
The full export retains the inherited trailing blank line warning.
Reverse in opposite order. The intermediate and initial Vulkan libraries
were both reproduced byte for byte after reversal.

Run the [resident comparison](../../../perf/bundle/standards-1219/resident/README.md)
on the resulting driver with the observe, draw and watch patches applied
only for tracing. Compare each stdout map with the matching map from the
previous tested residency build. Remove all three observers, rebuild and
require the original uninstrumented library. Repeat the uniform verification
and CPU comparison using resident with a4 as prior.

The j1 run matched all 80 simulated submissions, including 32 image
replacements and copies, 8 sparse cases, 8 indirect cases and 32 draws.
All 48 uniform traces matched c8. The run passed 4,608 comparisons and the
seven record corruption checks. The shared GL/ES library linked and passed
loader checks. Both paired builds emitted the narrowing warning at
evaluation.hpp line 134 for the tessellation output base. This change
does not touch that expression. Rusticl source is included via the residency
export. Its runtime was outside this comparison.

| Workload | j1 vs resident with a4 | j1 vs p0 | Faster pairs vs p0 |
|---|---:|---:|---:|
| One output | −10.00% | −6.21% | 12/12 |
| Four buffers | −8.92% | −5.13% | 12/12 |
| Four bindings, shared inputs | −10.40% | −6.87% | 12/12 |
| Sixteen buffers | −8.12% | −2.39% | 11/12 |
| Sixteen bindings, shared inputs | −14.06% | −8.73% | 12/12 |
| Eight buffers and eight sampled images | −7.73% | −3.22% | 10/12 |
| Shared input buffer and shared image | −11.57% | −7.00% | 12/12 |

| Item | Identity |
|---|---|
| Intermediate tree | `b0a334d746f7b0cac741e9a83a5de38259b10971` |
| Intermediate V3DV SHA-256 | `f5588fb88059a922b75ebc7317ae17cfe9dffd258106145adbed7edae8870ea3` |
| Final Mesa tree | `4899baf92425eb7c98e304e361bb13140331822d` |
| j1/whole.patch SHA-256 | `d146ce0015fec9fe02bf53f6f7db3846311486450531af0430976d44a6b8a15b` |
| j1/fixed.so V3DV SHA-256 | `f503a783647249d529bb4f41b6bf3ce17e531364a2734f8d7e24a76c11b31141` |
| Gallium build SHA-256 | `b1e1ecb03bd028cb216d4384fc19e427049d14db858bf40d6bf89f2ecb5e0ff7` |
| j1.receipt SHA-256, 468 items | `999c12bf72235ff79c0741ee94bd8f4bd13acfb0def80fdfc3c3e892ce7a9c4c` |

For physical review use a separate rendering and readback client through
operator 02. Require the correct library and device, descriptor updates
and command buffer reuse with real synchronization, matching output and
unchanged reset counters before timing. Compare identical cold and warm
workloads on the verified stock provider and the private build. No hardware
performance, full conformance or deployment result is implied.
