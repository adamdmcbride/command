# Command Mesa ray queries

The Linux experiment uses the [Command OS Deckard Mesa source](../deckard-27/source.json) at `4e819fcaa252b5de6d726d714fe49602a6001f6a`. The shipping driver selection stays unchanged. [Current physical Pi queue and ordered builder](ordered-queue.md) · [Earlier hardware tests](native-results.md) · [Initial measurements](verification.md)

## Windows compute layer and Metal test

For the tests without game-specific shader fixes use the [compute layer and benchmark](compute/README.md) and [current hardware results](compute/lighting.md). It compiles the Mesa builder directly into an explicit Vulkan layer and lowers ray-query instructions into compute operations. Quake II RTX and the original Quake campaign through Overdrive ran their path tracers on the physical GPU. The older vkQuake test covers shadow queries only. The underlying Windows ICD still provides Vulkan compute. No Linux NVK binary was used on Windows.

The earlier [Windows game launcher and results](pascal/README.md) cover physical GPU runs of vkQuake and Quake II RTX. The opt-in layer translates the two pinned vkQuake shadow modules to NVIDIA ray pipelines and observes Q2RTX's existing pipeline. The installed Windows driver supplies the backend. This path is independent of the Linux Mesa work below.

## Linux game support

The private **CPU Vulkan ICD** accepts standard Vulkan acceleration structures, inline ray queries and ray tracing pipelines through Mesa Lavapipe. No game source changes, Command Engine library or custom game API are required. All rendering in that process uses the CPU. The launcher sets Vulkan loader paths in its child process only. The second invocation opts into the compute builder. It does not replace the desktop's ICD, change GPU firmware, translate Direct3D, or add lighting to a game that never requests ray tracing.

```sh
cd /path/to/extracted/command-rt-cpu-aarch64
COMMAND_MESA_RT_LOG=1 ./command-rt-cpu /absolute/path/to/game
COMMAND_MESA_COMPUTE_AS=1 COMMAND_MESA_RT_LOG=1 ./command-rt-cpu /absolute/path/to/game
```

The archive needs a compatible Linux user space including LLVM 19, a Vulkan loader, D-Bus and X11 runtime dependencies. Use `ldd libvulkan_lvp.so` to verify dependencies. Use a matching host ABI. The tested game binaries were built natively on ARM64. Launch the game normally to return to the system driver.

**V3DV and NVK** in these private builds leave new ray features disabled by default. With `COMMAND_MESA_COMPUTE_AS=1`, they expose experimental KHR acceleration structures and inline ray queries for development. Vulkan applications use standard calls, with no Command Engine dependency, per-game translation or hardcoded geometry in the driver. This subset is incomplete. Keep the flag scoped to controlled tests. Mesa DRM shims exercised device creation, pipeline compilation, descriptor updates and command recording only. They submitted no work. GP104 on Linux NVK needs a Linux machine with a compatible Nouveau kernel and a matching native Mesa build. The Windows NVIDIA driver cannot load NVK.

## Driver changes

* Patch 0000 links the D-Bus dependency required by Valve's ARM64 WSI changes. Patch 0003 does the same for NVK.
* Patch 0001 uses C++ to generate branchless NIR for child selection in Mesa's existing two-child BVH. The nearer active child comes first, with the original tie order, invalid-node sentinel and inactive-box behavior. The same traversal serves Lavapipe queries and ray pipelines.
* Patches 0002 and 0003 share Lavapipe's MIT-licensed traversal and inline-query state machine with the V3D and NVIDIA shader compilers. V3D uses the low address word, following V3DV's global addressing. NVK uses 64-bit addressing. The original compiler-only test feeds an address or a storage buffer containing a root address. The native tests also exercise a direct acceleration-structure descriptor. Descriptor arrays, general reindexing and other unsupported cases have no public GPU path.
* Patch 0004 emits node reads inside each type branch so triangle and procedural leaves need only their own 48 and 32 bytes. Internal boxes use 56 bytes. The compiler can discard unused fields. No ray budget, terrain heuristic, screen-space substitute or first-hit approximation is imposed on the game's shaders.
* [Patch 0005](0005-compute-build.patch) wires KHR build-size queries, device builds and addresses into the [C++ builder](command_bvh.cpp). V3DV and NVK accept acceleration-structure writes and restore compute state after internal work. The [compute shader](command_bvh_shader.cpp) reads geometry through device addresses and emits a two-child tree in the traversal layout. One pass writes leaves. Subsequent passes combine bounds into parents with barriers between levels. Temporary bounds live inside the reported allocation. The leaves retain primitive order, so overlapping boxes can make traversal expensive. See [scope and open cases](native-results.md) before using this path.
* Set `COMMAND_MESA_RT_LOG=1` for sparse diagnostics. The Lavapipe hooks report powers of two for device-side structure encodes, direct compute dispatches with lowered queries, and trace launches. These are lower bounds on driver calls, not ray or completed frame counts. Other shader stages and indirect query dispatches aren't counted. The compute builder logs `event=compute_as` at command recording time. A lowered shader or a recorded build alone cannot prove execution.

