# Haswell compatibility report

## Which translator can run here?

A recorded Intel Iris 5100 HasVK device query reported Vulkan 1.2 with shaderInt64 and bufferDeviceAddress both false. This describes the tested backend. A 64-bit host executable does not establish either GPU capability.

The [metal2vulkan device constructor](https://github.com/steelbrain/metal2vulkan/blob/88dec0fc4b5921f9caf891d4cd4775571c7bed53/crates/metal2vulkan/src/device/derive.rs#L55-L106) checks both features before translating a stage. A minimal vertex probe reproduced the following behavior at the pinned revision.

| shaderInt64 | bufferDeviceAddress | Offline compiler result |
|---|---|---|
| Off | Off | Refused during device creation |
| On | Off | Refused during device creation |
| Off | On | Refused during device creation |
| On | On | Vertex output passed spirv-val |

The four profiles are hypothetical compiler inputs. The probe never creates a Vulkan device or changes the capabilities reported to applications.

### Reproduce on macOS

Use Xcode with the Metal toolchain, Python 3.9 or later, rustup, Git, and spirv-val on PATH. Build the CLI from a clean, separate checkout. The upstream toolchain file selects a dated Rust nightly.

```sh
git clone https://github.com/steelbrain/metal2vulkan.git ../metal2vulkan
git -C ../metal2vulkan checkout --detach 88dec0fc4b5921f9caf891d4cd4775571c7bed53
(cd ../metal2vulkan && cargo build --features cli --bin metal2vulkan)
python3 tools/check_translator.py ../metal2vulkan
```

The current working research translator uses fixed descriptor bindings. Keep that path while evaluating a separate upstream mode for shaders with known resources, bounded offsets and no arbitrary device pointers. Such a mode must reject unsupported pointer arithmetic, aliasing and resource indexing. The default upstream feature requirements should remain intact.

## Local integration measurements

An independent test harness inserted the half predicate pass before widening and used the loop proof as a fallback after widening. It replayed a fixed set of 156 graphics stages from QuartzCore on macOS Tahoe 25G342. The 24 compute entries in the same library were out of scope. Proprietary inputs and the private integration harness are excluded from this source package.

| Check | Observation |
|---|---|
| Previous translator | 133 of 156 accepted |
| With both passes | 135 of 156 accepted |
| Previous successful outputs | All 133 byte-identical on the M5 |
| SPIR-V validation | All 135 outputs passed Vulkan 1.2 validation |
| M5, sanitized M5 and Intel x86-64 | Identical per-stage acceptance and binding reports |

Sanitizers covered the replay code and the new passes. The prebuilt SPIRV-Tools library was outside sanitizer coverage. The two extra stages passed the separate Intel run below. Fifteen fragment and six vertex stages remain rejected. Multi-attachment passes need matching render targets and synchronization. A compiler change alone cannot provide those resources.

## System integration

WindowServer previously rejected an experimental ad hoc signed plug-in during library validation. The protected host and the plug-in have separate signing requirements. A successful local signature check cannot predict a successful load. See [Apple's library validation documentation](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation).

On a Mac, run `python3 tools/inspect_signatures.py /path/to/candidate.bundle` to display selected signing fields without loading the bundle. Exit 2 indicates expected rejection of an ad hoc candidate by a host with library validation. Exit 3 is inconclusive. Other errors indicate failed inspection. No result certifies eligibility.

A supported route for third-party Metal providers remains unresolved. Desktop acceleration requires an accepted provider, actual compositor submissions, synchronized frames reaching the display and successful recovery. Offscreen rendering only proves the tested workload.

## Initial offscreen regression run

The private Apple M5 Max build used Mesa KosmicKrisp and passed 400 offscreen frames. These comprised 80 composites, 160 glass frames and 160 frames across both newly accepted stages. For the new stages, an independent CPU reference checked 576,000 RG16 unsigned coordinate pairs in guarded 60 by 60 regions. Tests included empty inputs and sparse seeds at step sizes zero, one and two. The harness uses distinct float and half parameter layouts. Competing seeds and ties remain untested. The 2013 Intel machine ran the compiler replay only in this round.

## Intel hardware follow-up

The 2013 MacBook Pro 11,1 ran the two additional fragment stages against the local QuartzCore library. The reference used Apple Iris. An isolated boot used XeGfx 0.3.8 with XeGfxAccel 0.9.12 and Mesa HasVK. The Apple M5 Max ran the same workload using Mesa KosmicKrisp. Each of the two stages passed 120 frames on all three paths. Full-frame hashes matched for every frame, including an additional reference run after recovery.

For each precision the CPU checked 432,000 interior coordinate pairs plus clear borders and padding. The 120 frames included 40 with competing candidates and 85,680 nearest-distance ties across all pixels. Tests used a uniform alpha texture. Shaders remain subject to untested inputs and resource combinations.

A separate headless test on XeGfx transferred 120 full-size 2560 × 1600 frames to an unprivileged process through three IOSurfaces. All 491,520,000 pixels checked out and all slots returned. The producer used a staging copy. After the first use of each slot, median writer time was 17.535 ms, above a 60 Hz refresh interval. These measurements exclude physical presentation.

WindowServer crashed repeatedly in the Core Animation OpenGL fallback after the offscreen tests. The XeGfx plug-in was private to the test process. The operating system recovered with the previous Apple graphics stack. Full desktop integration is unverified and the experimental driver is unsuitable for production. The local hardware harness and its proprietary dependencies are separate from this repository.

## Identifying the active graphics provider

Run `bash tools/graphics_status.sh` locally on macOS. The tool reports selected patch manifest entries, signing identities, accelerator registrations and known Metal images in WindowServer's executable mapping list. It only reads metadata. Process visibility may require administrator access. Exit code 3 means that inspection was inconclusive. A mapping is evidence of a loaded image. Proving desktop acceleration also requires attributable GPU work and completed presentation.

On the 2013 Retina MacBook Pro with Tahoe 25G342, the recorded [Haswell patch set](https://github.com/dortania/OpenCore-Legacy-Patcher/blob/410815b2efe6a3301652bc8b741b60dd5e09f387/opencore_legacy_patcher/sys_patch/patchsets/hardware/graphics/intel_haswell.py#L70-L103) matched the installed 12.7.6-3802-24 bundle. WindowServer mapped the Intel image carrying the OpenCore Legacy Patcher Software Signing identity from [PatcherSupportPkg 2.0.10](https://github.com/dortania/PatcherSupportPkg/blob/694592c8eb8c9a41679debd84ceeaefd948c8d6b/ci.py#L216-L225). This observation does not determine which trust checks admitted it. A separate clean [WTLIntelGfx release build](https://github.com/watchthelight-labs/WTLIntelGfx/blob/137618a55b8ae067b44596a7fe759c25b5f1a99b/build/build_plugin.sh#L11-L20) produced an ad hoc signed Intel plug-in. Its signature alone does not resolve library validation on the test Mac.

## Logical buffer indexing on Haswell

The Metal compute path can keep ordinary storage descriptors for a narrow case. The input must already use logical addressing. Call `fold_buffer_indices` on validated compute SPIR-V before converting buffer descriptors to physical addresses. Pass an upper bound for every storage descriptor range, enforce that bound on each bind and check descriptor alignment and size. The upper bound must be at most 2,147,483,647 bytes. The caller remains responsible for the shader's in-bounds access contract.

The fold recognizes an unsigned 32-bit index widened immediately for a final in-bounds array access through a direct storage-buffer variable with a single runtime-array member. Every valid element in the allowed range fits a positive signed 32-bit index or zero. The fold preserves the logical addressing model and removes redundant conversions. Any surviving use of the wide type or conversion must prevent the rewrite. The output must pass Vulkan 1.2 validation before the caller receives it. A physical pointer or an arbitrary 64-bit calculation still requires appropriate hardware or another implementation.

In a restricted hardware probe on Iris 5100, clpeak's scalar global bandwidth and FP32 kernels failed pipeline creation with physical addressing. The logical version ran 68 times per kernel and passed the output checks. This used offline Metal kernels from clpeak revision 3891be65fc904c75ec00c0a6d37e954da1603e90 in a separate harness. Standard Metal discovery and desktop acceleration are outside this test.

## Compute descriptor selection

Call `compute_sets` once on the final SPIR-V when building a compute pipeline. The module must validate for Vulkan 1.2 and use logical GLSL450 addressing. The analysis covers declarations across every entry point. It returns `none` when no descriptor resources are declared and `first` when all such resources explicitly use set zero. Invalid modules, additional sets, non-compute stages and unsupported decorations or storage classes retain the full binding path. A full result never authorizes an invalid module for execution.

Keep full binding when the provider uses a separate heap or cannot track its bindings. For each bound set supply the dynamic offsets its layout expects. Preserve push constants and pipeline layout compatibility. The private provider also grows descriptor allocations from one set to the existing batch cap as the command expands.

In a same-boot comparison on Iris 5100 with XeGfx 0.3.11, switching both changes on reduced median empty dispatch time from 0.7563 to 0.2151 ms and single offscreen frame time from 2.0897 to 1.9308 ms. The single-frame 99th percentile increased from 3.0114 to 3.9609 ms. The test alternated the old and new behavior in one binary, with 128 measured dispatches and 1,200 frames per configuration. It did not isolate the effect of each change or measure desktop presentation.
