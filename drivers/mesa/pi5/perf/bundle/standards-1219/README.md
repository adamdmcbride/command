# Combined development driver for the Pi 5

Private off-device candidate only. It has no package, launch, activation
or runtime selector changes. Do not use the old b1220 test completion
count as a conformance score. Keep the reset cases in ../pi/held.txt
out of any ordinary run.

The [follow-up comparison](followup/README.md) uses a separate input
and series. It tests GL stencil arithmetic, Vulkan partially bound
storage arrays and OpenCL queue failure reporting. The original b1220
assembly and results below remain separate.

The [extended comparison](extended/README.md) builds on that follow-up.
It adds multiplication and shifts, conditional sampled-resource access
and callbacks registered after a command fails. The assembler selects
each plan by its input patch digest.

The [bindings comparison](bindings/README.md) adds signed stencil selections,
separate sampler checks and OpenCL dependency timing. It excludes an image
experiment that failed the new submission check. Keep this work offline.

The [stencil and queue comparison](focus/README.md) follows the mutable
export. It checks Boolean stencil conversions and rejection of on-device
queues by host-only OpenCL calls. The physical clients are for separate review.

The [mutable descriptor comparison](mutable/README.md) follows the lifetime
export. It tests buffer references across descriptor type changes, absolute
stencil expressions and OpenCL callbacks registered during completion.

The [lifetime comparison](lifetime/README.md) builds on the residency
export and checks buffer replacement, nested draws, bitwise stencil
references and concurrent OpenCL user-event completion.

The [residency comparison](resident/README.md) starts with the bindings
export. It adds submission-time image tracking, unsigned stencil
comparisons and blocking command error handling. This is a separate
development candidate. Keep earlier controls and the excluded experiment.

## Assembly

Compile assemble.rs with rustc --edition=2021. It takes four arguments
in order, a local Mesa repository containing 5040b58efe, the archived
b1220 combined-full.patch, the components/mesa/pi5 directory and a new
output directory on the builder. The repository and archive are inputs.
The tool uses a separate Git index and object store. It checks the exact
original and final Git tree IDs, reverses the series and applies and
reverses the exported patch before naming it combined.patch.

The first row of series.sha256 removes the old OpenCL patch. Remaining
rows apply in order. They include Vulkan 0078 through 0084, the OpenGL
FP64, feedback and voting changes, the extra ES, buffer cache and
semaphore changes, the newer OpenCL stack, and the local fixes.
The existing b1220 blank-line warning is retained. Incremental patches
are checked with whitespace errors enabled.

six.patch carries the six conflicting standards changes. It was merged
from b8d7df1 through 92e6132 on the M5 b1219 standards tree after semwait
was already present. The five manual resolutions kept both cleanup
paths, both groups of shader metadata, both capability groups, and both
compression headers and decoder ranges. ASTC IDs stay contiguous, as do
the vendor texture format IDs. Do not stack those six originals again.
The NV viewport changes after 92e6132 are outside this manifest.

## Regression scope

* [Vulkan](vk/README.md) covers runtime descriptor indexing. The
  [binary replay probe](../../../vk14/regressions/binary-tess/README.md)
  separately checks tessellation replay and import ownership.
* [OpenGL](gl/README.md) covers shader stencil reference truncation,
  invariant exports, changes between draws and depth failure. Retain
  the [vertex-only feedback check](../../../gl46/tests/vs-gap/README.md).
* [OpenCL](cl/README.md) covers dispatch packing for barrier kernels.
  Diagnostic patches are excluded from series.sha256. Build the three
  APIs against the same source before hardware review.

Full conformance and promotion remain deferred until the port is
stable. The previous DeviceLost event is unattributed. A compiler or
packet trace does not qualify physical pixels, memory, timing or recovery.

## Integration boundaries

The diagnostic stencil and CSD observers, missing-fence test and failure
injection tools are excluded from the series. Use clean per-run caches.
The original b1220 patch SHA-256 begins with 0c101fb8. A build with the
compatibility mask correction alone produced the intermediate tree
19bd871a. This is the input for a separate comparison of indirect queue
synchronization, sampler mip ranges and tessellation culling. Those
changes, the imported-texture cache work and later performance changes
are not part of this series. Reconcile by tree ID before stacking.

## M5 ARM64 verification on December 19

The 25-row manifest produced tree
`885a1fce23618108781ec4eca0b68ee0694c4bbf` twice. The Rust assembler
independently produced the same patch, SHA-256
`cecac2f8741dbb8d757fa01dcd56fd49cab70070c88b873d4a5482320d0da3a6`.
The clean Mesa tree after reversal was
`966a7e2b2749fb526dcb15ecf857e0d697ad181e`.

| Private build | What was checked |
| --- | --- |
| Gallium 88b7248a | V3D 7.1.10.2 no-device GL 4.6 core, 519 recorded draws with 518 intervening clears. All 64 previously missing fixed references were selected. The fragment shader retained both uniform loads. The separate llvmpipe control checked 132,864 pixels twice with no bad rows. Six transform feedback traces completed with zero captured words. |
| V3DV b8045a42 | All four runtime array programs matched the sized reference. Eight sized and four update-after-bind controls stayed unchanged. The executable text and uninstrumented library matched the intermediate build. Import cleanup passed 12 injected failures and the rebuilt library matched. No queue submissions. |
| Rusticl 9858f8df | The synthetic selector checked 57,344 schedules. Real packet construction under the shim changed both barrier kernels at widths 9, 19 and 39 from 16, 5 and 2 groups per supergroup to one each. Plain kernels stayed at 16. Both the observer removal and the queue patch reversal and reapplication restored the same binary. The deliberate missing-fence test delivered three error statuses across two waits, with no completed events or worker panic. |

The packet tests cannot verify hardware synchronization. Keep the recorded
shim export failures, unknown parameter 4096 and SDK libclc warning with
the results. Confirm the intended libclc on the next build. No physical
capture, OpenCL data, desktop display, performance or conformance claim.
Keep the reset and failed recovery check open. The first hardware work
requires a fresh coordinator decision after recovery.
