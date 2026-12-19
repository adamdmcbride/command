# Initial ray query verification and hardware queue

This record predates the native compute builder and 960×540 workaround. See [current measurements and queue](native-results.md) for the subsequent hardware runs, package revisions and remaining limits.

2026-12-16. Private experiment based on Command OS `2348bcf` and Deckard Mesa `4e819fcaa252b5de6d726d714fe49602a6001f6a`. The [build recipe](README.md) is separate from the system driver packaging. The Windows tests set per-process options only. System graphics drivers and clocks were unchanged. The Pi remained reserved.

## Physical Windows results

[Game build, verification and failure details](pascal/README.md). Family-PC ran vkQuake and Quake II RTX on the physical GTX 1070 Ti with driver 582.78. The installed launcher is `%USERPROFILE%\command-build\rt1216\command-rt.exe`. The Windows compatibility layer targets the NVIDIA ICD. The Linux NVK test remains compiler-only.

| Game | Test | Result |
| --- | --- | --- |
| vkQuake 1.38.0 | 640×480, demo1, present 384 | 432,480 GPU shadow rays, 259,609 blocked, 63 translated dispatches |
| vkQuake control | Same demo with shadows off | 0 rays, 0 blocked, 0 translated dispatches |
| Quake II RTX 1.8.1 | 631 frames, native 1280×720 | 21.88 FPS, 3,155 native trace dispatches |
| Quake II RTX 1.8.1 | 631 frames, 640×360 to 1280×720 | 74.48 FPS, 3,155 native trace dispatches |
| Quake II RTX failure | 960×540 to 1280×720 | Device lost after at least 160 presents, unresolved NVIDIA graphics exception |

Private evidence under `work/ray-query-1216/windows` includes `pc-evidence.tgz` (launcher and early runs), `full.tgz` (longer runs), and `play720` (uninstrumented vkQuake shader). The launcher run was `234725390-24400`. The device control and the audit of a deliberately incorrect zero-ray positive case both behaved as expected.

## ARM64 rerun

All 16 CTest cases passed in 89.45 seconds after adding the packed-scene test. Eight are compiler tests, six are game and comparison tests, and two test traversal correctness. The CPU checked both the Vulkan-built scene and the prepacked scene. The latter skipped KHR builds and returned the expected two hits and six misses. The V3D shim compiled the packaged shader with no submissions and rejected the hardware-only mode. The shim logs a failed empty device path lookup during device enumeration. It provides no physical display or execution evidence.


## Earlier ARM64 CPU results

A dedicated eight-vCPU Debian 13 ARM64 guest ran the CTest suite in 88.14 seconds. All 15 tests passed. Both games ran from upstream sources with no changes to their tracked code. The application used a normal Vulkan loader and the packaged Command Lavapipe library. CTest set an unusable parent driver path for the candidate games, so the per-process launcher had to select the private driver. Each game ran under Xvfb using its shareware demo.

| Game or probe | Observed result |
| --- | --- |
| Quake II RTX 1.8.1, inline queries | Selected `VK_KHR_ray_query`. At least 64 direct query dispatches. 15 frames in 15.76 s, 0.952 FPS. |
| Quake II RTX 1.8.1, pipelines | Selected `VK_KHR_ray_tracing_pipeline`. At least 64 trace launches. 15 frames in 14.88 s, 1.008 FPS. |
| Quake II RTX, reference | Same Mesa revision, ARM64 link fix only. 15 frames in 14.42 s, 1.041 FPS. |
| Quake II RTX, comparison | All three 320×240 PNGs were byte-identical. SHA-256 `ae3f2730ff9a5b93c7790c72c79aba23cbaee4dc622b1988129fb085e268fa11`. |
| vkQuake 1.38.0, shadows on | 640×480, demo1, saved `r_rtshadows 1`. At least 2,048 bottom-level encodes, 128 top-level encodes and 32 direct query dispatches. |
| vkQuake 1.38.0, shadows off | Same demo, saved `r_rtshadows 0`. No query dispatches or trace launches logged. |
| Public Vulkan readback | One two-triangle BLAS and three instances in a TLAS. Eight rays yielded two correct closest hits and six misses. A nearer masked instance was ignored. Primitive IDs, instance custom IDs and hit distances matched all 32 expected words. Also passed separately with Khronos validation enabled and after unpacking the archive in a path with a space. |
| Offline GPU compiler checks | Four modules on each of two compiler targets, eight passes. No GPU submissions. |

The three short Quake II RTX runs used `viewsize 50` with a 320×240 window and a single early capture from `q2demo1`. The blue tint is present in the reference image too. These figures do not establish a speedup, playable frame rate, full-demo correctness or GPU performance. The vkQuake screenshots were taken at different demo times. Use the dispatch and setting checks for the control, not pixel differences between those images.

