# Pi 5 submission and draw replay

This private regression combines the C++ uniform writer with three changes.
The original j1 binary misses live allocations and must stay off the Pi.
The corrected build is an isolated test input. It changes no installed driver
or selected series. The probes here require the offline Mesa shim.

## Build identity

Use Mesa 5040b58efe5f8b3894ef58aafa6b9ea67698f25f. Start from the
[j1 source](../uniform-buffers/README.md), tree
`4899baf92425eb7c98e304e361bb13140331822d`. Apply
[spill.patch](spill.patch), [complement.patch](complement.patch) and
[buffers.patch](buffers.patch) in that order. The independent
[lifetime series](../../../perf/bundle/standards-1219/lifetime/README.md)
has a different base. Do not stack those exports. Exclude all diagnostic
patches when building libraries for comparison.

| Item | SHA-256 or Git tree |
| --- | --- |
| Parent patch | `d146ce0015fec9fe02bf53f6f7db3846311486450531af0430976d44a6b8a15b` |
| Corrected tree | `1d775b18b99962f8b73ecd501075a7f296c01fae` |
| Corrected full patch | `1bac08a4c2bbfd4900f1a152d0fc5d1c7c4708c96b3fd4f9c79c52b4b70a9818` |
| Original j1 V3DV, excluded | `f503a783647249d529bb4f41b6bf3ce17e531364a2734f8d7e24a76c11b31141` |
| Corrected V3DV | `d668a21d33393cac3d906758393167f57d2c2b8c5ee4278b4649c82e65830908` |
| Corrected Gallium | `250a198e90458286c8b898c77c16468fe409535890184ec0b46c14eb56e5846d` |

Use an empty disposable index on the clean Mesa checkout. Set TEST to this
directory, J1 to the parent patch and WORK to an empty output directory.

```sh
set -eu
base=5040b58efe5f8b3894ef58aafa6b9ea67698f25f
export GIT_INDEX_FILE="$WORK/index"
git read-tree "$base"
git apply --cached "$J1"
parent=$(git write-tree)
test "$parent" = 4899baf92425eb7c98e304e361bb13140331822d
for delta in spill complement buffers
do
    git apply --cached --whitespace=error-all "$TEST/$delta.patch"
done
tree=$(git write-tree)
test "$tree" = 1d775b18b99962f8b73ecd501075a7f296c01fae
git diff --check "$parent" "$tree"
git diff --no-ext-diff --no-renames --full-index --binary "$base" "$tree" > "$WORK/integrated.patch"
shasum -a 256 "$WORK/integrated.patch"
git apply --cached -R "$WORK/integrated.patch"
test "$(git write-tree)" = "$(git rev-parse "$base:")"
```

A fresh index reproduced the full patch byte for byte and returned to the
original tree. The inherited end-of-file blank line still warns.

## Offline results on ARM64

* [submissions.cpp](submissions.cpp) measured 36 missing inputs in 96 j1
  submissions. The corrected trace had zero omissions, 24 controls and 72
  rejected mutations. [membership.cpp](membership.cpp) also checks the
  repaired trace. Its earlier mixed control describes a different parent.
* [verify.cpp](verify.cpp) measured 304 missing inputs in 320 j1 jobs.
  Both corrected traces had zero missing inputs, including 160 indirect
  jobs per trace. Each rejected 1,040 mutations. The additional indexed
  mode checks the descriptor pool for binding 1, including its presence in
  the same submission. It checked 304 tables, 16 direct controls and
  rejected 1,216 table mutations. The static UBO workload is separate.
* The initial draw observer expected the old C filename. The corrected
  [record.patch](record.patch) names the C++ source. The ordinary and
  witness replays recorded 12 draws each, with zero blocked records and
  2,571 and 2,679 rejected mutations respectively. The matched scene
  reproduced its earlier trace. The spill fault test retried all 15 cases.
* Both stencil traces reproduced twice with 401 and 601 rows and zero
  mismatches. Removing instrumentation reproduced both libraries.
  These checks record commands without a physical GPU.

## Recheck archived traces

Run from this directory with WORK as a writable output directory, OLD
as the original comparison directory and LOG as the corrected replay.
The full log archive stays in the private lab.

```sh
set -eu
shasum -a 256 -c source.sha256
for tool in submissions verify check reader extra
do
    c++ -std=c++17 -O2 -Wall -Werror "$tool.cpp" -o "$WORK/$tool"
done
"$WORK/submissions" mixed "$OLD/original"
"$WORK/submissions" fixed "$LOG/repaired"
"$WORK/verify" control "$OLD/original.array"
"$WORK/verify" fixed "$LOG/first.array"
"$WORK/verify" fixed "$LOG/second.array"
"$WORK/verify" indexed "$LOG/indexed.array"
for sample in ordinary witness
do
    "$WORK/check" fixed "$sample" "$LOG/safe.$sample.err" --mutate
done
for run in 1 2
do
    "$WORK/reader" --high < "$LOG/high.$run.err"
    "$WORK/extra" --complement < "$LOG/extra.$run.err"
done
```

