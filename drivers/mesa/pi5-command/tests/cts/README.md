# Command V3DV regression and Vulkan CTS coverage

Use [Khronos VK-GL-CTS 1.4.7.2](https://github.com/KhronosGroup/VK-GL-CTS/tree/vulkan-cts-1.4.7.2) at commit `bd3cef040530c66b56a7ad0dbb4d853e44588d5b`. Keep the runner, dependencies, Vulkan resources, loader, driver, kernel and test inputs fixed within one result set. Follow the [release instructions](https://github.com/KhronosGroup/VK-GL-CTS/blob/vulkan-cts-1.4.7.2/external/vulkancts/README.md). This directory contains no driver binaries, configuration switch or device launcher.

## Reproduction on Pi 5

The 37 [selectors](regression.txt) come from the official mustpass files. They cover the historical Command failures, GPU identity, build and extension lists. SHA-256 is `2dea615dd577567b26d1b19f36b0d9ac89f30b3a19e84af2a10a26c8195475fe`.

| Component | Control | Corrected |
|---|---|---|
| V3DV ARM64, SHA-256 prefix | fdd45f05 | 696ba9c4 |
| Loader | 1.4.309 ab5faeca | 1.4.370 a77b2e6d |
| Local reads | 0/30 | 30/30 |
| Device extension dependencies | Fail | Pass |
| Layered readback and five other checks | 6/6 | 6/6 |

Both runs used the same `2262803d` surfaceless CTS executable, 1,720 assets and V3D 7.1.10.2. All 121 global device extension names were identical. Only `VK_KHR_surface_maintenance1` was added to the global instance list. The older loader filtered out that dependency of `VK_KHR_swapchain_maintenance1`. The two corrections were tested together. The separate compiler test checked 90 input reads across the 30 failing case names. Before 0003 none reached tile reads. Afterwards all 90 used the expected location.

Two identical Mesa file-open diagnostics with an empty path appeared in each run. The temporary environment exposed only the render node. Keep stderr, runtime maps and the original QPA files. The checks establish neither window-system behavior nor a fix for intermittent readback. The installed driver and loader stayed unchanged.

## Render-only presentation

Use [the 49-case list](wsi.txt) with Default ARM64 CTS `4295afff`, the same
1,720 assets and loader `a77b2e6d`. This list contains the original 37 plus
surface creation, mode enumeration and basic rendering for headless, Wayland,
XCB and Xlib. Keep the working directory at the root of the resources so
`vulkan/glsl/440/linkage.test` resolves. Run against a private compositor
and Xwayland using V3D. Verify process mappings, real GPU activity and the
original host session independently.

With only the render node exposed, `696ba9c4` passed 39 and stopped at
`dEQP-VK.wsi.headless.swapchain.render.basic` with
`VK_ERROR_OUT_OF_DEVICE_MEMORY`. Nine cases were never reached. The display
allocation path tried to use a missing display descriptor. Apply
[0004](../../patches/0004-v3dv-render-only-wsi.patch) and
[0005](../../patches/0005-v3dv-drm-nodes.patch) after 0003 to reproduce
the corrected driver `f9e9bb30`. Keep 0002 out of this comparison.
The new allocation uses regular V3D storage when no display device exists.
With a display device it still propagates physical allocation failures.

The corrected private build passed 49/49 on the Pi. The test client's
standard error was empty. The earlier four empty-path diagnostics were
absent. The virtual display run verifies neither physical scanout nor
full Vulkan conformance. Keep this regression separate from the official
fractions.

## Build inputs

1. Start with Mesa `2054aebe68a` and Command patch 0001. Apply [0003](../../patches/0003-v3dv-local-read.patch) using `git apply` from the root of the Mesa source. The separate 0002 cache-export change applies independently. Leave it out to match the comparison. The driver previously supplied a zero count to a synthetic subpass even when it had populated the input-location map. The fix allows sparse inputs while preserving bounds, unmapped slots and ordinary render-pass checks.
2. Build against the target Expat headers and provider. The stock image had Expat 2.7.4 and a library linked against three newer XML symbols. Check the target with [the ARM64 verifier](../../STAGE.md) and eager symbol resolution in the test namespace. Do not install the builder's Expat over the target.
3. Use upstream Vulkan-Headers `ca4ece43971296ea761ab4d80425b2bdc142db71` and Vulkan-Loader `6e44707543b06978419e7e702f32aed9f6928b0f` from v1.4.370. Configure the headers in a private prefix and pass the prefix to the loader build using `CMAKE_PREFIX_PATH`. Keep Wayland, XCB, Xlib and XRandR support. Validate the target SONAME and dependencies. Bind both test libraries privately and verify the loaded identities from the actual process. Keep the shipped ICD descriptor, filters and capability reports unchanged.
4. For window-system coverage, build the upstream Linux target with `-DDEQP_TARGET=default -DDEQP_USE_HEADLESS=ON -DSELECTED_BUILD_TARGETS=deqp-vk` and check the Xlib, XCB, Wayland and headless platform definitions. A build with the native integrations still needs a working display for each applicable window system.

## Offline verification

Build the C++20 reader with libxml2. It reads ordinary, uncompressed, noncompact QPA with a complete session and the release name from the pinned tag. Validate the source tree and inputs against the release first. Run in a separate output directory.

```sh
c++ -std=c++20 -O2 "$TOOLS/coverage.cpp" $(pkg-config --cflags --libs libxml-2.0) -o coverage
./coverage index "$MUSTPASS" > index.tsv
./coverage check "$TOOLS/regression.txt" result.qpa > results.tsv
./coverage partition "$MUSTPASS" "$LISTS" > fractions.tsv
./coverage check "$LISTS/0.txt" TestResults-arm64-0-of-16.qpa > part0.tsv
```

`TOOLS` is this directory. `MUSTPASS` is the original `external/vulkancts/mustpass/main` directory. `LISTS` holds one case name per line in files 0.txt through 15.txt from the release binary's own `--deqp-runmode=stdout-caselist` output. Use only the TEST rows and remove their label. Keep the original dump or its digest. Use the same fraction arguments for enumeration and execution.

```text
--deqp-caselist-file=vk-default.txt
--deqp-fraction=0,16
--deqp-fraction-mandatory-caselist-file=vk-fraction-mandatory-tests.txt
--deqp-log-images=disable
--deqp-log-shader-sources=disable
```

Use fraction indices 0 through 15 in separate invocations. Preserve the complete archive hierarchy and give each invocation private output and cache paths. Check all 196 lists, all 3,214,543 case names and the 23 mandatory names repeated across fractions. CTS assigns groups internally. Line ranges from `coverage range DIR FIRST COUNT` use one-based input order and are useful for debugging only.

`check` emits input ordinal, observed ordinal, exact result status and case name as TSV. Exit 0 means every selected case reported Pass. Exit 2 means complete coverage with other statuses. Exit 1 rejects an incomplete or malformed input. A partial TSV from an interrupted command is diagnostic only. Preserve genuine Fail, NotSupported, Waiver and warning counts separately. Verify the hardware, kernel, fan, process identity and run completeness independently. Only Khronos can confirm a formal conformance submission.
