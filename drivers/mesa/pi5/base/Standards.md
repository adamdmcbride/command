# Raspberry Pi 5 — Command OS graphics port

**Vulkan 1.4.370 works on the Pi. All ten new partial-clear tests passed on the physical GPU. The highest native desktop OpenGL context verified on this GPU is 4.0 core.** OpenGL ES 3.2 also works on the Pi. The 4.6 desktop port is still in development. These are the best results from isolated builds, so an application launched with the installed defaults can report a lower version.

**17 December 2026** · Broadcom VideoCore VII · V3D 7.1.10.2 · ARM64 · Command OS

Seven of the eight interfaces below have at least one verified use on this GPU. OpenCL remains unverified. The [focused Pi report](Hardware.md) covers the new Vulkan check. The [combined source patch](deliver2/Pi5.patch) and [build record](BUILD.md) cover the private ARM64 port. The default system libraries remain unchanged.

| Status | Meaning here |
|---|---|
| 🟢 **Working and tested** | The stated path ran on the physical Pi and its output was checked. |
| ✅ **Passed** | All expected outcomes in a named check matched. The table identifies where the check ran. |
| 🟡 **In progress** | A feature, integration step or hardware result is still outstanding. |
| 🔴 **Unavailable** | The tested driver does not expose the feature. |
| — **Unverified** | There is no matching result in the reviewed evidence. |
| ⚪ **Deferred** | Full conformance waits for the completed port. |

## 1. Graphics and compute standards

The target column links to the standards. ARM32 means a separate 32-bit application and driver stack. All of the reviewed Pi tests used 64-bit applications. A 32-bit integer or floating-point shader test provides no ARM32 coverage.

