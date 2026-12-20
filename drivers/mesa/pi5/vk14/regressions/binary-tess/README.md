# Tessellation state on V3DV binary replay

The graphics binary path in 0019 returned before the tessellation setup
introduced in 0064. Captured shaders survived replay. The patch vertex
count, domain origin and choice of tessellated VPM layout did not.
The first two come from the pipeline create information. The four shader
variants have to agree on whether the pipeline uses tessellation.

The development series includes [0083](../../patches/0083-pipeline-binary-tessellation.patch).
It shares the ordinary fixed-function setup and leaves
the binary format unchanged. Apply `trace.patch` only in an offline
diagnostic build. No change to the selected OS driver is required.

## Reproduce in the private ARM64 Mesa build

Start from the 81 entries in `vk14/FINAL_SERIES` on Pi5-next, without
0083 or 0084. For the earlier b1220 comparison use 0083 alone and
omit every command that applies or reverses `$ownership`. Keep the
existing Expat and compiler setup, use a Linux guest with no /dev/dri
and disable Mesa's shader cache. Use absolute paths. Set `tools` to vk14/tools, `testdir` to
this directory, `src` to that source, `build` to the Meson build directory,
`icd` to the full path to its
libvulkan_broadcom.so, and `shim` to the V3D no-device library. In a
private scratch directory run

```sh
set -eu
test ! -e /dev/dri
fix="$testdir/../../patches/0083-pipeline-binary-tessellation.patch"
ownership="$testdir/../../patches/0084-pipeline-import-ownership.patch"
sed '/^static int vkt_fail/,$d' "$tools/vkt.h" > vkt-api.h
echo '#endif' >> vkt-api.h
c++ -std=c++17 -O1 -Wall -I. -I"$src/include" "$testdir/probe.cpp" -ldl -o probe
c++ -std=c++17 -Wall -Werror "$testdir/verify.cpp" -o verify
mkdir spv
for s in tl.vert tl.tesc tlc.tese tlc.frag; do
    glslangValidator -V --target-env vulkan1.3 -o "spv/$s.spv" "$tools/shaders/$s"
done
trial() {
    ninja -C "$build" src/broadcom/vulkan/libvulkan_broadcom.so
    sha256sum "$icd" > "$1.sha"
    env -u VKT_GPU LD_PRELOAD="$shim" MESA_SHADER_CACHE_DISABLE=true \
        ./probe "$icd" spv >"$1.out" 2>"$1.err"
    grep API_ROUNDTRIP_OK "$1.out"
}
ninja -C "$build" src/broadcom/vulkan/libvulkan_broadcom.so
sha256sum "$icd" > parent.sha
git -C "$src" apply --whitespace=error-all "$testdir/trace.patch"
trial control
git -C "$src" apply --whitespace=error-all "$fix"
git -C "$src" apply --whitespace=error-all "$ownership"
trial candidate
git -C "$src" apply -R "$ownership"
git -C "$src" apply -R "$fix"
trial reversed
git -C "$src" apply "$fix"
git -C "$src" apply --whitespace=error-all "$ownership"
trial repeat
cmp control.sha reversed.sha
cmp candidate.sha repeat.sha
git -C "$src" apply -R "$testdir/trace.patch"
trial clean
# Run the optional failure test here before reversing both changes.
git -C "$src" apply -R "$ownership"
git -C "$src" apply -R "$fix"
ninja -C "$build" src/broadcom/vulkan/libvulkan_broadcom.so
sha256sum -c parent.sha
./verify .
```

The checker expects six disagreements
on the old implementation and none after the fix. It compares both VPM
phases, the patch size and the domain origin. It also requires an
unchanged ordinary pipeline with no tessellation. An API success alone
cannot detect this defect.

## Results for 0083 alone

The M5 reproduced b1220 V3DV `c19bf5a4`. The diagnostic pair
`a418eb70` and `d5b363c3` returned identical hashes on repetition. All
six replays that lost tessellation state matched their ordinary
configuration after the change. The uninstrumented candidate
`26ea54dd` passed the 12 creation checks. Reversal restored `c19bf5a4`.

With Pi5-next `d9fc6f7a` and the 81 pinned patches through 0082 the M5
reproduced the same 6, 0, 6, 0 mismatch counts. The two trace builds
`6a51a4ec` and `e7d10df0` repeated exactly. The uninstrumented candidate
`a497e4c5` passed 12 creations and reversal restored `929b1fec`.
The test checks the imported key and each binary's queried size against
its own readback. It makes no assumption of identical serialized payloads.

The shim logged unsupported DRM parameter 4096, the optional userptr
probe. No command buffer was submitted. This regression does not
attribute the earlier GPU reset, demonstrate correct hardware output,
or remove the held test from perf/bundle/pi/held.txt.

## Combined results through 0084

With both fixes on the full stack, the M5 repeated the 6, 0, 6, 0
sequence. The clean driver `23e125dd` passed the API and size checks.
Two identical diagnostic builds `a0464820` each passed 12 failed imports
and all four subsequent retries. Removing the diagnostic restored
`23e125dd`, removing 0084 restored `a497e4c5`, then removing 0083
restored `929b1fec`. No device or kernel work ran in these tests.

## Assembly allocation and mapping failures

Apply 0084 after 0083. The same driver also supports pipeline creation
from serialized shader data. Keep the decoded stage maps and variants
with the caller until the assembly buffer has been mapped and filled.
The entry owns a new buffer immediately, so its destructor can release
it even if mapping fails. A failed mmap must leave a null pointer so
the buffer can safely go back to the private buffer cache.

After the clean trial and before reversing either change,
run the following optional fault test. Use a private guest with no
DRM device and no concurrently executing GPU clients. Keep
`fault.patch` out of the driver series and deployment packages.

```sh
c++ -std=c++17 -O1 -Wall -DTEST_IMPORT_CLEANUP -I. -I"$src/include" \
    "$testdir/probe.cpp" -ldl -o failures
git -C "$src" apply --whitespace=error-all "$testdir/fault.patch"
ninja -C "$build" src/broadcom/vulkan/libvulkan_broadcom.so
env -u VKT_GPU LD_PRELOAD="$shim" MESA_SHADER_CACHE_DISABLE=true \
    ./failures "$icd" spv > fault.out 2> fault.err
for i in 1 2 3 4; do
    printf '%s\n' 'IMPORT_CLEANUP alloc owned_bo=0 mapped=0' \
                   'IMPORT_CLEANUP map owned_bo=1 mapped=0' \
                   'IMPORT_CLEANUP after_map owned_bo=1 mapped=1'
done > expected
grep '^IMPORT_CLEANUP ' fault.err | cmp - expected
grep '^API_ROUNDTRIP_OK ' fault.out
git -C "$src" apply -R "$testdir/fault.patch"
ninja -C "$build" src/broadcom/vulkan/libvulkan_broadcom.so
sha256sum -c clean.sha
```

The test targets the private driver's existing import error result and
requires an empty handle. It checks ownership immediately before the
failed entry is destroyed. The same device then imports the original
bytes again, verifies the key and payload size, and creates a pipeline.
Simulated memory failure covers cleanup and retry only.
