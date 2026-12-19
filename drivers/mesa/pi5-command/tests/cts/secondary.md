# Resuming a split Vulkan render pass

Apply [0007](../../patches/0007-v3dv-secondary-resume.patch) after 0003 through 0006 on Mesa 5040b58efe. A command buffer that starts rendering must initialize its own frame when a barrier splits that work. A secondary using RENDER_PASS_CONTINUE inherits a frame and must return to the primary. Previously every secondary resumed as a sub-list. The outside-pass execution path expects a complete job, and the queue has no submission case for such a sub-list.

In the Vulkan CTS 1.4.7.2 Default run, fraction zero stopped at case 134289 with VK_ERROR_DEVICE_LOST during a fence wait. The [separate-channels color test](https://github.com/KhronosGroup/VK-GL-CTS/blob/bd3cef040530c66b56a7ad0dbb4d853e44588d5b/external/vulkancts/modules/vulkan/renderpass/vktRenderPassSubpassDependencyTests.cpp#L2764-L2785) uses a memory barrier before the draw. The dynamic pass permits a local read but leaves the broad memory-barrier optimization disabled. Keep this split and the dependency intact. The failure is consistent with this path. A fence wait alone cannot identify the responsible command.

## Recording test

Build [secondary.cpp](secondary.cpp) as GNU C++17 for ARM64 with the same include paths, ABI defines and release flags as v3dv_cmd_buffer.c. Link the corresponding V3DV object files and libraries into a test executable, omitting shared library, symbol version script and soname options. Rebuild the matching pass, command, device, metadata, shader and version-specific objects when changing Mesa revisions. Use these linker options to substitute host memory for buffer allocations and count render-list callbacks.

```
-Wl,--wrap=v3dv_bo_alloc,--wrap=v3dv_bo_map,--wrap=v3dv_bo_free,--wrap=v3d71_cmd_buffer_emit_render_pass_rcl
```

Run the control executable with argument "original" and the patched executable with "fixed". The control must reproduce six invalid jobs and the patched build must report zero. Each tests primary, self-contained secondary and inherited secondary commands across two formats and three usage flag choices. Check the barrier is consumed, the prior job finishes, the successor has the right tiling and binning bytes, and each owning job requests a render list. No device or queue submission is involved.

## Physical qualification

The [63 selectors](secondary.txt) consist of the original 57 regressions, the two split color cases and four matching primary and inherited controls. The depth and stencil variants previously returned NotSupported, so keep those in the full suite. Require all 63 results, zero fault or reset deltas, verified hardware and a clean post-test check. A selected run contributes no fraction completion credit. Re-run the full set with one fixed driver identity before claiming full coverage.