## Build and test

Use a private Linux build directory outside version control. The verified Debian 13 ARM64 environment used Meson 1.7, Ninja, CMake, GCC 14, LLVM/Clang 19, glslang, SPIRV-Tools, Vulkan development headers and loader, Python Mako, PyYAML, PLY, packaging, pycparser, Flex, Bison, pkg-config, libdrm, X11/XCB development packages, D-Bus development headers, libclc, SPIRV-LLVM-Translator, libelf, zstd, zlib, libunwind and Expat. NVK used Rust 1.85.1, bindgen 0.71.1 and cbindgen 0.29.4. Meson can fetch its pinned Rust dependencies. For V3DV and CPU alone pass `-DWITH_NVK=OFF`. Use `-DWITH_V3DV=OFF` to omit the Broadcom build.

From this directory, with the pinned Deckard source archive under `work/mesa27` in Command OS or supplied using `-DARCHIVE=/path/to/archive`, run

```sh
cmake -S . -B "$HOME/rt-build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$HOME/rt-build"
ctest --test-dir "$HOME/rt-build" --output-on-failure
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation ctest --test-dir "$HOME/rt-build" -R public-query -V
```

The configure step verifies the archive's SHA-256, extracts it under a content-specific directory, then applies the patches with zero fuzz. The build produces the private driver binaries, development manifests, no-op shims, probe and relocatable CPU archive. There is no install step. The baseline build below and libpng development files are required for the reference screenshot comparisons.

### Real games

Supply the game paths below at CMake configure time. Xvfb, xauth and xdotool are needed. The tests use isolated displays, per-run homes and local demos. Game assets and captured frames stay outside Git. The two games retain their own licenses.

