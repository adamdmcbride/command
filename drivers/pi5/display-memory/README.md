# Pi 5 display memory on r26

This opt-in experiment keeps an individual client's anonymous allocations away from the memory node that holds the 64 MiB contiguous memory allocator (CMA) pool. It leaves VC4, V3D, clocks, RAM speed, the compositor and boot configuration alone. Nothing here is installed by image assembly.

## Where to apply it

Use a disposable, non-DRM client in an isolated system service for comparison. The [service drop-in](systemd/40-client-memory.conf) sets [AllowedMemoryNodes](https://man7.org/linux/man-pages/man5/systemd.resource-control.5.html) to 1–7. This restricts the service and its descendants to seven of eight nodes for ordinary allocations. It can reduce available memory and change locality. Keep the system slice, existing desktops, game, system services and display drivers outside the experiment.

The [r13 patch](../../valve-kernel/patches/r13-numa-interleave/0001-mempolicy-numa_policy-interleave.patch) retained in r26 makes set_mempolicy return success without changing policy under numa_policy=interleave. The trial uses the [cgroup v2 cpuset controller](https://docs.kernel.org/admin-guide/cgroup-v2.html#cpuset) instead. It prevents new pressure by the scoped client. It cannot remove allocations held by other processes.

Build off the Pi with a matching ARM64 Linux toolchain. Run `cargo test --locked --offline`, `cargo clippy --locked --offline --all-targets -- -D warnings` and `cargo build --locked --offline --release --target aarch64-unknown-linux-gnu` here. Inspect the resulting loader and test it against the target userspace before any trial.

For a reviewed, temporary integration provide the binary at the path in the drop-in or adjust the path in a private copy. Use a fresh unit under /run with no restart loop. Before applying the policy confirm r26, 4 KiB pages, eight online memory nodes, the complete pool on node 0, 64 MiB total, working cpuset delegation and an unrestricted control with Mems_allowed_list 0-7. The Rust pre-start check verifies that the effective mask is 1-7 and that visible free CMA is on node 0. Run `command-display-memory --check-client PID` against the actual process after any PAM or session transition. A process can change groups after the check. No free pages or inaccessible metadata yields a hold.

Compare unrestricted, restricted and fresh unrestricted processes with identical input and display state. Record the effective mask, client pages per node, CmaFree, cma_alloc_fail, client results and system health before, during and after each run. Stop on new failures, display changes or incomplete recovery. End the disposable client and remove its runtime unit and drop-in before the final control. Verify the group is gone, clients have exited, original display and locks have returned, and compare against the same idle baseline. A live mask expansion left a seven-node policy in one VM test, so always use a fresh process for rollback.

## Bounded comparison client

Build the separate non-DRM example off-device with `cargo build --locked --offline --target aarch64-unknown-linux-gnu --release --example client`. It has no policy setter. Run as an unprivileged user in a fresh service for each sample, after operator clearance. Use the argument `stock` on both unrestricted controls and `client` in the restricted service. Apply the drop-in only to the middle unit. Use a private temporary path, a time limit, no restart and a quiet, identical desktop. Remove all three units and staged files after the trial.

Each sample checks the task's effective memory nodes, requests huge pages on a single 16 MiB anonymous mapping, writes each 4 KiB page, queries its actual node and unmaps the region. It checks available memory before starting and samples CMA after every 2 MiB touched. It refuses to start below 10,752 KiB free CMA and aborts on an observed reading below 8,192 KiB, excess node-zero pages or an increased failure count. These are sampling stops, not guarantees against transient pressure. Include process overhead in the service budget. The full steady-state return, original failure count and unchanged display must be verified externally between samples, including after process exit. A flat control gives no evidence of CMA saved.

## Separate KWin preflight

For serialized single-display trials after the VC4 udev wait and before any compositor starts, run `command-display-memory EDID_SHA256 SEED_SHA256 [REWRITE_SHA256]` as the desktop user. Supply trusted local digests for the monitor and both reviewed versions of kwinoutputconfig.json. The check resolves the by-path card, requires only HDMI-A-2 with the pinned 1080p60 profile and refuses known active compositors. A VT switch alone can leave buffers allocated. This check has no lock, cannot rule out other DRM clients, and cannot guarantee the first mode or protect against later hotplug.

The conservative preflight requires 47,628 KiB free before launch. That covers two observed 8,104 KiB buffers, two 20 KiB cursors and a 31,380 KiB recovery reference. This estimate excludes nested clients and says nothing about fragmentation. Keep this diagnostic out of automatic boot and fallback paths until independently verified. Never compare a loaded desktop sample with an idle return as evidence of recovery.

## Diskless regression

[qemu/placement.cpp](qemu/placement.cpp) is a dedicated AArch64 test init. Use an empty initramfs with /sys, /lib containing the matching loader, libc and libgcc_s, /usr/lib pointing to ../lib, and the release binary at /guard. Compile the test with Clang targeting aarch64-linux-gnu, -O2 -ffreestanding -fno-exceptions -fno-rtti -fno-stack-protector -Wall -Wextra -Werror. Link with ld.lld -m aarch64elf --dynamic-linker=/lib/ld-linux-aarch64.so.1 against the guest libc.so.6 as /init. Pack the tree in newc format.

Use the verified r26 kernel with SHA-256 c689d6eb92ca4b9b25d6bd75a1e211ff8b7f06ce55caf6b8e5dcf5921b25ed53. This memory range is specific to QEMU virt.

```text
qemu-system-aarch64 -no-user-config -machine virt,gic-version=2 -cpu cortex-a76 -accel tcg -smp 1 -m 1792 -nodefaults -display none -serial stdio -monitor none -no-reboot -nic none -kernel kernel8.img -initrd numa.cpio -append 'console=ttyAMA0 rdinit=/init panic=-1 cma=64M@1024M-1248M numa=fake=8 numa_policy=interleave -- --qemu-r26-placement'
```

Require a 64 MiB reservation inside node 0, a client hold, acceptance and hold, PLACEMENT_PASS and clean power-down. The test faults 112 MiB in each child and queries all 28,672 pages. Both unrestricted controls must consume at least 8 MiB of free CMA. The scoped case must place zero pages on node 0 and lose at most 256 KiB of free CMA. This exercises the kernel controller directly. The systemd unit, physical allocator, desktop and graphics workload still need independent checks.

For the second regression build [the 16 MiB example](examples/client.rs)
for the same target with `cargo build --release --locked --example client`.
Place the executable at `/client` with execute permission for UID 1000.
Replace the final guest argument with `--qemu-r26-client`. PID 1 checks
the same three placement policies, launching the example with UID and GID
1000 each time. Require a successful stock, restricted and fresh stock run,
zero node-0 pages in the restricted run, no allocation failures, and
`PLACEMENT_PASS`. Compare the 4,096 pages per run with the policy. The
free CMA minimum is a system-wide observation.