Use [the Vulkan test header](../../tools/vkt.h) through the line before
`static int vkt_fail` with a closing `#endif` as vkt-api.h.
The [ordinary shaders](../../tools/shaders) use tl.vert, tl.tesc, tlc.tese
and tlc.frag. Replace the two tessellation stages with the local files
for the witness case. Keep the instrumented watch, table, fault, size,
record and GL observer patches out of production libraries.

## Independent buffer allocations and pool lifetime

The original array test aliases the live elements to one resource per
update. [distinct.patch](distinct.patch) changes only the test client.
Each fully populated array now uses a different allocation in every
element. Partially bound arrays retain the controls for an unused retired
view and an unwritten element. The update-after-bind copy uses a second
pool which is destroyed before the second pair of submissions.

The [pool observer](pool.patch) records both pool objects when allocating
the sets. One internal pool precedes the 80 cases. [verify.cpp](verify.cpp)
checks the destination pool against each binding-1 table and its submission
list. It checks the selected buffer, other live inputs, the output and the
indirect dispatch count separately. It rejects a stale input or inclusion
of the spare buffer, which reused the retired handle number in all 80 cases.
In this trace the source pool handle was never reused after destruction.

Two ARM64 mock runs each passed 320 submissions, split evenly between
direct and indirect dispatch. Each run included 80 submissions after
writes and 80 after copies, 304 table checks and 200 additional live
buffer references. Each rejected 1,880 altered records. The 16 jobs
without a table marker are fixed-size controls using direct bindings.
All four earlier verifier modes retained their output on the original
captures. These measurements concern the submitted handles. They do
not verify which slot the GPU reads, asynchronous lifetimes, pixel
values or a physical reset. Every mock submission waits for queue idle.

To repeat, use an isolated ARM64 guest without a DRM device. Set TEST to
this source directory, MESA to a disposable corrected checkout, BUILD to
its existing build directory, SHIM to the absolute V3D no-op shim path
and WORK to an empty scratch directory. All paths should be absolute.
The private lab used the same SDK and Expat throughout. Rebuild the clean
library before and after removing the three diagnostics and compare
both hashes with the corrected V3DV hash above. Only the copied test
client receives distinct.patch.

```sh
set -eu
test ! -e /dev/dri
cd "$WORK"
cp "$TEST/arrays.cpp" .
git apply "$TEST/distinct.patch"
sed '/^static int vkt_fail/,$d' "$TEST/../../tools/vkt.h" > vkt-api.h
echo '#endif' >> vkt-api.h
c++ -std=c++17 -O1 -Wall -Werror -I. -I"$MESA/include" arrays.cpp -ldl -o arrays
c++ -std=c++17 -O2 -Wall -Werror "$TEST/verify.cpp" -o verify
mkdir aspv
for k in 0 1 2 3 4
do
    for v in 0 1
    do
        glslangValidator -V --target-env vulkan1.3 -DKIND="$k" -DVARIABLE="$v" \
            -o "aspv/$k$v.spv" "$TEST/arrays.comp"
    done
done
lib=src/broadcom/vulkan/libvulkan_broadcom.so
ninja -C "$BUILD" "$lib"
cp "$BUILD/$lib" clean.so
git -C "$MESA" apply "$TEST/watch.patch" "$TEST/table.patch" "$TEST/pool.patch"
ninja -C "$BUILD" "$lib"
for label in first second
do
    timeout 75 env -u VKT_GPU -u COMMAND_TEST_SPILL LD_PRELOAD="$SHIM" \
        MESA_SHADER_CACHE_DISABLE=true ./arrays "$BUILD/$lib" aspv \
        > "$label.array" 2> "$label.arraycode"
    ./verify distinct "$label.array"
done
cmp first.arraycode second.arraycode
git -C "$MESA" apply -R "$TEST/pool.patch" "$TEST/table.patch" "$TEST/watch.patch"
ninja -C "$BUILD" "$lib"
cmp clean.so "$BUILD/$lib"
```

The lab captured the same output twice with SHA-256
`45356b9229136723887aaf2596cf9d2b084b3b918a9f06fb72346868536ebdad`.
The shader transcript matched the original array test byte for byte at
`d5dc56146895a811ac6cc06af050c63bb6f454a141c2bb5f04f1ed79dc286963`.
