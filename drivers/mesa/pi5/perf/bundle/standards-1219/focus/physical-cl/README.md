# Rusticl queue and compute client for independent review

This source is separate from the shim client. No device use, installation
or launch is authorized here. There is no software or trace mode. The
client exercises the changed Rusticl queue validation only. The parent
and reversal, which accept invalid device-queue calls, stay offline.

## Offline build

Use a fresh ARM64 Linux scratch directory, GNU C++17 with libstdc++,
glibc including pthreads, OpenCL headers providing OpenCL 3.0 declarations
(`CL/cl.h`), the OpenCL ICD loader (`libOpenCL.so.1`), and libdrm development
headers (`drm.h`, `drm_mode.h`). Use the supplied V3D UAPI header.
No EGL, Vulkan, probe.cpp, shader binary or libdrm link is needed.

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I/usr/include/libdrm device.cpp -pthread -l:libOpenCL.so.1 -o device
```

In an isolated Linux guest with no /dev/dri, the process must exit 64
before platform discovery. The protected path uses Linux procfs, glibc
thread support and unshare(CLONE_FILES) on temporary sampler threads.
The client must be run without arguments. Copying, building and testing
this file does not modify the separate no-device client.

The three guard files come unchanged from
`mesa-match/snapshot46-1216/arm/input/stable`. They check one DRM client
on 226:128, including duplicated descriptors of that same DRM file. Each
sample collects two descriptor snapshots and reads the global, client
and global reset counters. Multiple client IDs, missing samples, failed
ioctls, nonzero counts or changes in aliases within a sample fail the
check. The full stamp sequence also requires one continuous client ID.
An additional fdinfo check requires increasing drm-engine-csd time in ns
on a single matching client across the dispatch series. The operator must
join the two CSD lines with every reset ID and independently observed
PID, mapping, engine and client records. Single-client operation for
Rusticl has yet to be demonstrated. A conflict stops this test and
requires review. Do not use the two-client Vulkan role assumptions.

## Prerequisites for coordinator review

* Require a fresh operator decision, both locks, session and boot identity,
  approved memory and cooling gates, kernel monitoring, an outer timeout
  and independent restoration. Use the existing isolated worker with UID
  and GID 1000, an empty private writable home and working directory, no
  display access, and only the real V3D render node. Keep the worker's own
  procfs available. The client arms a 45-second process alarm.
* Verify the new Rusticl build digest and complete ABI and dependency
  closure for this exact root and loader. The offline recipe uses
  LLVM 19, enabled shared LLVM, static libclc and bundled compiler headers.
  Verify the matching compiler, translator, actual libclc inputs and all
  versioned imports. Reject shim, observer, alternate ICD or software
  providers. Validate absence of injected libraries and all executable
  mappings independently, even if the client passes.
* The private directory `/run/command-cl31` must be read-only, searchable,
  without write mode bits, and on an executable mount. Its only files
  should be the client `device` (0555), the reviewed uninstrumented
  Rusticl library as `driver.so` (0444), and `rusticl.icd` (0444), all
  owned by UID 1000. The ICD contains just the absolute path to the
  staged driver and one LF. Pin hashes before entry and independently
  confirm device and inode matches. The client checks file identities,
  actual mapped driver path, permissions and the ICD text.
* Use a minimal clean environment with `OCL_ICD_VENDORS=/run/command-cl31`,
  `RUSTICL_ENABLE=v3d`, `MESA_SHADER_CACHE_DISABLE=true`. If necessary
  and independently validated, the only accepted LD_LIBRARY_PATH is
  `/usr/lib/llvm-19/lib`. No preload, layers, feature or version overrides.
  The runtime must present exactly one Mesa Rusticl platform and one
  available full-profile OpenCL 3.1 GPU, Broadcom V3D 7.1.10.2, vendor
  0x14e4, with a compiler and device queue support.

## Required observations

1. Require eight CL31_QUEUE rows. Flags 0, 1, 5 and 13 each have rounds
   0 then 1. Both clFlush and clFinish must return 0 for flags 0 and 1
   and -36 for flags 5 and 13. Retain the queue once and release after
   each round. These are empty queue API checks.
2. CL31_READY identifies the client and starting CSD time. Observe the
   same physical client and provider during the two-second hold. One
   new in-order host queue runs the OpenCL C 3.0 kernel for stamps 1 to
   10. Each dispatch uses 64 work-items, local size 16, no barriers,
   no atomics and one 288-byte output buffer. Each command must flush,
   complete its event, finish and return CL_COMPLETE. A blocking read
   depends on that event. Check ten CL31_ROW lines in order.
3. The host verifies every word. Four guard words on each side remain
   0xa5a5a5a5. For i from 0 through 63 the interior equals stamp times
   16777216 plus i times 256 plus (37 times i plus stamp) modulo 256,
   with the modulo applied only to the last term. Varying the stamp
   makes prior output fail. No input or output files are needed.
4. Require CL31_OBSERVE with matching ID and increasing CSD time and a
   second two-second observation hold. On stderr require 31 RESET_CHECK
   rows with ok=1 and all counters zero. Phases before, finished and
   readback repeat for each stamp, then final_finish at stamp 10.
   Reject diagnostics, reset holds, kernel faults, export failures,
   timeouts or nonzero exit. Require this exact final stdout line.

```text
CL31_PASS queues=4 dispatches=10 values=640 guards=80 resets=31
```

This is a targeted queue and compute readback check. It cannot establish
device-side enqueue execution, broad shader correctness, performance
or full conformance.