The original vkQuake input harness delivered a key release after window close. It then exposed a second problem when the requested shadow disable failed to take effect. The final harness uses a per-run autoexec file, checks the saved setting, and uses a final key-down event. The first version of the V3D compiler probe also preloaded 56 bytes for every node. Bounding reads by node type increased the small test from 596 to 647 V3D instructions. The real 8-bit lightmap shader changed from 1,945 instructions with 44 spills and 46 fills to 2,049 instructions with 35 spills and 36 fills. Hardware timing remains open.

## Offline GPU compiler results

The shims emulate the devices just far enough to create pipelines. The NVK shim always reports a placeholder PCI device ID. Its chipset input was `NOUVEAU_CHIPSET=134` (hex GP104). The Broadcom target used `V3D_GPU_ID=71`. The test supplies a private storage-buffer binding for the top-level address. The game SPIR-V is unchanged. No extension was enabled in the public feature list. Compiler success cannot establish a valid game descriptor update, geometry build, traversal result or rendering on these GPUs.

| Shader | V3D 7.1 compiler | NVK GP104 compiler |
| --- | --- | --- |
| Standalone query by address | 647 instructions, 0 spills, 0 fills | Encoded |
| vkQuake ray debug | 648 instructions, 0 spills, 0 fills | Encoded |
| vkQuake 8-bit shadow lightmap | 2,049 instructions, 35 spills, 36 fills | Encoded |
| vkQuake 10-bit shadow lightmap | 2,049 instructions, 35 spills, 36 fills | Encoded |

## Hardware queue

This is a work queue, not an automated job on either machine.

1. **Pi 5 queued until handback.** The graphics owner has an exclusive reservation following 704 contiguous-memory allocation failures. No physical Pi contact, testing or lock changes. No automatic action on reconnection. Coordinate the explicit handback and readiness checks with operator 02, including the display, owner and memory baseline. The first isolated GPU candidate is the eight-ray test under `work/ray-query-1216/pi-queue/command-v3dv-probe-aarch64.tar.gz`. Check the archive, in-package hashes, loader and dynamic dependencies before use. Follow its README, collect logs and recheck state. Stop on any allocation, timeout or display fault. An 8 KiB application buffer does not bound driver memory. Leave the desktop driver selected. No game run is implied by a probe pass.
2. **GTX 1070 Ti on Windows completed with limits.** Keep the 75% failure open. Further NVK work requires a compatible Linux/Nouveau environment and a native x86-64 rebuild. No OS changes were made.
3. **Before qualifying a Mesa GPU backend for game ray tracing**, implement actual acceleration-structure allocation, geometry build/update/copy and synchronization in that driver. Wire native descriptor writes, address lifetime and binding arrays into the shared compiler path. Test the full Vulkan contract, including masked, inactive, procedural and indexed geometry, under validation and the relevant Vulkan CTS cases. Keep the public features disabled while incomplete. A ray pipeline also needs its own shader groups, shader binding tables and trace execution. Start GPU game testing with vkQuake's query shadows and verify all required game extensions independently. Compare actual readbacks against the CPU control and collect frame-time distributions before making a 60 FPS claim.

## Local artifacts

The ignored directory `work/ray-query-1216/results` holds the initial CPU archive, screenshots and compiler logs. `evidence/source.sha256` covers the tested patches, C++ code and build recipes. `evidence/SHA256SUMS` covers 34 files. The archive contains the CPU driver, launcher and license texts, with no game data.

| File | SHA-256 |
| --- | --- |
| `command-v3dv-probe-aarch64.tar.gz` | `7fdec280fb60d02909a96e6a9c7b3cbd9cba2a16ef5fef216956604493e2c18d` |
| `pc-evidence.tgz` | `a86551a4c0f94b9aa937f27100310d07283375bafcdb573af80472f9f5bf491f` |
| `full.tgz` | `c47240c6dff87316797e91e482d3bdfb06ac6585e8604737a4dd2b5dd3d909f0` |
| `command_pascal.dll` | `616b26b46aaf997e2e87c629ef0f607231f645047365540944d5fc0333926de1` |
| `command-rt.exe` | `a0ee5af42a2a5540b2d7fece4a068bd60ee44cf7fde8e41a40032675c012a6cc` |
| `command-rt-cpu-aarch64.tar.gz` | `b70b06f781883676768ef76554b8b710ba0a476d4e96755fcc30c8401b192a78` |
| `libvulkan_lvp.so` | `e975472cdbf73f8eaae83fcd9b01dfb8c1036d9d7d9ce5e7c971560820a56b1d` |
| `evidence.tar.gz` | `be55ec26c0153e9be08af419b8d59fb60c22e71bde7431a7dfebc4c304a13493` |

The dedicated Lima guest is `cmdrt` under Command OS `work/qa`. Its build directory is `~/cmdrt/verify` inside the guest. To repeat the checks after starting only that guest, use `export PATH="$HOME/cmdrt/nvtools/usr/bin:$PATH"`, then `cmake --build "$HOME/cmdrt/verify"` and `ctest --test-dir "$HOME/cmdrt/verify" --output-on-failure`. Its source mount is read-only.
