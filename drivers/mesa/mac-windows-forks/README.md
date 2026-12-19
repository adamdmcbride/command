# Mesa sources of the Mac and Windows driver layer (sweep 2026-12-18, R-0671)

The KosmicKrisp driver that the Studio Mac kit ships (`libvulkan_kosmickrisp.dylib`, the one with
`vkCmdNativeHandoffCMD`, `vkGetNativeTextureCMD` and `VK_EXT_metal_objects`; Mesa `2a27efacd09` in
`docs/render-plan/ONE_GRAPHICS_CHECKS.md`) was built from a Mesa fork that lived only in M5 clones
(`~/Developer/command-build/mesa-layer/src-rt`, `under/mesa`), in no mirror. `THIRD_PARTY.md` says
"built from a fork kept on the M5". These bundles keep its commits in Git. Background: `docs/MESA_LAYER.md`,
`docs/UNDER_LAYERS.md`. Studio owns the Mesa/Vulkan work (R-0605); this folder only keeps the source.

| Bundle | Base (upstream Mesa) | Branches | Commits |
| --- | --- | --- | --- |
| `kosmickrisp-command-layer.bundle` | main `c986c2d8a62ec228775f4c69497bb1a6a1aa4381` | `command-layer` (8838639f191), `command-layer-rt` (55c2566c007) | 24 and 3 merges (list below) |
| `mesa-under-1.bundle` | `command-layer` 8838639f191 (needs the bundle above first) | `under-1` (289e83fb0ee) | 11 (Dozen fixes, glvk: Vulkan on OpenGL) |

`command-layer-rt` also carries Mesa merge request !43303 (KosmicKrisp ray tracing) and the RT-REVISIT-B
patches 01-13 of `m5:~/Developer/command-build/kk-rt/mesa` branch `kk-rt-revisit-b` (7f6cfcd444f); its
patches 14-15 (`KK_BARRIER_DEVICE`) gave way to upstream's "kk: Rework barriers". The three upstream
merge requests named in `THIRD_PARTY.md` (!46472, !46803, !46829) are the `kk:` commits of `command-layer`.

## Restore and build

```sh
git clone https://gitlab.freedesktop.org/mesa/mesa.git && cd mesa
git checkout c986c2d8a62ec228775f4c69497bb1a6a1aa4381
git fetch /path/to/patches/mesa/kosmickrisp-command-layer.bundle 'refs/heads/*:refs/heads/*'
git fetch /path/to/patches/mesa/mesa-under-1.bundle 'refs/heads/*:refs/heads/*'
git checkout 2a27efacd09        # the shipped driver; command-layer-rt for the newest
meson setup --buildtype=release -Db_ndebug=true -Dplatforms=macos -Dvulkan-drivers=kosmickrisp \
  -Dgallium-drivers= -Dopengl=false -Dzstd=disabled -Dmesa-clc=system --prefer-static build
ninja -C build
```

