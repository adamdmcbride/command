# V3D NV12 render target regression

Build against the b1220 combined patch on Mesa 5040b58efe, then apply
[0007](../../patches/0007-v3d-import-notify.patch) and
[0008](../../patches/0008-v3d-chroma-notify.patch) in order. The b1220
SHA-256 is 0c101fb8c06d98e5cfc81a8aed309f0d4e90ce90961b2e0272bb55eb563e03ba.
0008 depends on both the standards YUV target implementation and the
buffer notifications from 0007. It is outside the release series.

## What changes

V3D renders NV12 chroma into a full-size RG8 shadow and resolves it
to the smaller UV plane. The old resolved flag ignored writes and
external image notifications until the screen synchronization counter
changed. The discarded flag could also hide a producer update between
invalidation and the next draw. Keep the plane write counter and the
buffer and screen generations instead. A notification during resolve
must remain visible at the next load. The caller still has to synchronize
producer access. A dirty shadow takes priority until resolved or discarded.

A clear of just depth or stencil leaves the current color target alone.
On a target switch, pending color must still reach the old plane before
a draw or clear of a potential alias. Ordinary draws, clears and mask
updates avoid calls that only handle NV12.

## Offline comparison

Use a disposable Linux build. Compare 0007, 0007 plus 0008, then the
same source with 0008 reversed. Save the uninstrumented library hashes
first. For each arm, make the following changes only in a temporary
diagnostic build of src/gallium/drivers/v3d.

* Append ../imported-shadow/probe.inc and chroma.inc to v3d_resource.c.
* Append ../imported-shadow/shadow.cpp to external_shadow.cpp.
* Append chroma.cpp to yuv_target.cpp. For callback counts, include
  cstdio at the top and count entry to v3d_yuv_before_draw,
  v3d_yuv_before_clear, v3d_yuv_clear_color and v3d_yuv_rt_colormask
  when both y->luma and y->pending are null. The fixture calls on a
  non-YUV target always have pending work.
* Rebuild Gallium and run the loader twice with the absolute library
  path. Require identical results. Restore the three files before
  changing arms. Verify both clean and test digests on rollback.

```sh
c++ -std=c++17 -DSHADOW_LOADER ../imported-shadow/shadow.cpp -ldl -o readback
timeout 15 ./readback "$LIB"
c++ -std=c++17 -O2 -Wall -Wextra -Werror ordinary.cpp -lEGL -lGL -o ordinary
```

Run ordinary only in the matching no-device Mesa EGL environment with
the V3D DRM shim, shader cache disabled and a 30-second process timeout.
It requests GL 4.0 core and ES 3.2. Each context draws 256 instanced
triangles with alternating color masks and issues 16 RGBA8 clears.
No driver strings or limits are overridden. The shim records work
without executing the shaders on a GPU.

The C adapter initializes Mesa resource callbacks. The C++ test uses
the actual framebuffer, draw, clear, invalidation and resolve hooks.
A counting blit copies four block IDs and checks dimensions, direction
and filter. Each layout has 16 cases with 32 inputs. Half the eligible
transitions use the YUV flush hook directly. The rest switch to a
regular target and draw or clear before rebinding NV12. A separate case
advances the screen epoch, as a full pipe flush would. Both separate
and shared Y/UV buffers are covered, with a second import of UV, an
unrelated stream and a notification during resolve.

The test models block preservation. It does not measure filter accuracy,
cache visibility on hardware or frame time. Next verify real NV12
partial updates, depth-only clears, synchronized alias changes and
ordinary draws on the Pi under the coordinator's device procedure.

## December 19 M5 Linux ARM64 results

The work directory is
`~/Developer/command-build/command-os/work/chroma1219.j5rXwGbO`.
The `b1-source` folder preserves the inputs. The uninstrumented candidate
`960af1e7cabdd86bd7c39d3cb5f58b5482abaf65dcaa30354ec39d89311f5b3e`
passed the loader check. The original and reverted builds both matched
`66dc3668b6b579f84ad28d880b0fcc7e61e44253d60b0410845c154a15c88757`.

| Per 1,024 cases, both layouts | 0007 | With 0008 | Reverted |
|---|---:|---:|---:|
| Stale preserved blocks | 384 | 0 | 384 |
| Missed required loads | 384 | 0 | 384 |
| Unneeded loads | 128 | 0 | 128 |
| Unneeded stores | 128 | 0 | 128 |
| Total loads | 320 | 576 | 320 |
| Total stores | 1,024 | 896 | 1,024 |

The extra correct reloads increase total transfers in this deliberately
update-heavy test. The independent 1,431 sampler checks still pass.
The 384 failures were from luma and alias notifications, local writes,
notification after discard, discarding pending work before a producer
update, and notification during resolve.

Preserve the original b1 rc=1. Its draw assertion counted 512 application
draws. After the first clear in each context, v3d_tlb_clear excludes
already used attachments and v3d_draw_clear calls util_blitter_clear.
The trace has 16 draws following each first clear and 17 following each
of the 30 later clears. Each draw emits eight mask lookups. That makes
542 draw, 32 clear, 2 fast-clear color and 4,336 mask calls into the
YUV helpers before and after reversal. With 0008 all four counts are zero
on this ordinary workload. The one diagnostic on every run is the
shim's unknown priority query 4096 from patch 0006.

Build check.cpp with a C++17 compiler and run it with the path to b1.
It checks the raw event order, contexts, chroma and sampler results,
both repeats and the two pairs of rollback receipts. Check the retained
driver file against its digest independently. The no-device driver
returned GL 4.6 core for the 4.0 request. This is only an offline context
and instruction submission check.

The first reader (verify1) failed its negative control. It compared
hashes for inequality and accepted an appended character in a candidate
receipt. The revised reader pins every hash and path. On verify2 it
accepted the two sets of saved traces, rejected each of 24 altered
records and accepted the restored copies. The original b1 and verify1
failures remain intact. The M5 verify2 build also linked the ordinary
AArch64 rtcost client. It did not run that hardware executable.