* [NVIDIA Quake II RTX](https://github.com/NVIDIA/Q2RTX/tree/v1.8.1) at `2ab526ae3840a42f0e92a888d0384c8603d0d6ff`. Build the native game from the tagged checkout with its pinned submodules. Use `-DCONFIG_BUILD_GLSLANG=OFF -DUSE_SYSTEM_ZLIB=ON -DCONFIG_USE_CURL=OFF -DCONFIG_GL_RENDERER=OFF -DCONFIG_VKPT_ENABLE_DEVICE_GROUPS=ON`. Keep the native game library and compiled shaders. The [1.8.1 Linux release](https://github.com/NVIDIA/Q2RTX/releases/tag/v1.8.1) archive SHA-256 was `31dfd0a924366272161d3e1ff728e8f1ae8304142e3ce954d0fa73d9ff5b7562`. Use its demo data files `baseq2/{blue_noise.pkz,q2rtx_media.pkz,pak0.pak,players}`. The game executable and baseq2 directory must be siblings.
* [vkQuake](https://github.com/Novum/vkQuake/tree/34ae0e8f848ee82df0e688cf78f760fb53c32e67) at `34ae0e8f848ee82df0e688cf78f760fb53c32e67`. Configure Meson with `--buildtype release -Duse_sdl3=disabled`, then build the default targets. This run used SDL2, Vulkan headers/loader 1.4.363 and spirv-opt 2026.4 with `--canonicalize-ids`. The test reads the [original 1.06 shareware pack](https://ftp.gwdg.de/pub/misc/ftp.idsoftware.com/idstuff/quake/quake106.zip) extracted from `resource.1` using lhasa. It verifies the pack hash before starting the game.

```sh
cmake -S . -B "$HOME/rt-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DQ2RTX="$HOME/q2" -DVKQUAKE="$HOME/vkout" \
  -DQUAKE_DATA="$HOME/shareware/id1/pak0.pak" \
  -DREFERENCE_ICD="$HOME/refout/src/gallium/targets/lavapipe/lvp_devenv_icd.$(uname -m).json"
cmake --build "$HOME/rt-build"
ctest --test-dir "$HOME/rt-build" --output-on-failure
```

For the reference, extract a second verified source copy and apply only patch 0000. In the following commands `refmesa` is that clean extracted tree.

```sh
patch -p1 --fuzz=0 -d "$HOME/refmesa" < 0000-valve-arm-dbus.patch
meson setup "$HOME/refout" "$HOME/refmesa" -Dgallium-drivers=llvmpipe -Dvulkan-drivers=swrast \
  -Dplatforms=x11 -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dgles1=disabled \
  -Dgles2=disabled -Dopengl=false -Dllvm=enabled -Dshared-llvm=enabled -Dvideo-codecs= \
  -Dbuild-tests=false -Dbuildtype=release -Db_ndebug=true
ninja -C "$HOME/refout" src/gallium/targets/lavapipe/libvulkan_lvp.so \
  "src/gallium/targets/lavapipe/lvp_devenv_icd.$(uname -m).json"
```

The test count depends on the enabled drivers, games and references. The clean V3DV and Lavapipe build with both games and a separate reference passed 37 tests. Together these cover default feature gating, private KHR descriptor binding and builds, 14 shader compiler cases, eight-ray readbacks, games and controls. The unmodified vkQuake shader modules compile for both GPU targets with the original internal binding and the KHR binding. The game tests require the requested dispatch path and reject legacy build markers in compute mode. The default Q2RTX comparison requires exact hashes. [The separate compute comparison](compute-compare.cmake) requires query and pipeline agreement and bounds the measured deviation from the reference. Run the [paired 960×540 CPU replay](pascal/README.md) separately. Repeated game runs retain their results in distinct directories.

## Pi 5 on hold

The ARM64 `pi-package` target creates a private test folder with the Broadcom library, loader manifest, two probe executables, two fixed shaders, checksums, license texts and instructions. It still requires compatible Linux libraries including the Vulkan loader. There is no deployment or auto-run step.

The [packed-scene check](packed-test.cmake) exercises the same eight rays through a prepacked 192-byte bottom-level tree and a 512-byte top-level tree with two visible instances and one masked instance. It uses one 8 KiB application buffer, in addition to driver allocations. The CPU test checks hit distances, primitive indices, instance indices and misses through the shared traversal. A separate relocated compiler check builds the fixed shader with V3DV. Board mode rejects a preloaded simulator. This internal test intentionally uses a query module outside the list of public extensions. It is restricted to the private build and bypasses KHR builds. Keep `COMMAND_MESA_COMPUTE_AS` unset for the packed probe.

The second check uses the real KHR command path with a 16 KiB application buffer. It requests acceleration structures and ray queries, builds triangles and instances, writes a typed descriptor and compares all eight results. Hardware mode rejects DRM shims and requires the V3DV driver ID, Broadcom vendor and V3D 7.1 integrated device. The offline tests verify rejection and separate command recording. The optional third stage checks spatial ordering, 257 triangles and the full tree layout with a 512 KiB application buffer. Follow the [physical queue](ordered-queue.md) before any board activity. Leave the system ICD and display session untouched.

## Linux GTX 1070 Ti

On a Linux x86-64 host running Nouveau with GP104 support, rebuild the private driver and run `ctest --test-dir "$HOME/rt-build" -R '^native-nvk
 --output-on-failure`. This creates a local development manifest referencing that build. The hardware probe is separate, requires an actual 10de:1b82 NVK discrete device and rejects preloads. Run it only with the test GPU available.

```sh
cd "$HOME/rt-build/results/native-nvk"
VK_DRIVER_FILES=./command-nouveau.json COMMAND_PRIVATE_PROBE=khr-binding \
  COMMAND_MESA_COMPUTE_AS=1 COMMAND_MESA_RT_LOG=1 MESA_SHADER_CACHE_DISABLE=true \
  timeout 15s ../../probe --private-nvk-khr
```

Require `NVK_BINDING_PASS`, both build markers and eight correct results. The Windows [tested profile](pascal/README.md) is separate. The ARM64 build here exercised NVK offline only.
