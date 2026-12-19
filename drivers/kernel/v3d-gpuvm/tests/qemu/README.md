# ARM64 regression

Use the [two independent kernel builds](../../README.md) on an off-device host. Never install the mock image on a Pi. QEMU runs with TCG and two virtual Cortex-A76 CPUs, with no network interface, disk or host GPU. The mock has software page tables, a 16 MiB VA test limit and no command submission.

Start in this directory. Set `LINUX` to the absolute kernel tree with kernel.patch applied, `ZIG` to the absolute Zig 0.17.1 executable with its bundled Linux headers, and `WORK` to an unused absolute directory outside all repositories. The builder creates the directory. It builds static musl ARM64 files, verifies the UAPI and binary hashes, then checks the guest log reader against synthetic cases. The tester only runs in the guest.

```sh
set -eu
sh build.sh "$ZIG" "$LINUX" "$WORK"
```

For the recorded experiment the kernel and mock image hashes are in [verified.json](verified.json). Verify original build inputs, outputs and exit status independently. Set `OUT` to that build output directory and `MAIN_SHA` and `MOCK_SHA` to the verified compressed image hashes. Put qemu-system-aarch64 on PATH. Use a fresh destination per mode.

```sh
set -eu
set -- --source-root "$(cd ../../../../.. && pwd -P)" \
  --init "$WORK/init" --tester "$WORK/tester" \
  --main-patch ../../kernel.patch --mock-patch ../qemu.patch
python3 -IB run.py "$@" --mode main --image "$OUT/main.Image.gz" \
  --image-sha "$MAIN_SHA" --scratch "$WORK/main"
for mode in off regfail on; do
  python3 -IB run.py "$@" --mode "$mode" --image "$OUT/mock.Image.gz" \
    --image-sha "$MOCK_SHA" --scratch "$WORK/$mode"
done
python3 -IB report.py --init "$WORK/init" --tester "$WORK/tester" "$OUT" "$WORK/main" "$WORK/off" "$WORK/regfail" "$WORK/on"
```

The main build omits the mock. The off boot leaves the mock disabled. The registration failure boot requires the injected cancellation and cleanup. None may expose a render node or leave a mock parent. Only the on boot may register a device, and it checks the parent, major and minor, driver version, test result and poweroff. The `enospc=24` field means a test request of 2²⁴ bytes. The test measures the mock limit only.

The report checks input identity, boot commands, kernel images, log hashes, results and a common initramfs. It reconstructs the guest archive from the pinned static binaries and compares all uncompressed bytes. Console hashes can differ between runs because they include kernel timestamps.

## Kernel fault and release checks

The phase 4 mock keeps driver version 3.0.0 and uses the unchanged single-node init. The tester performs healthy control binds and serially injects close flush timeout, drain timeout, failed insert and PM failure in the same boot. It must verify quarantine and recovery before reporting success. The earlier legacy, deferred, race, allocation failure and PM checks remain required. V2 success lines and driver versions are rejected. A pass covers software bookkeeping in QEMU only. It does not demonstrate real GPU invalidation or cache coherency.

The on boot requires exactly one `[drm] *ERROR* MMU flush timeout` after tester dispatch and before its PASS line. The runner accepts the bare DRM message or the same message prefixed by the test root device `v3d-gpuvm-test:`. It preserves the full raw log. Missing, misplaced or repeated diagnostics, other devices, unrelated DRM errors and any such errors in negative boots fail verification. The close and drain injections check errno and retained mappings inside the tester. They do not emit that insert diagnostic.

The guest also requires `multi_retire=1`. Control 8 verifies two retained reservations with cleared PTEs, including after a failed drain. The successful retry must empty the list while a competing legacy mapping remains usable. These retire and drain operations must not add a second install diagnostic.

Control 9 checks the retired and stranded lists, BO counters, allocation ranges, GPUVM mappings and all software page table entries. This snapshot only checks mapped resources. A never-bound deferred handle can pass, so close tracking remains separate. The test requires EBUSY with a live mapping, EINVAL for a nonzero handle, and successful zero-time WAIT_BO on a healthy bind and after a pin failure and retry. The final marker must include quiescent=1. The synthetic registration failure exercises the mock cleanup path only. It cannot validate real platform device probe or removal.

## Mesa allocator and kernel together

The four boots above use the kernel exerciser. A separate guest builds Mesa's actual capability probe, private allocation and release code from the four pinned, patched files. The small [client](guest.c) supplies the surrounding device structure and cache bookkeeping. It checks the software render node, issues real Linux ioctls, maps and rereads 8 KiB buffers and verifies software page table entries and release. It does not load the Vulkan driver or issue GPU jobs.

For this optional check use the exact mock image and QEMU binary recorded in verified.json. Use `PATCHED_MESA` for the Mesa tree after mesa.patch, `WORK/init` from build.sh, and unused external directories for the new build and boot. The runner only boots the diskless guest. Replay reads the saved evidence without running QEMU.

```sh
python3 -IB mesa_guest.py build "$WORK/allocator" --mesa "$PATCHED_MESA" --zig "$ZIG"
python3 -IB mesa_guest.py boot "$WORK/allocator" --init "$WORK/init" \
    --image "$OUT/mock.Image.gz" --guest "$WORK/allocator-boot"
python3 -IB mesa_guest.py replay "$WORK/allocator" --init "$WORK/init" \
    --guest "$WORK/allocator-boot"
```

The first oversized request cannot fit because the mock reserves its first page. The next phase keeps a mapped sentinel alive, adds an idle 8 MiB cache entry and requests 9 MiB. The tester requires the failed bind to close its unpublished object, one successful nonblocking WAIT_BO on the idle handle, eviction and a fresh allocation overlapping the released interval. It checks the sentinel bytes and page table before final cleanup. The expected tester output is two bind diagnostics with one allocation failure between them, followed by the exact MESA_EVICT success marker. No DRM error is expected here. This is a single-threaded software test with no submitted jobs, busy-fence measurement, real GPU, or performance claim.

For a new image pair the integrator must verify the four kernel boots and stage their report as verified.json before the Mesa runner may accept that pair. Do not reuse an earlier receipt.

## Recorded allocator checks

The independent test harness and the repository runner each passed once against the same image. Each observed two ENOSPC responses, one nonblocking wait on an idle cache entry, one eviction and successful retry, and a final clean mapping check. Console hashes include timestamps.

| Artifact | SHA-256 |
|---|---|
| ARM64 tester | `906ba952bb798253753df4fc2a184f8f2dd1f2c713d7936707cfbd5d630b2e88` |
| First console | `dde31427a21bfa4c9b581208f7765466f511995f1e5f3edcdf9423db9253c895` |
| Repository console | `d97bb5cec775632b85c9174518fc751abe94f3b91eeededf25350eee39a41c37` |