| Standard | Target | Best result on this Pi | ARM64 status | ARM32 |
|---|---|---|---|---|
| Vulkan | [1.4](https://docs.vulkan.org/spec/latest/index.html) | [1.4.370 on V3DV](physical/client.stdout) | 🟢 Working and tested · ✅ [10/10 partial clears](Hardware.md) | — |
| Desktop OpenGL | [4.6](https://registry.khronos.org/OpenGL/index_gl.php) | [4.0 core](../mesa-match/activegpu41-1216-review/RESULT.md) | 🟢 4.0 working and tested · 🟡 4.1 through 4.6 in progress | — |
| OpenGL ES | [3.2](https://registry.khronos.org/OpenGL/index_es.php) | [3.2](../mesa-match/voteguard-1216-review/reset-fix/RESULT.md) | 🟢 Working and tested | — |
| GLSL | [4.60](https://registry.khronos.org/OpenGL/index_gl.php) | [4.00](../mesa-match/activegpu41-1216-review/RESULT.md) | 🟢 4.00 shaders tested · 🟡 4.60 in progress | — |
| GLSL ES | [3.20](https://registry.khronos.org/OpenGL/index_es.php) | [3.20](../mesa-match/activegpu41-1216-review/RESULT.md) | 🟢 Working and tested | — |
| SPIR-V | [1.6](https://docs.vulkan.org/spec/latest/appendices/spirvenv.html) | 4,400 passing [Vulkan assembly cases](vk-counts.log) | 🟢 Vulkan shader execution · 🟡 exact 1.6 coverage unverified · 🔴 desktop GL import unavailable | — |
| EGL | [1.5](https://registry.khronos.org/EGL/) | Offscreen GL and ES contexts on Pi. [1.5 reported on M5](first/changed.out) | 🟢 Context creation · — exact Pi version unverified | — |
| OpenCL | [3.1](https://registry.khronos.org/OpenCL/) | No Pi platform and kernel result located | — Unverified | — |

## 2. What these versions mean for applications

| Interface | What it does | Current evidence |
|---|---|---|
| Vulkan | Low-level drawing, compute, memory management and presentation | The private V3DV package ran real shaders and Vulkan CTS cases on the Pi. [Local reads and extension dependencies](../vulkan14-1216/TARGETED.md) passed after fixes. |
| OpenGL | Desktop graphics for games, editors and tools | The V3D path rendered GL 4.0 programs. Software rendering on the M5 is used only for comparison. |
| OpenGL ES | Embedded graphics and compute | An ES 3.2 context ran compute and the indexed tessellation regression. It does not establish desktop GL 4.6 support. |
| GLSL and GLSL ES | Languages used to write desktop and embedded shaders | Verified operations include [double precision and integer arithmetic](../mesa-match/activegpu41-1216-review/RESULT.md) and [shader voting](../mesa-match/voteguard-1216-review/reset-fix/RESULT.md). |
| SPIR-V | Compiled shader modules | Vulkan runs them. [Desktop GL linker experiments](../mesa-match/spvlink46-1217/RESULT.md) remain private. |
| EGL | Connects an application to the graphics driver and creates rendering contexts | Offscreen tests bypass the desktop window system. These checks do not qualify every presentation path. |
| OpenCL | A separate API for general-purpose compute | A working GL or Vulkan compute shader gives no evidence of OpenCL device discovery. |

## 3. Measured results

### Vulkan CTS on the Pi

These are historical results for **one driver, `bccb7893`**, with Vulkan CTS 1.4.7.2. The table counts scheduled entries. The independent replay found [587,230 distinct names](../vulkan14-1216/cooling17/check/g02m-audit.log) after repeats.

| Reviewed group | Passed | Unsupported | Failed | Scheduled | Highest sample |
|---|---:|---:|---:|---:|---:|
| [0](../vulkan14-1216/cooling17/groups/f00e-result.md) | 28,431 | 167,317 | 0 | 195,748 | 52.35 °C |
| [1](../vulkan14-1216/cooling17/groups/f01f-result.md) | 30,866 | 167,777 | 0 | 198,643 | 50.70 °C |
| [2](../vulkan14-1216/cooling17/groups/f02m-result.md) | 26,518 | 166,367 | 0 | 192,885 | 49.60 °C |
| **[Three groups](../vulkan14-1216/cooling17/groups/through-02.md)** | **85,815** | **501,461** | **0** | **587,276** | **52.35 °C** |

**18.27% of 3,214,888 scheduled entries have a reviewed outcome.** The 2,627,612 remaining entries measure historical coverage. Once the port is complete, a new release build needs a fresh full run. No results transfer to another driver.

**Why so many unsupported entries?** CTS includes many combinations of features, formats and queues. One unavailable capability can exclude thousands of cases. In [groups 0 and 1](../vulkan14-1216/cooling17/reasons/README.md), 74,885 skips concerned formats or their usage, 68,674 required shader objects and 21,801 required a compute-only queue. The Pi exposed [one combined graphics, compute and transfer queue](../vulkan14-1216/cooling17/reasons/info.log). Unsupported entries count separately from passes and failures. Review of all applicable requirements remains open.

**Group 3 is incomplete.** A [different driver lost the GPU](../vulkan14-1216/physical/f03w/RESULT.md). On the later build the [focused rerun](../vulkan14-1216/lod/focus137-decision/RESULT.md) included the implicated sampler case and produced 131 passes and six expected skips. A temporary cooling interruption was recorded separately. The [last attempt](../vulkan14-1216/cooling17/groups/f03x-2f-deferred.md) ended before loading the driver. It earned no group credit.

### Other focused Pi results

These checks span multiple builds. The counts use different units and must not be added to the CTS total.

| Check | Result | Scope |
|---|---|---|
| Vulkan local reads and dependency checks | ✅ [37/37 passed](../vulkan14-1216/TARGETED.md) | Matched control passed 6/37. The corrected driver and loader passed 37/37. |
| Vulkan partial-clear preservation | ✅ [10/10 cases and 10,240 pixels](Hardware.md) | Driver bd0e706d. All 5,120 guard bytes intact. The 31 reset checks stayed at zero. |
| GL 4.0 double precision | ✅ [180/180 pixels](../mesa-match/activegpu41-1216-review/gl-live.log) | 20 draws |
| ES 3.2 integers | ✅ [180/180 pixels](../mesa-match/activegpu41-1216-review/es-live.log) | 20 draws |
| Desktop GL and ES compute | ✅ [3,600 rows each](../mesa-match/voteguard-1216-review/reset-fix/RESULT.md) | 40 dispatches per API |
| Desktop GL graphics | ✅ [640/640 pixels](../mesa-match/voteguard-1216-review/reset-fix/RESULT.md) | 322 written, 318 untouched. All 273 reset checks across the three voting runs stayed zero. |
| Indexed tessellation | ✅ [4,096/4,096 pixels](../mesa-match/verify0a-1216/RESULT.md) | Four draws in an ES 3.2 context using an ES 3.1 extension path. Thirteen reset checkpoints stayed zero. |
| Geometry shader invocations | ✅ [5,120 pixels and 1,069 records](../mesa-match/forty-second/DEVICE.md) | Ten ES 3.1 extension draws and 4,131 intact guard or unused slots |
| Full desktop GL and ES CTS | ⚪ Deferred | No complete suite result for either Pi port |

## 4. Individual GPU features

| Feature | Status | Evidence and limit |
|---|---|---|
| Native hardware rendering | 🟢 Working and tested | V3D 7.1.10.2 identified on Pi. [Compute and render counters](../mesa-match/verify0a-1216/RESULT.md) advanced during the indexed workload. |
| Vulkan mandatory feature queries | ✅ Passed | [Device mandatory features and extension dependencies](../vulkan14-1216/cooling17/reasons/info.log) passed. Full conformance is separate. |
| SPIR-V assembly | ✅ Passed on Pi | [4,400 passing rows](vk-counts.log) under `dEQP-VK.spirv_assembly` in groups 0–2. The count does not establish every SPIR-V 1.6 operation. |
| Timeline semaphores | ✅ Passed on Pi | [218 passing synchronization rows](vk-counts.log) naming timeline semaphores. |
| Mipmapping | ✅ Passed on Pi | [1,020 passing pipeline rows](vk-counts.log) with mipmap in the name. The 8,192-wide sampler incident is recorded separately. |
| Multiple independent queues | 🔴 Unavailable | [One queue](../vulkan14-1216/cooling17/reasons/info.log) supports graphics, compute and transfers. |
| Vulkan partial clears | ✅ Passed on Pi | The original driver could lose shader inputs containing zeros. [The patch](vk/0011-v3dv-push-constant-extent.patch) saves a newly written range even when the bytes already match. The [Pi output](physical/readback.log) matched both references. |
| Geometry and tessellation | ✅ Passed on Pi | Selected [geometry](../mesa-match/forty-second/DEVICE.md) and [indexed tessellation](../mesa-match/verify0a-1216/RESULT.md) checks passed. This is GL and ES evidence. |
| Derivative control | 🟡 In progress | [316 Vulkan cases passed and 18 were unsupported](../mesa-match/gradient-review-1217/RESULT.md). The 116 matched passing pairs had identical expected results and tolerances, so they cannot distinguish fine from ordinary derivatives. A [separate test](../mesa-match/gradient-guard-1217/RESULT.md) is prepared. |
| Shader sample counts | 🟡 In progress | [Private Mesa change](build/queries.patch) exposes [the sample-count extension](https://registry.khronos.org/OpenGL/extensions/ARB/ARB_shader_texture_image_samples.txt) for the supplied V3D path. Hardware output remains open. |
| 16K textures and renderbuffers | 🟡 In progress | [120/120 restricted cubemap view ranges](../mesa-match/cubemix-1217/RESULT.md) worked offline on a different build. General format support, rendering and memory validation remain open. |
| Maximum cooling | ✅ Passed during reviewed groups | All [7,867 full-drive and cooldown samples](../vulkan14-1216/cooling17/groups/through-02.md) were 255/255 and state 4. The Pi did not report fan RPM. |
| Performance against stock | 🟡 In progress | M5 CPU timing, software pixels and shader instruction counts cannot establish a Pi frame rate. |
| Full Khronos conformance | ⚪ Deferred | [Focused development tests only](../vulkan14-1216/CURRENT-TEST-PLAN.md) until each port is complete. |

The counts by feature are subsets of the reviewed Vulkan groups. They count passing entries with the indicated names, exclude unsupported entries, and can overlap. They have no effect on the totals above.

### Desktop OpenGL version by version

Each row requires all earlier levels. This uses the [actual Mesa version selector inventory](../mesa-match/inventory46-1217/INVENTORY.md) and the [new forward build's capabilities](first/changed.caps). A capability check alone cannot establish rendering correctness.

On the M5 the [combined driver](joint2/pairgl.caps) accepted explicit GL 4.0 and ES 3.2 context requests. It rejected all six requests from 4.1 through 4.6. The new sample query extension raises the desktop extension count from 189 to 190. The ES list stays at 149. Extension counts measure advertised interfaces only.

| Core version | GLSL required | Status | Remaining work |
|---|---:|---|---|
| 4.0 | 4.00 | 🟢 Working and tested on Pi | Selected tests passed. Full GL CTS deferred. |
| 4.1 | 4.10 | 🟡 In progress | First blocked level. General 2D texture and renderbuffer limits must rise from 4,096 to 16,384, cube mip levels from 13 to 15. Verify shader precision and GLSL 4.10. |
| 4.2 | 4.20 | 🟡 In progress | Earlier requirements and GLSL 4.20. The measured selector listed no additional failed feature check. |
| 4.3 | 4.30 | 🟡 In progress | Earlier requirements and GLSL 4.30. Test compute and storage across linked stages. |
| 4.4 | 4.40 | 🟡 In progress | Enhanced layouts, including component placement and captured arrays. [Selected fixes](../mesa-match/capturecols46-1217/RESULT.md) remain private. |
| 4.5 | 4.50 | 🟡 In progress | Cull distance, derivative control and hardware validation of shader sample counts. |
| 4.6 | 4.60 | 🟡 In progress | Public SPIR-V import, SPIR-V extension reporting and transform-feedback overflow queries. Validate draw parameters and indirect counts together with the earlier changes. |

On a separate development branch, [two linker fixes](../mesa-match/block46-1217/RESULT.md) corrected how shader outputs share locations and how padding counts toward the size of a captured vertex. The M5 reproduced 192 incorrect links out of 576 before the fixes and zero afterward. Reverting the fixes restored all 192 errors. These changes are outside the combined build. No Pi pixel result has been credited to them.

## 5. Installed software and development builds

The installed column describes the last verified Command OS configuration from operator records. A private test selects its own libraries for one process. Replacing the system driver requires a separate decision.

| Component | Version or build | Where verified |
|---|---|---|
| Linux kernel | 7.4.0-rc6-command-pi5-r26 | [Pi recovery admission](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/cooling-floor-02/sequence-m03-2fddcc61/f03x/admit1.log) |
| Default Mesa | 27.0.0-devel, git 5040b58efe | [Installed graphics link](../../../pi-desktop-02-reverse-1215/vulkan14-1216-02/HANDOFF.md) points to `/opt/command-os/mesa-command`. |
| Earlier installed-context captures | Desktop GL 3.1 with GLSL 1.40 and ES 3.1 | [Desktop log](../../../pi-desktop-02-reverse-1215/ab250.log) and [ES log](../../../pi-desktop-02-reverse-1215/xwl345.log). These show the contexts requested in those runs. |
| V3DV baseline | `bccb7893` | Historical private Pi Vulkan package for the reviewed groups. |
| V3DV partial-clear fix | `bd0e706d` | Private ARM64 build. The [protected Pi check](Hardware.md) passed. |
| V3D GL / ES regression build | `006215b5` | [Physical voting checks](../mesa-match/voteguard-1216-review/reset-fix/RESULT.md) on GL 4.0 and ES 3.2. |
| V3D GL development | `1d532bbc` → `d1e0c0b1` | [Private M5 command recording](first/changed.out) and separate software reference. No system selection changed. |

### New checks on the M5

**Vulkan.** [The C++ test](vk/ranges.cpp) links the actual ARM64 driver code. It covers 2,080 aligned offset and size combinations in the internal 256-byte storage, four application data patterns and three internal write sizes. It checks only the words the application wrote. The 256-byte storage test is internal and makes no claim about a public device limit.

| M5 command recording | Original | Patched | Reverted | Reapplied |
|---|---:|---:|---:|---:|
| Incorrect recorded extent in 24,960 cases | [12,288](vk2/base.out) | [0](vk2/fixed.out) | [12,288](vk2/reverse.out) | [0](vk2/repeat.out) |
| Corrupted application data in 24,960 cases | 4,532 | 0 | 4,532 | 0 |
| Corrupted data with a 16-byte clear in 8,320 cases | 436 | 0 | 436 | 0 |

All four runs examined 817,248 application words each. [Eager linking](vk2/fixed.load) resolved 27 objects. The [first test prediction](vk1.log) overcounted the failing nonzero-prefix cases by 63. A write starting at offset zero changes the first word and forces a normal write. The corrected model counts only zero tails starting after that word. The driver patch did not change between attempts.

The earlier [five public Vulkan recordings](../mesa-match/submit40-1217/RESULT.md) went from three errors to zero, then back to three on reversal. The [ten software-rendered controls](../mesa-match/pix40-1217/RESULT.md) verify 640 shader pixels, 350 cleared pixels, 9,250 background pixels and 5,120 guard bytes. The [physical Pi test](Hardware.md) confirmed every value. The original failing driver was exercised offline only for this comparison.

**OpenGL.** The [public shader test](build/query.cpp) covers signed, unsigned and floating-point multisample textures and images, 2D and array targets, constant and variable selection, and binding swaps. The old driver [refused all 12 feature checks](first/initial.out). The [new driver](first/changed.out) linked 18 complete programs and recorded 72 draws. [Reversal](first/undo.out) restored the refusals. [Reapplication](first/repeat.out) restored the successful command sequence. The reported core version stayed 4.0. No version override was used.

[Software reference run one](ref1/ref1.out) and [run two](ref1/ref2.out) each matched 1,152 pixels. The offline V3D environment has no GPU. It recorded [72 fence export errors](first/changed.err) and produced no verified pixels. Any such error on the Pi disqualifies the run. Both sample requests returned four samples, so width changes demonstrate which resource was selected but do not prove that the hardware distinguishes one sample from four.

### One combined source build

The [private source patch](deliver2/Pi5.patch) applies to Command Mesa `5040b58efe`. It combines 129 file changes. I [rebuilt and reversed it](deliver2.log) on the M5. Both ARM64 libraries reproduced the first combined build byte for byte. The combined Vulkan library is `5f3ef4e1`, distinct from the isolated `bd0e706d` fix and the earlier Pi test build. The [combined library](joint2/pairvk.out) passed all 24,960 command recording checks. The GL library still reports [4.0 core and ES 3.2](joint2/pairgl.caps).

The [independent GL reader](verify/pass.log) matched 288 recorded resource bindings, including 96 sample count, 96 texture width and 96 image width observations. It rejected 2,970 corrupted inputs. [Build notes and exact driver hashes](BUILD.md) separate these results from the hardware review.

**Pi test preparation.** The [protected 72-draw client](FOCUSED.md) checks that every draw replaces a sentinel, with 217 ordered GPU reset observations. Two separately compiled binaries matched. The [M5 reference](guardref1/ref1.out) verified the sentinel version twice. The protected client correctly refused to run without a Pi render device. No result from this client has been counted as a Pi pass.

## 6. What remains

| Priority | Next acceptance check | Status |
|---|---|---|
| 1 | Repeat the proven [standalone Vulkan check](Hardware.md) on a reviewed combined build. The combined Vulkan library has a different hash because the shared compiler changed. | 🟡 Pending |
| 2 | Confirm real multisample results, rebinds and stage behavior on V3D. Keep the separately validated desktop GL and ES builds available for comparisons. | 🟡 In progress |
| 3 | Finish general 16K texture and renderbuffer support plus shader precision. Validate each GL level through 4.6 without forcing version strings. | 🟡 In progress |
| 4 | Check desktop presentation, recovery, memory stability and performance against stock on a single release candidate. | 🟡 Pending |
| 5 | Run the applicable Vulkan, GL and ES suites from the beginning on the final pinned builds. | ⚪ Deferred |