(The meson line is the lane's own `build-mesa.sh`, kept in `~/Developer/Command-Engine-worktrees/mesa-layer-backup-20261209/backup-20261210.tar` on the M3.)
`git bundle verify` passed for both on the M5 (in `kk-rt/mesa` and `mesa-layer/src-rt`). Nothing was rebuilt
from them in this sweep.

## command-layer and command-layer-rt

```
55c2566c007 2026-12-10 kosmickrisp command-layer-rt: VK_EXT_metal_objects, shared events and textures to and from Metal (compiles; not yet run)
4f1b3462ac5 2026-12-10 kosmickrisp command-layer-rt: shared memory alignment where Metal takes it
3d71fb6be21 2026-12-09 kosmickrisp command-layer-rt: 32-bit shared memory is addressed by element (KK_SHARED_INDEX=0 restores)
2a27efacd09 2026-12-09 kosmickrisp command-layer-rt: ray-tracing pipelines see every triangle as opaque, as they resolve opacity themselves
e100526012c 2026-12-09 kosmickrisp command-layer-rt: ray queries leave opacity to Metal's traversal (KK_RQ_NATIVE_OPACITY=0 restores)
866e4f1a902 2026-12-09 kosmickrisp command-layer-rt: the opaque ray query's reset() is a thread-space method (it did not compile)
96c67f196ae 2026-12-09 kosmickrisp command-layer-rt: opaque-only ray queries go through Metal's intersector (KK_RQ_INTERSECTOR=0 restores intersection_query)
8838639f191 2026-12-09 kosmickrisp command-layer 06: stdbool for the timestamp flag
3c8302b50d4 2026-12-09 kosmickrisp command-layer 06: no loop counters where macOS 27 does not need them (KK_GUARD_LOOPS=1 restores); a second timestamp in a compute encoder is taken precisely
eee64c42fc6 2026-12-09 kosmickrisp command-layer-rt: only occlusion queries go through the index table; acceleration structure queries all read and wrote the first one's slot
477e7225676 2026-12-09 Revert "debug only: KK_AS_DEBUG prints for the pointer-count queries"
8f7ba1489a3 2026-12-09 debug only: KK_AS_DEBUG prints for the pointer-count queries
c014095c263 2026-12-09 kosmickrisp command-layer-rt: resets and copies of compacted-size queries wait for the acceleration structure stage
b2f7adb4a9d 2026-12-09 kosmickrisp command-layer 05: native hand-off gives plain 2D textures (MetalFX takes no arrays); fast comparisons dropped (no measured gain)
7f6cfcd444f 2026-12-09 kosmickrisp command-layer-rt: Mesa MR 43303 (ray tracing) and the 15 RT-REVISIT-B patches carried onto main c986c2d8
79b7873b509 2026-12-09 kosmickrisp command-layer 04: fence the native hand-off the way Mesa MR 46529 does (non-empty encoders either side)
e44a9e1e3c0 2026-12-09 kosmickrisp command-layer 04: fence the native hand-off the way Mesa MR 46529 does (non-empty encoders either side)
115cdd845bc 2026-11-27 kk: vectorize fragment shader outputs before lowering blend
9caf726117b 2026-11-26 kk,wsi/metal: Support additional HDR formats / color spaces
aeb8f116578 2026-11-18 kk: Merge timestamp resolves at the end of the command buffer
76aeebdced2 2026-12-09 kosmickrisp command-layer 03: vkCmdNativeHandoffCMD and vkGetNativeTextureCMD: hand a whole job to Metal inside a Vulkan command buffer (first user: MetalFX)
fac1d351cb0 2026-12-09 kosmickrisp command-layer 02: a GPU-only memory type (Metal private storage) ahead of the shared one; KK_PRIVATE_MEMORY=0 restores upstream's
dfba29d111f 2026-12-09 kosmickrisp command-layer 01: leave Metal's triangle merging on and NaN-safe comparisons off (as Metal apps have them); KK_TRIANGLE_MERGE=0 and KK_FAST_COMPARE=0 restore conformance
c5c917b9f2c 2026-12-09 local: build workaround (vtn_bindgen2 in tree, OpAny/OpAll on int vectors), from KK-RT-2
```

## under-1

```
289e83fb0ee 2026-12-10 glvk: freed buffers are used again; timings every so often
a6df69101cb 2026-12-10 spirv_to_dxil: a helper lane takes its own value from wave operations (Godot's lit loops stopped Intel Arc); glvk: timers
62d4c056624 2026-12-10 glvk: worker threads, kept programs, an upload ring, per-stage names; dzn: DZN_SKIP kept, DZN_SERIAL
96a077f3108 2026-12-10 dzn: DZN_REPORT names the draw a lost device stopped in, DZN_SKIP leaves draws out; glvk: blocks that share a type, only what a shader uses
e5871088874 2026-12-10 glvk: immutable samplers; dzn: the trail from every place the device is lost
ea7473af577 2026-12-10 glvk: OpenGL 4.3 floor, its own windows and swapchain, storage images, views, compute and indirect draws
753f21ac2b9 2026-12-10 dzn: RGB32 for buffers only, no mapping of heaps that take no buffers, pipeline creation cache control, a trail when the device is lost (DZN_REPORT)
34374cfd44b 2026-12-10 dzn: keep upload buffers over a command buffer reset
c598e490092 2026-12-09 dzn: offer buffer addresses and descriptor indexing only when asked; lower 16-bit conversions on cards without them
c0c01135a60 2026-12-09 dzn: no 16-bit arithmetic on a card without it
60d69e16afb 2026-12-09 under-1: Dozen signs its own shaders (no DXIL.dll), and glvk: Vulkan on OpenGL, first proof
```
