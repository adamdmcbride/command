# Studio fork bf7a302aab

The source pin is `bf7a302aabfaa41db70fdedf4886caa06d63923c`. The
[public build instructions](../../../README.md#building-from-source) reconstruct
the fork from the committed `godot-engine/` tree and `GodotCommit`. A
second repository or access to the original mirror is unnecessary.

## Build

Use a dedicated clean Git checkout at the exact revision. Run
`/path/to/Command-Engine/studio/engine/kit.sh mac` there, or select
`linux`, `pi`, `windows`, `ios`, `ios-simulator`, `tvos` or
`tvos-simulator`. Keep the voxel checkout next to Godot. Supply the
platform prerequisites in the parent README and an offline Cargo cache
for studio-host. The helper embeds the checkout path, so its Cargo target stays with Studio. Use fresh Windows objects. The script owns command_module
and bin. Never point it at a development checkout.

The host builds a private index from the pin, checks the patch digests
and compares the complete result with the reviewed tree in [trees](trees).
Only then does it apply the combined delta. The exit trap verifies the
patched files and restores the originals. If interrupted, preserve any
concurrent changes. In the same checkout use the built program
`/path/to/Command-Engine/studio/target/kit-maker/debug/studio-host pin verify mac`, then `pin restore mac`
with the same platform. On mismatch, save a diff and inspect it before
starting a new checkout. The caller's staging area stays separate.

A successful build writes engine.pin beside the engine archive or object.
It records the fork and effective tree plus a SHA-256 digest of the build
inputs and outputs. The Pi digest also covers the compiler target.
Studio build.sh checks this record before linking. Do not transfer an
older kit by renaming it. The ordinary standalone Godot link can report
missing Studio symbols while extracting the kit. Require the final Studio
link and tests.

## Intel Iris 5100 on Linux

On Linux x86-64, HasVK can reject the full fragment shader with
`Shader too large to encode its jumps`. The player can still exit successfully.
The Linux kit checks the selected Intel Iris 5100 (HSW GT3) device. With
the default Forward+ method or automatic One mode it uses the lean core
and lean lighting. Explicit renderer choices and One mode overrides take
precedence. Other GPUs keep the existing selection rules.

Test the packaged window and its exported 3D starter separately. Unset
`GODOT_ONE_MODE` and `GODOT_ONE_LEAN_LIT` and omit `--rendering-method`.
On this device the logs should identify the Iris 5100 and print
`One mode: lean core`. Reject shader and pipeline errors regardless of
exit status. An explicit Mobile launch must not activate the lean core.

The extra patch follows lean TAA on Linux only. All kit receipts cover
the shared recipe list and host implementation. Rebuild stale kits with
`kit.sh` before linking, even on targets whose source tree is unchanged.
To check all eight targets against a clean checkout, run
`COMMAND_FORK_SOURCE=/path/to/fork cargo test --locked --offline --manifest-path studio/engine/host/Cargo.toml --test pin -- --ignored`
from the repository root.

## Pi 5 Vulkan selection

The Pi patch preserves a project's One renderer when only the Vulkan driver
is specified. It leaves explicit renderer choices intact. To test, export
the default 3D starter from the ARM64 package. Run its player once without
renderer arguments and again with only `--rendering-driver vulkan`. Require
the V3D Vulkan device, `One mode: lean core`, clean exits and no shader or
pipeline errors on both launches. An explicit Mobile selection should
remain Mobile. The Studio window can use Mobile for its 2D interface.

Automatic One selects the lean core with fewer than 48 sampled images
per stage or at most 16 shader varying locations. Check both limits.
V3DV with descriptor indexing can expose 1,048,576 sampled images while
keeping 16 varying locations. The full clustered shader reserves 15.
On Command OS, test the managed default with no ICD environment override,
including the resolved `mesa-next-de4ef02374f7` provider. The managed
driver requires One and preserves an explicit lean request.

## Composition and rollback

The port reconciles the integrated RT fork with the fully patched old
source, using a0e11c098e as the shared state. It retains SGSR once,
the combined light lists, the visible mip request and the MetalFX params
fix. The screen copy preserves the layout pointer and treats texelFetch
as a possible mip reader. The Mac delta retains the conservative handoff.
Windows retains the Intel ray tracing guard. The Pi delta includes the
allocator, marker, transparency and overwrite changes. The common patch
releases active streams after mixer shutdown on all platforms.
The lean TAA patch follows SGSR. Mac and Windows launch hooks are
included in the tree identities.

R-0453 keeps full-size traced reflections and four AO rays per frame.
Half-size reflections and temporal AO remain available with explicit
project settings. The lighting fixture requests traced shadows, AO,
reflections and DDGI. Use a private copy with an empty global script
class cache, a fixed 960 × 540 view, 60 simulation steps per second,
36 frames, and GODOT_RT_SUN_STATS=1 with GODOT_RT_SUN_STATS_EVERY=4.
Verify the selected driver, casters, BLAS count and images. Compare
with an identical run on 13c17c4d7 and with a repeat on the same GPU.
A raster fallback does not establish hardware RT.

Run the local source cycle from the Command Engine checkout.

```sh
COMMAND_FORK_SOURCE=/path/to/git-checkout cargo test --locked --offline \
  --manifest-path studio/engine/host/Cargo.toml --test pin -- --ignored
```

The 13c17c4d7 overlay tools and test fixture remain available for old
builds. For rollback, use the entire older Engine revision, matching
Godot checkout, kit, signed bundle and receipt together.

## Linux desktops without an active monitor

On Linux and Pi, Xwayland can expose a screen while RandR reports no active
monitor. The shared X11 patch returns Godot’s unknown refresh rate in that
case. Studio already uses a 60 Hz timing budget when refresh is unknown.
A connected display keeps its reported refresh rate.

For a monitorless test, run the exported 3D starter through Xwayland with
the adaptive graph enabled. Verify that the GPU renders frames and check
both output streams for errors, including a null monitor list. Test again
with a connected display to check the usual path.
