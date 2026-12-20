# Rusticl built-ins for the private focus build

This experiment changes the OpenCL compiler inputs only. Keep the original
driver, queue tests and physical client intact. No installer or driver
selection references this directory.

## Rebuild

Start from the [focus tree](../README.md) `2da6f6c71e1fc8e0ba1822c5b56c1bdb50e608eb`
on Mesa `5040b58efe5f8b3894ef58aafa6b9ea67698f25f`. The private export
has SHA-256 `f76ce110d637944e43c8549c8f1379b4e19c506454c213c96bbd1e029e8b20b6`.
The ARM64 reference uses LLVM 19.1 and the bundled OpenCL headers.
Use a new out-of-tree build and a dedicated pkg-config directory.

The previous binary embedded the SDK's upstream SPIR-V objects.
Rusticl checks for `__clc_mesa_libclc_version` in its device library.
Use the [Mesa libclc 22.1.8.3 release](https://gitlab.freedesktop.org/karolherbst/mesa-libclc/-/packages/1273)
selected by Mesa's own CI recipe. Its pkg-config version is 0.2.0.
Download the three files named in clc.sha from the project's
[generic package directory](https://gitlab.freedesktop.org/api/v4/projects/27606/packages/generic/mesa-libclc/22.1.8.3/).
Check the package metadata and all hashes before using them.
The SPIR-V objects, SDK and binaries stay outside Git.

From that private package directory with the path to this folder in
`CHECKS`, scratch build location in `BUILD` and the focus tree in `MESA`,
run the following in the isolated ARM64 builder.

```sh
sha256sum -c "$CHECKS/clc.sha"
sed "s|^libexecdir=.*|libexecdir=$PWD|" mesa-libclc.pc.in >mesa-libclc.pc
export PKG_CONFIG_PATH="$PWD"
test "$(pkg-config --variable=libexecdir mesa-libclc)" = "$PWD"
export PATH=/usr/lib/llvm-19/bin:/usr/bin:/bin LIBCLANG_PATH=/usr/lib/llvm-19/lib
meson setup "$BUILD" "$MESA" -Dbuildtype=release -Db_ndebug=true -Dbuild-tests=false \
  -Dgallium-drivers=v3d -Dvulkan-drivers= -Dgallium-rusticl=true \
  -Dgallium-rusticl-enable-drivers=v3d -Dllvm=enabled -Dshared-llvm=enabled \
  -Dstatic-libclc=all -Dmesa-clc=auto -Dmesa-clc-bundle-headers=enabled \
  -Dplatforms= -Dglx=disabled -Degl=enabled -Dgbm=enabled -Dgles1=disabled \
  -Dgles2=enabled -Dopengl=true -Dperfetto=false -Dvideo-codecs= \
  -Dgallium-va=disabled -Dtools=drm-shim -Dvalgrind=disabled -Dlibunwind=disabled \
  -Dlmsensors=disabled -Dzstd=enabled -Dprefix=/opt/command-os/rusticl -Dlibdir=lib
ninja -C "$BUILD" -j6 src/gallium/targets/rusticl/libRusticlOpenCL.so.1.0.0
```

Require Meson to find mesa-libclc 0.2.0 and Ninja to track both objects
in that exact directory. Changing installed SPIR-V files after linking
cannot update this static build. Never suppress the diagnostic.

## Results on M5

Both builds with the original objects gave
`da4b2ef80eee58c9a4c5ec0ef320ee3e36d16505199d9da45d707018c3ddcec2`
and the libclc warning. Both builds with the new objects gave
`acc1300e45487c53183ed651d5aac07c7b4a6356b7663b7f98c713211bcbf0ba`
without that warning. In order, the four builds used the original, new,
original and new objects with no other source delta.

Four host-queue probes passed with four queues, eight flush calls and
eight finish calls each. Six dependency errors, eight blocking controls
and five finish cases passed. These exercise error propagation and
empty-queue behavior. They include expected failures of fence export
on the shim. They provide no hardware output.

## Runtime boundary

Use [the existing physical client](../physical-cl/README.md) unchanged.
Only the private driver.so changes. The staged manifest has SHA-256
`277c452fc900970f8c2bdb4d4db7ee227de2974f5b78e380a97be8480e12123d`.
Verify the seven supplemental files in extra.sha separately. The isolated
SDK root with conventional loader paths passed eager relocation and
zero-device platform discovery. All seven individual omissions were
rejected. A path under llvm-19/lib alone missed libtinfo.so.6.
The actual r28 OpenCL loader is different from the SDK loader. Repeat
the dependency checks inside the target namespace and pin executable
mappings before accepting a result. Keep shims and LD_ variables out
of the physical namespace.

Compile clread.rs with Rust 2021. Run its test build first.
Use independent observer data to bracket the entire client, including
the last finish after the second observation. Sample both CSD times on
the submitting DRM client during the two holds.

```sh
rustc --edition=2021 --test clread.rs -o test-reader
./test-reader
rustc --edition=2021 -O clread.rs -o cl-read
./cl-read summary stdout stderr rc "$id" "$lo_us" "$hi_us" "$first_ns" "$last_ns"
```

Only the summary mode applies to this client. It checks the exact transcript,
increasing CSD time, exit status and 31 clean reset checkpoints. The client
checks 640 values and 80 guards internally. No raw word stream is emitted.
The reader's words mode is reserved for separate synthetic controls.

## Reproduce the offline checks

Compile the C++ clients with GCC in C++17 mode, `-O2 -Wall -Werror`.
Link platform.cpp with `-l:libOpenCL.so.1`, eager.cpp with `-ldl`, and
the context probes with both. Never distribute these clients to the Pi.

1. In a no-device ARM64 root, use the uninstrumented private driver,
   its ICD file and the independently checked runtime closure. Set
   `OCL_ICD_VENDORS=/run/command-cl31`, `RUSTICL_ENABLE=v3d` and
   `MESA_SHADER_CACHE_DISABLE=true`. Run
   `./eager /run/command-cl31/driver.so clIcdGetPlatformIDsKHR`
   and then `./platform`. Require no warnings and one Rusticl platform
   with zero devices. Removing any one file in extra.sha must cause eager
   loading to fail on that exact name. Restore it before the next omission.
2. Use a separate fixture with no physical DRM device. Build only
   `src/broadcom/drm-shim/libv3d_noop_drm_shim.so` from the same Mesa tree.
   Apply the existing `components/mesa/pi5/pending/eighth/fixture.diff`
   hunk to `src/broadcom/drm-shim/v3d_noop.c` for the modeled 7.1.10.2.
   The unmodified priority path logs an unknown parameter 4096. Apply
   normal-priority.diff only to the fixture for a normal-only scheduling
   model. Remove the change and rebuild to check the first fixture's hash.
   Leave both the physical device driver and its priority query intact.
3. In the SDK fixture set EXPECTED_DRIVER to the absolute vendor library
   and point OCL_ICD_VENDORS at a private directory with a sole ICD file
   naming that library. Load only the fixture via LD_PRELOAD. devinit.cpp
   without arguments checks the mapped driver, device and context lifetime.
   The original driver retained the warning. The corrected driver passed
   three runs with empty stderr on the normal-only model. The original
   parameter diagnostic returned on restoring the fixture.
4. The compile argument adds separate builds of the physical client's
   tagged kernel and a math probe. Both drivers reached the second build
   and then aborted with status 134 after a fence export failure in
   `NirKernelBuild::new`. The helper context currently expects a fence.
   Retain this failure. The model cannot validate sync-file export.
   Applying tagged-only.diff to a scratch copy of devinit.cpp reproduces
   the single-kernel control. With the original priority path each driver
   passed twice, with the same stderr as its initialization control.
   These probes enqueue no kernels and perform no GPU readbacks.
5. For the isolated test compile strict.cpp with the same options and
   `-Wextra`. Place the fixture at /libv3d_noop_drm_shim.so in the
   same private root used in step 1. The SDK root contains a fresh proc
   filesystem and /dev/null only under /dev. Use the same three graphics
   environment variables as in step 1. Inside this **offline fixture only**
   run `/lib/ld-linux-aarch64.so.1 --preload /libv3d_noop_drm_shim.so /strict`
   twice and repeat twice with the argument `compile`. Require status zero
   and empty stderr for each. The program checks loader, vendor library
   and fixture by device and inode, checks platform association, availability,
   compiler and queue support, and requires the expected device strings.
   In all four runs the identities matched. The two context runs ended in
   `CONTEXT_RELEASED dispatches=0 readbacks=0` and both tagged builds in
   `COMPILE_OK kernels=1 dispatches=0 readbacks=0`. The separate
   `math` argument reproduced the missing-fence abort on its own.
   Preserve the failure. A clean context result does not qualify math,
   device execution, or the target loader.

The manifest for 294 M5 records, including the preliminary failures, has
SHA-256 `80b3d290640e3358010b8b4b6a66ae1d33f90152f8b2953e9972d3857200b0da`.
It covers the isolated result in lib8.isolated2 and the individual build
and test manifests. Source inputs for each job are pinned by those manifests.
