# Experimental V3D memory binding for Command OS

This is a lab extension to Linux 7.4-rc6 Command Pi 5 r26. The deployed kernel, firmware, Mesa driver and game launchers stay unchanged. The kernel feature defaults off. The test patch belongs only in a diskless QEMU build.

## What it implements

- `CONFIG_DRM_V3D_GPUVM=y` requires built-in V3D and selects DRM GPUVM. One DRM GPUVM tracks the existing device-wide address space. The kernel chooses addresses with drm_mm and checks each allocated range against the GPUVM tree. The existing GEM reservation and job-fencing paths remain in use.
- Private capability `0x434d0001` must return version 1. A client can create a deferred GEM buffer with flag 1, map it on the CPU and bind the entire buffer once with driver ioctl `0x0e`. Input flags and offset must both be zero. The result is a byte address. GET_BO_OFFSET recovers the address if response copying fails. A competing bind sees EALREADY.
- A deferred buffer reserves its address before pinning. A pin failure releases the range for retry. The driver holds runtime power through installation and flush. Publication uses release/acquire. Address queries, regular job lookups, TFU and indirect CSD reject unbound handles. Deferred objects refuse PRIME export for their lifetime. This does not block every form of GEM sharing.
- The last object reference controls release. Users cannot select an address, replace a mapping or explicitly unbind an in-flight object. Raw addresses in command streams are outside the handle checks. There is no per-process isolation, sparse binding, eviction of live GPU resources or shared virtual memory.
- Mesa uses the new path only for fresh private V3DV allocations when the logical device has a positive probe, real hardware version 71 and the process explicitly sets `V3DV_COMMAND_VM_BIND=1`. The simulator and shim retain legacy behavior. Cache hits keep their mappings. Failed binds close the unpublished handle. By default the allocation fails. Imports and public allocations retain the existing path. The private kernel and Mesa headers retain their distinct TFU details.

### Recovery after a failed invalidation

If installation times out, the kernel keeps the mapping unpublished. A retry on that handle fails with EIO. On final release of a mapped deferred buffer, the kernel clears its page table entries and requires a powered flush. If that flush or the power request fails, the driver retains the address reservations, accounting, pinned memory and DMA mappings. The destructor already owns the object at reference count zero. It never takes a new GEM reference.

With GPUVM enabled the driver creates the platform statistics group before registering the DRM device. Registration failure removes the group. This avoids unwinding a published render node on a subsequent statistics setup failure. The software mock exercises a different registration path.

A new eligible bind attempts one synchronous flush of the retained list before allocating. A failed drain leaves the new handle unbound and eligible for another attempt. A successful drain detaches only the covered entries, then frees them outside the list lock. If no new bind arrives the memory stays reserved. Close after device removal puts the object on a separate list that cannot be drained. This intentionally retains memory on unsupported removal.

### Reclaiming idle Mesa buffers

An additional process option `V3DV_COMMAND_VM_BIND_RETRY=1` enables one recovery attempt when a private VM_BIND fails with ENOSPC or ENOMEM. It requires successful close of the unpublished handle. Under the BO cache lock Mesa polls private, unreferenced, non-imported entries with zero timeout. Busy entries and failed polls stay cached. Only after at least one successful eviction and no close failures may Mesa create and bind one fresh object. A failed second CREATE cannot trigger a cache flush. The original first CREATE failure policy and ordinary cache aging are unchanged. A poll can still cost CPU time and closing a handle does not guarantee immediate recovery of a contiguous address range.

