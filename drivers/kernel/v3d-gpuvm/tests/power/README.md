# V3D power-path replay

Use Python 3.9+ and Clang with two local Linux roots. Each must contain drivers/gpu/drm/v3d. Use the r26 source and a separate tree with only the matching kernel.patch applied. The verifier checks five files per root against fixed digests before compiling any snippets in a temporary directory. No kernel build, VM or hardware is required.

    python3 -IB verify.py <r26-root> <v4-patched-root>
    python3 -IB verify.py <r26-root> <v4-patched-root> --strict

Exit 0 means the normal run reproduced the pinned 87 traces exactly. Strict mode returns 2 for the known containment holds. Input, compilation and baseline mismatches return 1. A source change needs independent review before updating pins or expected traces.

Each variant runs 10 control cases and 19 failure schedules. The report details the feature-enabled holds. Both the original r26 and feature-disabled build use the original probe ordering. With GPUVM enabled, failed sysfs setup avoids publication and registration failure drops the group once. Remaining holds cover continued execution after failed MMU or reset setup, suspend after cache or idle timeouts, and DMA cleanup after failed suspend. A dirty allocator retains its page table on the enabled path while scratch is still released.

The C snippets cover the probe tail, power callbacks, table setup, timeout reset, GEM cleanup and removal. Userspace stubs replace registers, wait results, PM dispatch, IRQs, scheduler operations and locks. The reset-controller branch is selected. Busy returns skip the suspend callback. Active-job warnings and outstanding mappings are synthetic. No timing, concurrency, DMA safety or physical qualification follows from matching the baseline.

## C++ lifetime model

Use the archived power4 full event stream with the exact SHA-256 below. It includes the variant and arguments before each event list. Keep the source replay above as an independent check on actual kernel snippets. Run the following in this directory, pointing TRACES at the archived file and OUT at a private temporary directory.

```sh
echo "c493f8d58afcd7c3abd00340e819118b9a14211341fbc9c7186b12b6f827476a  $TRACES" | shasum -a 256 -c - &&
  clang++ -std=c++17 -O2 -Wall -Wextra -Werror containment.cpp -o "$OUT/model" &&
  "$OUT/model" "$TRACES"
```

The model identifies the first failed operation relevant to containment in each schedule, including failed suspend during registration unwind. A registration error alone can still unwind normally. A failed hardware stop must retain **both** the page table and scratch. A failed cache drain cannot authorize clock shutdown. A reset or table failure must block publication, submission and restart.

The serialized model requires admission closed before accepting teardown acknowledgements. It tries all 120 orders of admission closure, fence completion, IRQ synchronization, DMA stop and last mapping release. Exactly 24 orders admit all acknowledgements. A first failure at any of six boundaries invalidates earlier acknowledgements and blocks later ones. Releasing twice is always rejected. These are abstract prerequisites for a single release decision. They do not specify Linux call ordering between subsystems.

**The strict kernel gate stays closed.** Neither returning from a void removal callback nor retaining a pointer keeps device-managed allocations alive. A real change needs an owner that survives failed probe and removal, balanced PM and clock references, scheduler cancellation or completion, late close handling, and hardware stop evidence before freeing DMA storage. The model tests a contract and leaves that implementation open. Never count a model pass as a driver fix.
