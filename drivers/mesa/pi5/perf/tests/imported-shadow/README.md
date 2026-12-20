# V3D external image notification regression

[0007](../../patches/0007-v3d-import-notify.patch) is a development change.
Apply it last on the six performance patches over Pi5-next, or on the
December 19 b1220 combined tree (combined-full.patch SHA-256
`0c101fb8c06d98e5cfc81a8aed309f0d4e90ce90961b2e0272bb55eb563e03ba`).
Leave FINAL_SERIES and installed drivers unchanged.

## Problem

In Mesa 5040b58efe, pipe_screen::resource_changed tells a driver to
discard derived copies of an external image. See p_screen.h,
st_atom_texture.c (external texture validation), st_cb_eglimage.c and
dri2_from_planar. Etnaviv marks each mip level on this callback. V3D
doesn't register the callback. After performance patch 0003, reuse of a
tiled copy depends on local writes and a screen-wide synchronization
counter. An explicit notification can arrive with both unchanged.

The new callback visits every plane. The V3D buffer manager shares one
BO between imports of a given GEM handle on a screen, so keep an atomic
generation there. Sampler shadows record the generation before copying.
A notification during a copy invalidates that snapshot. Existing flush,
fence and local write checks still apply. This does not replace producer
synchronization or change the separate YUV render-target resolve cache.

## Reproduce without a GPU

Use a disposable source tree and a matching Mesa build. Set T to this
directory, D to src/gallium/drivers/v3d in the disposable tree and LIB to
the absolute path of the resulting libgallium shared object. The first
check needs only the patched C++ file and a C++17 compiler.

```sh
c++ -std=c++17 -O2 -Wall -Wextra -Werror "$T/matrix.cpp" "$D/external_shadow.cpp" -o matrix
./matrix
```

The independent model uses dirty flags. It enumerates every length-seven
ordering of three draws, a screen synchronization, two writes and two
notifications, including counter wrap. Two views alias one external
buffer. A third sees a private buffer.

For the driver check, save pristine copies of v3d_resource.c and
external_shadow.cpp for **each** source variant. In the temporary build
only, append probe.inc to the former and shadow.cpp to the latter. Rebuild
the same Gallium target. Run in a fresh process twice and compare stdout.

```sh
c++ -std=c++17 -DSHADOW_LOADER "$T/shadow.cpp" -ldl -o readback
timeout 15 ./readback "$LIB"
```

The C adapter uses Mesa's private structs and real screen initializer.
The C++ fixture invokes the real update function. A counting blit copies
synthetic content IDs. The controls include three linked planes, a second
import of plane zero, a separate stream, a private buffer, 64 unchanged
rounds, repeated notifications and a change during a copy. For the coarse
control define SHADOW_COARSE before appending probe.inc to the original
driver. It marks the entire screen on each notification. Restore both
sources after every run. Never distribute an instrumented library. The
loader checks dynamic linking only. Require both output lines and exact
counts, plus reproduction of the original failure after reversal.

## Isolated M5 host result

On ARM64 macOS, the C++17 differential test of the actual patched
external_shadow.cpp covered 2,097,152 sequences and 5,505,024 decisions.
It requested 4,460,283 copies and matched the independent model with
zero missed or surplus copies. The four source files also round-tripped
on both inputs. This exercises the predicate separately from driver
registration, multi-plane traversal and the real update path.

## Before device use

Compare two real imported streams with separate buffers, a second view
of one buffer and synchronized producer updates. Verify color changes on
every plane. Measure conversion count and time for one, two and four draws
using the same decoder input and independent reference frames. Repeat
with frequent external texture state validation. A notification on every
validation could reduce cache hits. Require a new hardware review and the
usual cooling, reset, memory and restoration checks. No speed, conformance
or on-device claim follows from the offline fixture.

## Combined ARM64 driver, offline

The b1220 regression reproduced the same sequence twice on each build.
These are simulated stale reads and counted copy requests, not GPU pixels
or timing measurements. Each run issues 1,431 checks.

| Variant | Stale reads | Missed copies | Unnecessary copies |
| --- | ---: | ---: | ---: |
| Original | 518 | 261 | 0 |
| Screen-wide notification control | 0 | 0 | 385 |
| Per-buffer notification | 0 | 0 | 0 |
| Reverted | 518 | 261 | 0 |

The M5 work directory is
`~/Developer/command-build/command-os/work/shadow1219.1AMqZ3xD`.
The original and reverted uninstrumented drivers match at
`667b405b6f04660fbe49141531a5b9e38a9460f24063d1f8768549ef746bf02f`.
The uninstrumented AArch64 candidate
`66dc3668b6b579f84ad28d880b0fcc7e61e44253d60b0410845c154a15c88757`
passed the Linux loader check. Only the instrumented builds ran the probe.

The first comparison exited 1 after full reversal. Its expected baseline
was off by one. The mid-copy notification leaves both subsequent reads
stale until the next copy. Only the first should request a refresh.
Thus the unchanged driver has 4 + 128 × 4 + 2 stale reads and
4 + 128 × 2 + 1 missed copies. Preserve b1/rc, b1.host and guest.

Build check.cpp with a C++17 compiler and run it with the b1 directory
as the only argument. It checks prior, coarse, fixed and reverted outputs
(.1 and .2) and compares the original and reverted library receipts.
Verify the library files against their hashes separately.

The corrected count checks passed against the preserved M5 output.
The M5 checker waiter stopped before compilation after waiting over 14
minutes for a host slot. The separate C++17 reader ran on M3 against
hash-matched copies of all eight streams and seven digest records. It
accepted the originals, rejected 14 altered records individually and
accepted the restored set. The M5 directory retains probes.sha and
reader.sha alongside the original failure and the independent results.