The opt-in currently binds immediately after creating a fresh private buffer. It adds a syscall. A lower memory peak or higher frame rate would need separate evidence. The [kernel VM_BIND design](https://docs.kernel.org/gpu/drm-vm-bind-async.html) covers a wider asynchronous interface.

## Reproduce the source checks

Use the Command r26 tree based on Linux `292ac9b693fa0ccb541abb54c60a8507507ce364` and Mesa `5040b58efe5f8b3894ef58aafa6b9ea67698f25f`. Run from this directory with Git, a C11 compiler and Python 3.9 or newer.

```sh
python3 -IB verify.py --kernel "$R26" --mesa "$MESA"
```

The verifier copies only the touched files, checks [input and output hashes](inputs.json), applies and reverses each patch and runs the extracted Mesa allocator with simulated ioctl responses. It checks the pinned files, leaving full-tree identity to the build. Use a clean external temporary directory. Never mix the QEMU patch into a deployable tree.

For an isolated build, use separate, immutable source inputs and private writable overlays for each build. Start with the full r26 configuration. Apply [kernel.patch](kernel.patch) at the Linux root, compile V3D once with the feature off and verify that the bind symbol is absent. Enable only DRM_V3D_GPUVM using scripts/config, run olddefconfig and check that DRM_GPUVM is the only additional selection. Build Image.gz with ARM64 LLVM 19 and the existing Cortex-A76 flags. In a separate copy apply [the test patch](tests/qemu.patch) **after** kernel.patch and rebuild the guest image. The two enabled configurations must match. Require `v3d_vm_bind_ioctl` in both and `v3d_gpuvm_mock_driver` only in the guest with the mock.

Apply [mesa.patch](mesa.patch) in a private Mesa tree. Rebuild the whole affected V3DV target with the same release A76 configuration, including all users of the changed device header. Preserve the original ICD. Check linked dependencies and build options against an unchanged control.

## Verified results

The builder checked all 138 modified r26 paths, compiled V3D with the feature disabled and linked two enabled images. The [four ARM64 boots](tests/qemu/verified.json) cover the main image, disabled mock, registration failure and enabled mock. The enabled guest exercised eight races with four binders, exhaustion of a 16 MiB address space, failed pin and retry, power accounting, CPU mapping, software PTEs, PRIME and VMA lifetime, failed installation and close, and two withheld buffers surviving a failed drain. Its final check requires empty retirement and stranded lists, zero mapped-buffer accounting, no allocated ranges, no GPUVM mappings and a clear software page table.

The Mesa unit tests cover 19 pressure cases with simulated responses. In [two further ARM64 boots](tests/qemu/README.md#mesa-allocator-and-kernel-together), the extracted Mesa allocator issued Linux ioctls to the mock. Each run reclaimed an idle 8 MiB cache entry after a failed 9 MiB allocation, retried once, reused the released address range and verified a separate live mapping byte for byte. All 15 handles closed. This verifies the idle cache path with no GPU jobs. It leaves live resource eviction, shared virtual memory and sparse binding open.

The mock skips MMIO and GPU submission. It cannot validate actual DMA, coherency, TLB behavior, reset, job lifetimes or display output. The experimental build suppresses manual driver unbinding. A production path still needs to stop all producers, quiesce jobs and preserve device resources through late releases. Ordinary and imported buffer paths retain their original flush behavior. Test those paths, reset and removal independently. Repeated invalidation failures can retain memory indefinitely.

Neither guest image is suitable for the Pi. A physical candidate needs a distinct kernel release, matching modules, a separately verified boot slot with sufficient space, one exclusive operator and tested rollback. Keep r26 and the recovery system available.

For the first hardware comparison use the same player, race, physics trace, CMA, display route and AA. Start with opt-out, check unsupported-kernel fallback, then compare opt-in and restored opt-out. Verify successful binds per fresh private allocation, zero cache rebinds, allocation pressure, reset counters, matching captures and [frame pacing](../../performance/sliptide/README.md) before considering any default change.

### Reset and power containment

Run `python3 -IB verify.py --kernel "$R26" --power strict` with Clang installed. The [offline replay](tests/power/README.md) compiles selected driver functions with simulated hardware responses at the kernel-only patch stage. It checks the original, feature-disabled and enabled paths. `--power replay` verifies that the recorded failures reproduce. Strict mode exits 2 while the containment checks fail.

All three variants matched ten controls and failed the same 19 injected schedules per variant. The tests observed continued initialization or job resubmission after an error, successful suspend after a timeout and release of DMA storage after suspend failed. On the enabled dirty removal path, the page table remained allocated while scratch memory was released. These observations come from forced branches in host tests. They give neither hardware failure rates nor evidence of actual Pi memory corruption.

Keep the experiment off the physical device. Prove that producers and outstanding jobs are stopped, that a failed table setup cannot restart work, and that storage and device lifetime survive any unconfirmed stop before attempting a physical boot.
